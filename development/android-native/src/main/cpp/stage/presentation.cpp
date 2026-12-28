#include "stage/internal.h"
#include "graphics/widgets.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numbers>
#include <random>

namespace sdvx {

using namespace stage_detail;

namespace {
constexpr std::array<std::string_view, 5> chainMilestoneClips{
    "eff_combo_01", "eff_combo_02", "eff_combo_03", "eff_combo_04", "eff_combo_05"
};
} // namespace

namespace stage_detail {

bool StagePostEffects::apply(const StageCue& cue, size_t index) {
    using Member = Curve StagePostEffects::*;
    using Entry = std::pair<std::string_view, Member>;
    static constexpr Entry properties[]{
        {"ChromaticAbberationStrength", &StagePostEffects::chromatic},
        {"ChromaticAberrationStrength", &StagePostEffects::chromatic},
        {"RadicalBlurStrength", &StagePostEffects::radialBlur},
        {"RadicalBlurCenterPositionX", &StagePostEffects::radialX},
        {"RadicalBlurCenterPositionY", &StagePostEffects::radialY},
        {"CrtMonitorEffectDistortion", &StagePostEffects::crtDistortion},
        {"CrtMonitorEffectActive", &StagePostEffects::crtActive},
        {"CrtMonitorEffectSpeed", &StagePostEffects::crtSpeed},
        {"CrtMonitorEffectScanLineStrength", &StagePostEffects::crtScanline},
        {"CrtMonitorEffectDarkEdge", &StagePostEffects::crtDarkEdge},
        {"SimpleNoiseWholeNoiseStrength", &StagePostEffects::noiseStrength},
        {"SimpleNoiseWholeNoiseShift", &StagePostEffects::noiseShift},
        {"SimpleNoiseRandomNoisePercent", &StagePostEffects::noiseRandom},
        {"SimpleNoiseStartMaskRegion", &StagePostEffects::noiseStart},
        {"SimpleNoiseEndMaskRegion", &StagePostEffects::noiseEnd},
        {"LuminousEffectStrength", &StagePostEffects::luminousStrength},
        {"LuminousEffectRenderStrengthMax", &StagePostEffects::luminousMax},
        {"LuminousEffectRenderStrengthAdd", &StagePostEffects::luminousAdd},
    };
    if (cue.name == "ColorConversionMode") conversion[index].mode.apply(cue);
    else if (cue.name == "ColorConversionStrength") conversion[index].strength.apply(cue);
    else if (cue.name == "RandomShakenone")
        shake = {cue.time, cue.end, std::stof(cue.parameters[0]), std::stof(cue.parameters[1])};
    else if (const auto i = std::ranges::find(properties, cue.name, &Entry::first); i != std::end(properties))
        (this->*(i->second)).apply(cue);
    else return false;
    return true;
}

void StagePostEffects::drawChromatic(Render& render, double time, bool includeRadial) const {
    const auto chromaticStrength = chromatic.at(time);
    const auto radialStrength = includeRadial ? radialBlur.at(time) : 0;
    const auto amplitude = shake.at(time);
    if (chromaticStrength != 0 || radialStrength != 0 || amplitude != 0) {
        Vec2 offset{};
        if (amplitude != 0) {
            // 18036cfc0 independently samples a signed factor for each axis.
            std::minstd_rand random(static_cast<unsigned>(std::floor(time * .12)));
            const auto sample = [&] { return std::uniform_real_distribution<float>(-1, 1)(random) * amplitude; };
            offset = {sample() / Width, -sample() / Height};
        }
        render.stagePostEffect(chromaticStrength, radialStrength, 0, false,
                               {radialX.at(time), 1 - radialY.at(time)}, 0, 0, 0, offset);
    }
}

void StagePostEffects::drawNoise(Render& render, double time) const {
    const auto wholeNoise = static_cast<uint16_t>(static_cast<int>(noiseStrength.at(time)));
    const auto wholeShift = static_cast<uint8_t>(static_cast<int>(noiseShift.at(time)));
    const auto chance = noiseRandom.at(time);
    if (wholeNoise || wholeShift || chance > 0) {
        // 180394640 adds and moves horizontal bands. 180394890 packs
        // shift, high strength and low strength in one row texel.
        using Row = std::array<uint8_t, 4>;
        std::array<Row, static_cast<size_t>(Height)> rows;
        rows.fill({wholeShift, uint8_t(wholeNoise >> 8), uint8_t(wholeNoise), 255});
        const int tick = int(std::floor(time * .12));
        for (int born = std::max(0, tick - 96); born <= tick; ++born) {
            std::minstd_rand random(1 + static_cast<unsigned>(born) * 4099);
            const auto roll = [&](int low, int high) { return std::uniform_int_distribution<int>(low, high)(random); };
            if (roll(0, 100) >= noiseRandom.at(born / .12)) continue;
            const int y = roll(1, rows.size()), height = roll(1, rows.size() / 8);
            const int lifetime = roll(100, 800);
            const auto age = time - born / .12;
            if (age > lifetime) continue;
            const int top = y + int(roll(-192, 192) * age / lifetime);
            const int strength = roll(128, 9182);
            std::fill(rows.begin() + std::clamp(top, 0, int(rows.size())),
                      rows.begin() + std::clamp(top + height, 0, int(rows.size())),
                      Row{uint8_t(roll(0, 255)), uint8_t(strength >> 8), uint8_t(strength), 255});
        }
        const auto start = size_t(std::clamp(noiseStart.at(time), 0.f, 1.f) * rows.size());
        const auto end = size_t(std::clamp(noiseEnd.at(time), 0.f, 1.f) * rows.size());
        if (end > start) std::fill(rows.begin() + start, rows.begin() + end, Row{0, 0, 0, 255});
        render.stageNoise(std::as_bytes(std::span{rows}), tick % 4096);
    }
}

void StagePostEffects::drawCrt(Render& render, double time) const {
    if (crtActive.at(time) > 0)
        render.stagePostEffect(0, 0, crtDistortion.at(time), true, {.5f, .5f},
                               float(time / 1000) * crtSpeed.at(time), crtScanline.at(time), crtDarkEdge.at(time));
}

bool StagePostEffects::active(int effect, size_t index, double time) const {
    switch (effect) {
    case 0: return chromatic.at(time) != 0 || shake.at(time) != 0;
    case 1: return conversion[index].strength.at(time) != 0;
    case 2: return radialBlur.at(time) != 0;
    case 3: return noiseStrength.at(time) != 0 || noiseShift.at(time) != 0 || noiseRandom.at(time) > 0;
    case 4: return crtActive.at(time) > 0;
    case 5: return luminousMax.at(time) > 0 || luminousAdd.at(time) > 0;
    }
    return false;
}

void StagePostEffects::draw(Render& render, int effect, size_t index, double time) const {
    switch (effect) {
    case 0: drawChromatic(render, time, false); break;
    case 1: render.stageColorConversion(int(conversion[index].mode.at(time)), conversion[index].strength.at(time)); break;
    case 2: render.stagePostEffect(0, radialBlur.at(time), 0, false,
                                   {radialX.at(time), 1 - radialY.at(time)}, 0, 0, 0); break;
    case 3: drawNoise(render, time); break;
    case 4: drawCrt(render, time); break;
    case 5: render.stageLuminous(luminousStrength.at(time), luminousMax.at(time), luminousAdd.at(time)); break;
    }
}

} // namespace stage_detail

namespace {
void number(Render& render, int value, int minimum, float right, float y, float height, std::string_view family) {
    std::string path = "hud/" + std::string(family) + "_0.png";
    const size_t digit = path.size() - 5;
    do {
        path[digit] = static_cast<char>('0' + value % 10);
        const auto size = render.imageSize(path);
        const auto width = size.y > 0 ? size.x * height / size.y : height * .7f;
        right -= width;
        render.image(path, {right, y, width, height});
        value /= 10;
    } while (--minimum > 0 || value > 0);
}
} // namespace

void Stage::Impl::drawOriginalStage(double now, double time, const Projection& projection, float autoTilt, float angle) {
    const auto center = projection.tunnelCenter();
    constexpr int playfield = 55, brightness = 53, judgeLine = 52, hitEffects = 51;
    constexpr int cursor = 49, console = 48, controls = 47, combo = 45, comboMilestone = 44;
    constexpr int hud = 41, hudTrack = 39, ending = 37, ready = 35;
    constexpr std::array gameplay{playfield, brightness, judgeLine, hitEffects, cursor,
                                   console, controls, combo, comboMilestone, hud, hudTrack, ending, ready};
    std::array<int, 83> order;
    auto end = std::ranges::copy(gameplay, order.data()).out;
    if (megamix) {
        *end++ = 59;
        *end++ = 58;
        *end++ = 57;
    }
    end = std::ranges::copy(scene.drawPriorities(), end).out;
    const auto passes = scene.postPasses();
    using Output = StagePostPass::Output;
    const auto active = [&](size_t index) {
        if (passes[index].output != Output::Filtered) return scene.postMovieActive(index);
        size_t conversionIndex = 0;
        return std::ranges::any_of(passes[index].effects, [&](int effect) {
            return postEffects[index].active(effect, effect == 1 ? conversionIndex++ : 0, time);
        });
    };
    std::array<bool, 2> enabled{};
    for (size_t index = 0; index < passes.size(); ++index) {
        enabled[index] = active(index);
        if (!enabled[index] && passes[index].output != Output::Inversion) continue;
        if (enabled[index]) *end++ = passes[index].outputPriority;
        *end++ = passes[index].firstPriority;
        *end++ = passes[index].endPriority - 1;
    }
    std::sort(order.data(), end, std::greater<>());
    end = std::unique(order.data(), end);
    const auto draw = [&](auto&& self, int ceiling, int floor, unsigned capturing) -> void {
        for (auto entry = order.data(); entry != end; ++entry) {
            const int priority = *entry;
            if (priority > ceiling || priority < floor) continue;
            bool rangesCaptured = false;
            for (size_t index = 0; index < passes.size(); ++index) {
                const auto& pass = passes[index];
                if ((!enabled[index] && pass.output != Output::Inversion) ||
                    (capturing & (1u << index)) || pass.endPriority - 1 != priority) continue;
                render.captureStageLayer(StageCaptureTargets[index], [&] {
                    self(self, priority, pass.firstPriority, capturing | (1u << index));
                });
                if (!enabled[index]) {
                    render.quad(StageCaptureTargets[index], {{{0, 0}, {Width, 0}, {Width, Height}, {0, Height}}},
                                White, Transparent, Blend::Alpha, {0, 1, 1, -1});
                }
                while (entry + 1 != end && entry[1] >= pass.firstPriority) ++entry;
                rangesCaptured = true;
                break;
            }
            if (!rangesCaptured) {
                scene.drawAtPriorities(time, center, projection.pitch, autoTilt, angle, priority, priority + 1);
                switch (priority) {
                case 59: case 58: case 57:
                    if (megamix) megamix->drawBack(render, clock, priority, player);
                    break;
                case playfield: drawPlayfield(now, time, projection); break;
                case brightness:
                    if (options.brightness < 100)
                        render.rect({0, 0, Width, Height}, {0, 0, 0, (100 - options.brightness) * .01f});
                    break;
                case judgeLine: drawConsole(now, projection, time, ConsoleLayer::JudgeLine); break;
                case hitEffects:
                    drawConsole(now, projection, time, ConsoleLayer::ButtonHits);
                    drawConsole(now, projection, time, ConsoleLayer::LaserHits);
                    break;
                case cursor: drawConsole(now, projection, time, ConsoleLayer::LaserCursor); break;
                case console: drawConsole(now, projection, time, ConsoleLayer::Body); break;
                case controls: drawConsole(now, projection, time, ConsoleLayer::ButtonsAndKnobs); break;
                case combo: drawCombo(now, false); break;
                case comboMilestone:
                    drawCombo(now, true);
                    drawJudgments(now);
                    break;
                case hud: drawHud(now); break;
                case hudTrack: drawHudTrack(); break;
                case ending:
                    if (endDuration > 0 && megamix) {
                        const double at = std::max(0.0, now - phaseAt);
                        const double entry = render.afpDuration("megamix/hud", "finish", "in");
                        render.afp("megamix/hud", "finish", at < entry ? "in" : "loop",
                                   at < entry ? at : at-entry, at >= entry);
                    } else if (endDuration > 0)
                        render.afp("stage_end", endingAnimations[static_cast<size_t>(outcome)], "0",
                                   std::max(0.0, now - phaseAt));
                    break;
                case ready: {
                    if (phase != Phase::Ready) break;
                    const double age = phaseAt < 0 ? 0 : std::max(0., now - phaseAt);
                    if (!megamix || age < turnAt) {
                        render.afp("stage_ready", "ready", megamix ? "megamix_out" : "matching_out", age);
                        break;
                    }
                    if (age >= readyDuration - megamixSyncMs) break;
                    const double turnAge = age - turnAt;
                    const bool closing = turnAge > megamixTurnDisplayMs;
                    const auto intro = render.afpDuration("megamix/hud", "lot_turn", "in");
                    const auto text = selection.megamix->playerFirst ? "megamix/hud/text_your_senkou.png"
                                                                    : "megamix/hud/text_your_koukou.png";
                    render.afp("megamix/hud", "lot_turn", closing ? "out" : turnAge < intro ? "in" : "in_end",
                               closing ? turnAge - megamixTurnDisplayMs : turnAge, false, {0,0,Width,Height},
                               {{"text", text}});
                    break;
                }
                }
            }
            const int output = *entry;
            for (size_t index = 0; index < passes.size(); ++index) {
                const auto& pass = passes[index];
                if (!enabled[index] || (capturing & (1u << index)) || pass.outputPriority != output) continue;
                const auto& effect = postEffects[index];
                std::string_view source = StageCaptureTargets[index];
                if (pass.output == Output::Inversion) {
                    scene.drawPostInversion(index, source);
                } else if (pass.output == Output::Movie) {
                    scene.drawPostMovie(source, [&](size_t step, std::string_view input, std::string_view target) {
                        const int type = pass.effects[step];
                        if (!effect.active(type, 0, time)) return false;
                        render.filterStageLayer(input, target, [&] { effect.draw(render, type, 0, time); });
                        return true;
                    });
                } else {
                    size_t conversionIndex = 0, nextTarget = 0;
                    for (const int type : pass.effects) {
                        const auto parameter = type == 1 ? conversionIndex++ : 0;
                        if (!effect.active(type, parameter, time)) continue;
                        const auto target = StageFilterTargets[nextTarget++ % StageFilterTargets.size()];
                        render.filterStageLayer(source, target, [&] { effect.draw(render, type, parameter, time); });
                        source = target;
                    }
                    render.quad(source, {{{0, 0}, {Width, 0}, {Width, Height}, {0, Height}}},
                                White, Transparent, Blend::Alpha, {0, 1, 1, -1});
                }
            }
        }
    };
    draw(draw, order.front(), end[-1], 0);
}

void Stage::Impl::drawHud(double now) {
    const auto& chart = *playChart;
    if (megamix) {
        megamix->drawHud(render, clock, startedAt < 0 ? 0 : now - startedAt, chart.bpmAt(clock), options, player);
        return;
    }
    if (startHeld) hudBindings.erase("pt_sousa");
    else hudBindings["pt_sousa"] = "";
    const auto& stats = chart.stats();
    if (int score = chart.score(); score != displayedScore) {
        displayedScore = score;
        for (int digit = 0; digit < 8; ++digit) {
            auto& binding = hudBindings["score_" + std::string(digit + 1, '0') + "_usr"];
            binding.path = "hud/num_score_" + std::to_string(score % 10) + ".png";
            binding.tint = digit > 0 && score == 0 ? ScoreLeadingZero : White;
            score /= 10;
        }
    }
    const bool permissive = options.permissiveRate >= 0;
    if (permissive) {
        hudBindings["gauge_effective"] = "hud/gauge_permissiv.png";
    } else if (stats.ultra) {
        hudBindings["gauge_effective"] = options.ars ? "hud/gauge_ultra_ars.png" : "hud/gauge_ultra.png";
    } else if (stats.excessive) {
        hudBindings["gauge_effective"] = "cabinet/gauge_excessive.png";
    } else {
        hudBindings.erase("gauge_effective");
    }
    char chain[16];
    std::snprintf(chain, sizeof(chain), "%04d", stats.maxChain);
    char speed[16];
    std::snprintf(speed, sizeof(speed), "%.2f", options.speed);
    const auto left = static_cast<int>(std::ceil(std::max(0.0, options.practiceUntil > 0
        ? options.practiceUntil - now : 300000 - clock) / 1000));
    char timer[16];
    std::snprintf(timer, sizeof(timer), "%02d:%02d", left / 60, left % 60);
    // Offline play uses NABLA hud_main. Its FRAME labels retain the authored layout.
    render.afp("hud", "hud_main", options.exScore ? "hud_loop_ex" : "hud_loop", 0, false, {0, 0, Width, Height}, hudBindings);
    if (selection.arena) {
        const auto live = standings(clock);
        // top_frame.monitor01..03 and hud_main.stagemain_mine use
        // the same 75% small_1_stagemain card and ranking slot.
        const auto rank = [&](int seat, float x, float y) {
            render.image("arena/hud/ranking_no_0" + std::to_string(live.ranks[seat]) + ".png",
                         {x + 288.75f, y + 15, 45, 42});
        };
        for (int i = 1; i < 4; ++i) {
            const float x = 12.f + 343 * (i - 1);
            render.afp("hud", "small_1_stagemain", "0", 0, false, {x,-.5f,450,375});
            drawProfileCard(render, {x+56.25f,6.25f,225,225}, cpuCard(i), true);
            drawHorizontalLevel(render, selection.arena->opponents, {x+55.5f,228.06f,103.5f,25.875f});
            const int frame = int(std::lround(live.gauges[i-1] * 320));
            render.afp("arena/hud", "gauge_effective_rival", "0_per", frame * 1000. / 120 + .01, false,
                       {x+281.25f,6.25f,15,225});
            const bool ex = selection.arena->ultimate;
            number(render, ex ? live.exScores[i] : live.scores[i], ex ? 5 : 8, x+279, 234, 15, "num_score_small");
            rank(i, x, -.5f);
        }
        rank(0, -46, 729.5f);
    }
    // 18042f648 seeks track_time_usr by truncating progress * music_end.
    const int progressFrame = static_cast<int>(std::clamp(clock / chart.endMs, 0.0, 1.0) * 1000);
    render.afp("hud", "hud_time", "music_start", progressFrame * 1000.0 / 120 + .01,
               false, {210, 262, 660, 30});
    render.text(chain, 845, 488, 23, White, TextAlign::Center, 90, TextFont::Display);
    render.text(std::to_string(int(chart.bpmAt(clock))), 199, 479, 24, White, TextAlign::Center, 70, TextFont::Display);
    render.text(speed, 141, 528, 24, White, TextAlign::Center, 70, TextFont::Display);
    render.text(timer, 172, 697, 23, White, TextAlign::Center, 88, TextFont::Display);
    if (options.practiceUntil > 0) render.text(options.autoRetry ? "ON" : "OFF", 984, 1857, 17);
    if (options.autoPlay) render.text("AUTO", 933, 1857, 20, White, TextAlign::Right, 85, TextFont::Display);
    if (options.exScore) {
        // hud_score_ex.score_exscore_usr, 1804412ff.
        char ex[16];
        std::snprintf(ex, sizeof(ex), "%05d", chart.exScore());
        render.text(ex, 971, 465, 25.6f, White, TextAlign::Center, 94, TextFont::Display, 4, {.125f,.125f,.125f,1});
    }
}

void Stage::Impl::drawHudTrack() {
    const auto& chart = *playChart;
    if (megamix) return;
    const auto& stats = chart.stats();
    const double gauge = std::clamp(stats.gauge, 0., 1.);
    const int gaugeFrame = static_cast<int>(std::lround(gauge * 500));
    const auto gaugeAnimation = options.permissiveRate >= 0 ? "gauge_permissive_stagemain"
        : stats.ultra ? "gauge_ultra_stagemain"
        : stats.excessive ? "gauge_excessive_stagemain" : "gauge_effective_stagemain";
    char gaugeText[16];
    std::snprintf(gaugeText, sizeof(gaugeText), "%.1f", gauge * 100.);
    render.afp("hud", gaugeAnimation, "0_per", gaugeFrame * 1000.0 / 120 + .01,
        false, {860, 578, 160, 530}, gaugeBindings);
    render.text(gaugeText, 910, 1100 - gaugeFrame, 17, White, TextAlign::Right, 46, TextFont::Display);
    render.text(title, 382, 285, 21, White, TextAlign::Left, 450, TextFont::MaruGothicW4);
    // HudTrack registers level_usr and title as separate p39 layers.
    drawHorizontalLevel(render, selection, {13, 385, 200, 50});
    // HudStagemainBase binds this original child at 75% on p39.
    render.afp("hud", "small_1_stagemain", "0", 0, false, {-46,729.5f,450,375});
    drawProfileCard(render, {10.25f,736.25f,225,225}, player);
    drawHorizontalLevel(render, selection, {9.5f,958.06f,103.5f,25.875f});
    if (previousBest > 0) number(render, previousBest, 8, 233, 964, 15, "num_score_small");
}

void Stage::Impl::drawCombo(double now, bool milestone) {
    if (milestone && chainMilestone > 0) {
        // 180434575–180434623 uses eff_combo_05 for every milestone from 500 on.
        const auto clip = chainMilestoneClips[std::min<size_t>(chainMilestone, chainMilestoneClips.size()) - 1];
        const double elapsed = now - chainMilestoneAt;
        if (elapsed < render.afpDuration("hud_chain", "eff_chain", clip)) {
            render.afp("hud_chain", "eff_chain", clip, elapsed, false, {0, 0, Width, Height}, milestoneBindings);
        }
    }
    if (!milestone && now < chainVisibleUntil) {
        render.afp("hud_chain", "chain", "0", 0, false, {0, 0, Width, Height}, chainBindings);
    }
}

void Stage::Impl::drawJudgments(double now) {
    if (options.timingPosition == 4) return;
    // GameJudgeComboView 180433c70: two fixed columns, or a single centered column.
    constexpr std::array<float, 4> positionOffset{0, 228, -489, -264};
    const float baseline = 1063 + positionOffset[options.timingPosition];
    const bool both = options.cueStyle != 0 && options.timingMsStyle != 0;
    for (size_t i = 0; i < timingCues.size(); ++i) {
        const auto& cue = timingCues[i];
        if (cue.at < 0 || now - cue.at >= 750) continue;
        const bool early = cue.result < judgmentCritical;
        const bool near = cue.result == 2 || cue.result == 8;
        const float alpha = (static_cast<int64_t>(now) % 125 < 62 ? 1.f : .85f) * (160.f / 255);
        Color tint{1, 1, 1, alpha};
        Color outline{.667f, .667f, .667f, alpha};
        if (options.timingColor) {
            outline = early ? Color{1, .4f, .6f, alpha} : Color{.4f, .6f, 1, alpha};
            tint = near ? (early ? Color{1, .4f, .4f, alpha} : outline)
                        : (early ? Color{1, .8f, .8f, alpha} : Color{.8f, 1, 1, alpha});
        }
        char offset[24];
        if (i == 1) std::snprintf(offset, sizeof(offset), "%c%.1fms", early ? '+' : '-', std::abs(cue.offsetMs));
        const std::string_view text = i == 1 ? offset : early ? "EARLY" : "LATE";
        render.text(text, both ? (i == 0 ? 450.f : 630.f) : 540.f, baseline, 26, tint,
                    TextAlign::Center, 0, TextFont::Display, 3, outline);
    }
}

void Stage::draw(double now) {
    auto& s = *impl_;
    if (landscape()) {
        s.megamix->drawPad(s.render, s.clock, s.options);
        return;
    }
    const double drawTime = stageDrawTime(s.clock,s.options.displayOffset);
    const auto pitch = s.pitch.at(drawTime), radius = s.radius.at(drawTime);
    constexpr float radians = std::numbers::pi_v<float> / 180;
    const float autoTilt = s.roll * 10 * radians;
    // BIL_RotZ dispatch (180425ab0) reverses the authored rotation in mirror mode.
    const float billboardAngle = s.billboardRotation.at(drawTime) * (s.options.mirror ? -1.f : 1.f);
    const float angle = autoTilt + billboardAngle;
    const Projection projection{
        pitch, radius, s.morph.at(drawTime) * .125f * 61, std::cos(angle), std::sin(angle)
    };
    s.drawOriginalStage(now, drawTime, projection, autoTilt, angle);
    if (s.touchControls && s.phase == Impl::Phase::Playing) s.drawTouchButtons();
}

} // namespace sdvx
