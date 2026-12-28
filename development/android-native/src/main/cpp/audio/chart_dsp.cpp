#include "chart/stage_chart.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace sdvx {

namespace {
// GameAudio 180644b30 indexes the frequency table at 18097b1c0.
constexpr std::array<int, 128> liveEqFrequencies{
    0, 6, 12, 18, 24, 30, 36, 42, 48, 54, 100, 106, 112, 118, 124, 130,
    136, 142, 148, 154, 160, 166, 172, 178, 184, 190, 196, 202, 232, 262, 292, 322,
    352, 382, 412, 442, 472, 522, 572, 622, 672, 722, 772, 822, 872, 922, 972, 1022,
    1072, 1122, 1172, 1222, 1272, 1322, 1372, 1422, 1472, 1522, 1572, 1622, 1672, 1722, 1772, 1822,
    1872, 1922, 1972, 2022, 2072, 2122, 2172, 2222, 2272, 2322, 2372, 2422, 2472, 2522, 2572, 2622,
    2672, 2722, 2772, 2822, 2872, 2922, 2972, 3022, 3072, 3122, 3172, 3222, 3272, 3322, 3372, 3422,
    3472, 3522, 3572, 3622, 3672, 3852, 4032, 4212, 4392, 4572, 4752, 4932, 5112, 5292, 5472, 5652,
    5832, 6012, 6192, 6372, 6552, 6732, 6912, 7400, 7700, 8000, 8400, 8800, 9270, 9750, 10240, 10800,
};
} // namespace

void StageChart::processAudio(float* samples, int frames, int64_t firstFrame,
                              std::span<const int16_t> dryPcm, int64_t dryFirstFrame) {
    struct Biquad {
        float b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        float apply(float sample, FilterHistory& history) const {
            const float output = b0 * sample + b1 * history.x1 + b2 * history.x2
                - a1 * history.y1 - a2 * history.y2;
            history = {sample, history.x1, output, history.y1};
            return output;
        }
    };
    const auto coefficients = [](double hz, double q, bool highPass) {
        const double omega = 2 * std::numbers::pi * hz / stageSampleRate;
        const double cosine = std::cos(omega);
        const double alpha = std::sin(omega) / (2 * q);
        const double reciprocal = 1 / (1 + alpha);
        const auto b0 = static_cast<float>((1 + (highPass ? cosine : -cosine)) * .5 * reciprocal);
        return Biquad{b0, (highPass ? -2.f : 2.f) * b0, b0,
                      static_cast<float>(-2 * cosine * reciprocal), static_cast<float>((1 - alpha) * reciprocal)};
    };
    struct HoldEffect {
        const Preset* parameters = nullptr;
        int type = 0, cycle = 1, subdivisions = 1, onFrames = 0, fadeFrames = 0, stopFrames = 0;
        int lead = 0, note = -1, flangerPasses = 0;
        int64_t start = 0, end = 0;
        float mix = 0, flangerDepth = 0, flangerDelay = 0, flangerSweep = 0, firstPassMix = 0;
        std::array<float, 32> repeatGains{};
        Biquad filter{};
    };
    struct TabEffect {
        TabHistory* history = nullptr;
        int type = 0, reduction = 1;
        float mix = 0, gain = 1;
        Biquad filter{};
    };
    std::array<HoldEffect, 4> holds;
    std::array<TabEffect, 2> tabs;
    const auto snapshot = tabControls_.load(std::memory_order_relaxed);
    std::array<uint32_t, 2> controls{static_cast<uint32_t>(snapshot) & tabControlMask,
                                  static_cast<uint32_t>(snapshot >> tabControlBits) & tabControlMask};
    // The original combines simultaneous knob control by maximum inward travel,
    // not by processing the same filter twice (which doubles its attenuation).
    if ((controls[0] >> tabFractionBits) != 0 &&
        (controls[0] >> tabFractionBits) == (controls[1] >> tabFractionBits)) {
        controls[0] = std::max(controls[0], controls[1]);
        controls[1] = 0;
    }
    const std::array ids{controls[0] >> tabFractionBits, controls[1] >> tabFractionBits};
    // A preset keeps its stereo history until both knobs have released it.
    for (const auto id : activeTabIds_) {
        if (id != 0 && id != ids[0] && id != ids[1]) tabHistory_[id - 1] = {};
    }
    activeTabIds_ = ids;
    const auto eqPosition = static_cast<int>(snapshot >> (2 * tabControlBits));
    const bool live = eqPosition >= 4;
    Biquad liveFilter{};
    float liveVolume = 1;
    if (live) {
        // 180644b30 configures DirectSound's parametric EQ in Hz, semitones, and dB.
        const double hz = std::clamp(liveEqFrequencies[eqPosition], 80, 16000);
        const double band = hz < 200 ? hz * .075 : 15 - std::max(0., hz - 1000) * .0003;
        const double boost = hz < 200 ? hz * .075 : 15 - std::max(0., hz - 1000) * .0005;
        const double omega = 2 * std::numbers::pi * hz / stageSampleRate;
        const double sine = std::sin(omega);
        const double alpha = sine * std::sinh(std::numbers::ln2 * band * omega / (24 * sine));
        const double a = std::pow(10., boost / 40);
        const double scale = 1 / (1 + alpha / a);
        const auto middle = static_cast<float>(-2 * std::cos(omega) * scale);
        liveFilter = {static_cast<float>((1 + alpha * a) * scale), middle,
                      static_cast<float>((1 - alpha * a) * scale), middle,
                      static_cast<float>((1 - alpha / a) * scale)};
        liveVolume = eqPosition < 95 ? .8f - (eqPosition - 4) * .0025274728f
            : eqPosition < 100 ? .57f : eqPosition < 120 ? .57f + (eqPosition - 100) * .0115f : .8f;
    } else {
        liveEqHistory_ = {};
    }
    bool active = live;
    for (int side = 0; side < 2; ++side) {
        const int index = holds_[side].load(std::memory_order_relaxed);
        for (int row = 0; row < 2; ++row) {
            const int part = 2 * side + row;
            int filterNote = -1;
            if (index >= 0) {
                const auto& note = notes[index];
                const auto& p = buttonPresets_[2 * (note.preset - 2) + row];
                auto& effect = holds[part];
                effect.parameters = &p;
                effect.type = static_cast<int>(p[0]);
                effect.cycle = note.fx[row].cycle;
                effect.start = frameAt(note.start);
                effect.end = frameAt(note.end);
                effect.mix = note.fx[row].mix;
                effect.lead = note.fx[row].lead;
                effect.note = index;
                if (effect.type == 1 || effect.type == 8) {
                    effect.subdivisions = std::clamp(static_cast<int>(p[1]), 1, 32);
                    effect.onFrames = static_cast<int>(effect.cycle * std::clamp(p[5], .1f, 1.f));
                    effect.fadeFrames = static_cast<int>(effect.onFrames * std::clamp(p[6], 0.f, 1.f));
                    const float decay = std::clamp(p[4], .1f, 1.f);
                    effect.repeatGains[0] = 1;
                    for (int repeat = 1; repeat < effect.subdivisions; ++repeat)
                        effect.repeatGains[repeat] = effect.repeatGains[repeat - 1] * decay;
                } else if (effect.type == 2) {
                    effect.cycle = std::max(1, effect.cycle / std::clamp(static_cast<int>(p[2]), 1, 32));
                } else if (effect.type == 3) {
                    effect.flangerDepth = std::clamp(p[5], 0.f, 4.f);
                    effect.flangerPasses = 1 + static_cast<int>(std::ceil(effect.flangerDepth));
                    effect.flangerDelay = std::clamp(p[2], .1f, 3.f) * (stageSampleRate * .001f);
                    effect.flangerSweep = std::clamp(p[4], 0.f, 100.f) * .01f;
                    effect.firstPassMix = effect.mix - (1 - effect.mix) * (effect.flangerPasses - 1 - effect.flangerDepth);
                } else if (effect.type == 4) {
                    effect.stopFrames = static_cast<int>(std::clamp(p[3], .1f, 2.f) * stageSampleRate);
                } else if (effect.type == 6 || effect.type == 11 || effect.type == 12) {
                    filterNote = index;
                    if (effect.type != 6) {
                        // Ordinary FX events have zero control endpoints (1802d9c20).
                        // At position zero LP uses the second frequency, HP the first.
                        const float hz = effect.type == 12 ? p[2] : p[3];
                        effect.filter = coefficients(std::max(1.f, hz), std::max(.1f, p[4]), effect.type == 12);
                    }
                }
                active |= effect.type != 0;
            }
            if (filterNote != activeFilterNotes_[part] || firstFrame != filterNextFrame_[part])
                holdFilterHistory_[part] = {};
            activeFilterNotes_[part] = filterNote;
            filterNextFrame_[part] = firstFrame + frames;
            if (holds[part].type != 3) flangerHistory_[part].note = -1;
        }
        const auto tab = controls[side];
        const auto id = ids[side];
        if (id != 0) {
            const auto& p = tabPresets_[id - 1];
            const auto position = static_cast<float>(tab & tabFractionMask) / tabFractionMask;
            const int type = static_cast<int>(p[0]);
            auto& effect = tabs[side];
            effect.history = &tabHistory_[id - 1];
            effect.type = type;
            const float phase = type == 1 ? 1 - position : position;
            float mix = p[1], q = p[4];
            // 1806bfa40 uses a 1–30 sweep and truncates the unassigned value.
            float reduction = 1 + 29 * position;
            double hz = type == 3 ? 0 : p[2] * std::pow(p[3] / p[2], phase);
            for (const auto& assignment : tabAssignments_[id - 1]) {
                const auto [parameter, from, to] = assignment;
                if (parameter == 1) mix = std::lerp(from, to, phase);
                else if (parameter == 2) {
                    if (type == 3) reduction = std::round(std::lerp(from, to, phase));
                    // A fixed 0 Hz assignment uses the cabinet filter's 1 Hz floor.
                    else if (from == to) hz = std::max(1.f, from);
                    else if (from > 0 && to > 0) hz = from * std::pow(to / from, phase);
                } else if (parameter == 3 && type != 3) q = std::lerp(from, to, phase);
            }
            effect.mix = std::clamp(mix, 0.f, 100.f) * .01f;
            if (type == 3) {
                effect.reduction = std::clamp(static_cast<int>(reduction), 1, 30);
            } else {
                q = std::max(.1f, q);
                effect.filter = coefficients(hz, q, type == 2);
                // Keep the cabinet's signed attenuation within unity gain on the mobile mix.
                effect.gain = std::clamp(static_cast<float>(1 - .04 * q), -1.f, 1.f);
            }
            active = true;
        }
    }
    if (!active) return;
    const auto pcm = [dryPcm, dryFirstFrame](int64_t frame, int channel) {
        const auto index = (frame - dryFirstFrame) * 2 + channel;
        return index >= 0 && static_cast<uint64_t>(index) < dryPcm.size() ? dryPcm[index] / 32768.f : 0.f;
    };
    for (int i = 0; i < frames; ++i) {
        const int64_t frame = firstFrame + i;
        for (int channel = 0; channel < 2; ++channel) {
            float sample = samples[i * 2 + channel];
            for (size_t part = 0; part < holds.size(); ++part) {
                auto& hold = holds[part];
                if (!hold.type || frame < hold.start || frame >= hold.end) continue;
                const auto& p = *hold.parameters;
                const int64_t time = frame - hold.start;
                auto& intermediate = intermediatePcm_[part / 2];
                const bool readIntermediate = part % 2 && notes[hold.note].storeIntermediate;
                if (readIntermediate) {
                    if (channel == 0 && (intermediate.note != hold.note || intermediate.next != frame)) {
                        intermediate.note = hold.note;
                        intermediate.first = frame;
                    }
                    intermediate.frames[time][channel] = sample;
                    if (channel == 1) intermediate.next = frame + 1;
                }
                const auto sourceSample = [&](int64_t at) {
                    if (readIntermediate && at >= intermediate.first && at <= frame)
                        return intermediate.frames[at - hold.start][channel];
                    return pcm(at, channel);
                };
                const int64_t elapsed = time + hold.lead;
                const auto phase = static_cast<int>(elapsed % hold.cycle);
                const float fraction = static_cast<float>(phase) / hold.cycle;
                float wet = sample;
                switch (hold.type) {
                    case 1: case 8: {
                        // 1806d1c10 repeats the first slice, decays each repeat, and
                        // fades the end of the audible portion before gating it.
                        const int repeat = static_cast<int>((elapsed / hold.cycle) % hold.subdivisions);
                        const float envelope = phase > hold.onFrames ? 0.f : hold.fadeFrames == 0 ? 1.f
                            : std::min(1.f, static_cast<float>(hold.onFrames - phase) / hold.fadeFrames);
                        wet = envelope * hold.repeatGains[repeat] * sourceSample(frame - int64_t{repeat} * hold.cycle);
                        break;
                    }
                    case 2: {
                        // The authored Gate uses the alternating 32/4 gain table
                        // at 180988a10. 1806d3980 scales each entry by .0322.
                        const int step = static_cast<int>((time / hold.cycle) % 2);
                        wet = sample * (step == 0 ? 1.0304f : .1288f);
                        break;
                    }
                    case 3: {
                        // 1806d1080 uses interpolated delay taps a quarter LFO
                        // period apart in stereo and cascades the authored passes.
                        auto& history = flangerHistory_[part];
                        if (channel == 0 && (history.note != hold.note || history.next != frame)) {
                            history.first = frame;
                            history.note = hold.note;
                        }
                        const double angle = fraction * 2 * std::numbers::pi + channel * std::numbers::pi / 2;
                        const double delay = hold.flangerDelay * (1 + hold.flangerSweep * std::sin(angle));
                        const int delayFrames = static_cast<int>(delay);
                        const float delayFraction = static_cast<float>(delay - delayFrames);
                        wet = sample;
                        for (int pass = 0; pass < hold.flangerPasses; ++pass) {
                            auto& input = history.input[pass];
                            input[frame % FlangerHistory::frames][channel] = wet;
                            const int64_t at = frame - delayFrames;
                            const float recent = at >= history.first ? input[at % FlangerHistory::frames][channel] : sourceSample(at);
                            const float older = at - 1 >= history.first
                                ? input[(at - 1) % FlangerHistory::frames][channel] : sourceSample(at - 1);
                            const float mix = pass == 0 ? hold.firstPassMix : hold.mix;
                            wet = std::lerp(wet, std::lerp(recent, older, delayFraction), mix);
                        }
                        if (hold.flangerDepth >= 1) wet *= 1.5f;
                        if (channel == 1) history.next = frame + 1;
                        break;
                    }
                    case 11: case 12: {
                        const float filtered = hold.filter.apply(sample, holdFilterHistory_[part][channel]);
                        sample = std::lerp(sample, filtered, hold.mix) * (1 - .04f * std::max(.1f, p[4]));
                        continue;
                    }
                    case 6: {
                        // NABLA 1806c6270 -> 1806d3150: the bundled Wobble presets
                        // use a triangular sweep in log frequency. Refresh both
                        // channels from the same chart-relative sample position.
                        constexpr int coefficientFrames = 32;
                        if (channel == 0 && (i == 0 || time % coefficientFrames == 0)) {
                            const double sweep = static_cast<double>((time / coefficientFrames * coefficientFrames) % hold.cycle) / hold.cycle;
                            const double low = std::min(p[4], p[5]), high = std::max(p[4], p[5]);
                            const double hz = low * std::pow(high / low, 1 - std::abs(2 * sweep - 1));
                            hold.filter = coefficients(hz, p[7], false);
                        }
                        wet = hold.filter.apply(sample, holdFilterHistory_[part][channel]);
                        break;
                    }
                    case 4: {
                        // 1806d2360 advances the wet source at a decreasing rate
                        // and fades to zero over the authored stop time.
                        wet = 0;
                        if (time < hold.stopFrames) {
                            const double slope = std::clamp(p[2], 1.f, 10.f) / hold.stopFrames;
                            const double b = 1 - slope * .5;
                            const double elapsed = std::max(0., time - 1. + slope);
                            // Invert the accumulated wait between source frames.
                            const auto source = std::min(time,
                                1 + static_cast<int64_t>(2 * elapsed / (b + std::sqrt(b * b + 2 * slope * elapsed))));
                            wet = sourceSample(hold.start + source) * (1 - static_cast<float>(time) / hold.stopFrames);
                        }
                        break;
                    }
                    case 10: {
                        const auto progress = static_cast<float>(time) / std::max<int64_t>(1, hold.end - hold.start);
                        wet = sourceSample(hold.start + std::llround(time * (1 - progress * .5f))) * (1 - progress);
                        break;
                    }
                    case 5: wet = sample * std::min(1.f, static_cast<float>(phase) / std::max<int64_t>(1, frameAt(p[4] + p[5]))); break;
                    case 7: wet = sourceSample(frame - phase % std::max(1, static_cast<int>(p[2]))); break;
                }
                const bool usesAuthoredEnvelope = hold.type == 1 || hold.type == 2 || hold.type == 3 ||
                                                  hold.type == 4 || hold.type == 8;
                const float edge = usesAuthoredEnvelope ? 1.f
                    : std::min(1.f, static_cast<float>(std::min(time, hold.end - frame)) / 80);
                sample += (wet - sample) * (hold.type == 3 ? 1.f : hold.mix) * edge;
                if (hold.type == 6) sample *= 1 - .04f * p[7] * edge;
            }
            for (int side = 0; side < 2; ++side) {
                const auto& tab = tabs[side];
                if (tab.type == 0) continue;
                float wet;
                if (tab.type == 3) {
                    // 1806d18c0 holds its input within each 512-frame cabinet DSP block.
                    // Keep the phase through BASS callbacks and consume preceding FX output.
                    constexpr int blockFrames = (512 * stageSampleRate + 22050) / 44100;
                    auto& history = *tab.history;
                    if (history.blockFrame == 0) history.reduction = tab.reduction;
                    if (history.blockFrame % history.reduction == 0) history.held[channel] = sample;
                    wet = history.held[channel];
                    if (channel == 1 && ++history.blockFrame == blockFrames) history.blockFrame = 0;
                } else {
                    wet = tab.filter.apply(sample, tab.history->filter[channel]);
                }
                sample = (sample + (wet - sample) * tab.mix) * tab.gain;
            }
            if (live) sample = liveFilter.apply(sample * liveVolume, liveEqHistory_[channel]);
            samples[i * 2 + channel] = std::clamp(sample, -1.f, 1.f);
        }
    }
}

} // namespace sdvx
