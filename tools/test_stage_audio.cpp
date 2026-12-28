// Synthetic host test; no game assets, SDL or audio device.
#include "chart/stage_chart.h"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using nlohmann::json;
using sdvx::StageChart;
constexpr int rate = sdvx::stageSampleRate;
constexpr int start = rate * 3 / 2;
constexpr int end = rate * 9 / 4;
constexpr int extent = end + 333;
constexpr int gateCycle = rate / 16;   // 1/8 beat at 120 BPM
constexpr int repeatCycle = rate * 3 / 16; // 3/4 beat, split into two
constexpr int tap = start + repeatCycle / 2;
constexpr int probe = tap + repeatCycle;
constexpr auto gate = "2,100,1,0.125";
constexpr auto repeat = "1,2,100,0.75,0.5,1,0";
constexpr auto off = "0";

json chart(const char* first, const char* second) {
    json tables = json::object();
    for (auto name : {"chip", "fx_chip_special", "hold_wide", "hold_narrow",
                      "laser_track", "laser_slam"}) {
        tables[name] = json::array({{{"from_seconds", -0.08}, {"result_id", 5}},
                                    {{"from_seconds", 0.08}, {"result_id", 10}}});
    }
    return {
        {"bpm", 120}, {"ticks_per_quarter", 48},
        {"chart_end", {{"time_ms", 3000}, {"tick", 288}}},
        {"controllers", json::array()}, {"judgment", {{"tables", tables}}},
        {"other_vox_sections", {{"FXBUTTON EFFECT INFO", {first, second}}}},
        {"events", json::array({
            {{"track", 2}, {"tick", 144}, {"time_ms", 1500}, {"fields", {0, 2, 0}},
             {"hold_end", {{"tick", 216}, {"time_ms", 2250}}}}
        })}
    };
}

using Pcm = std::vector<float>;

void require(bool pass, std::string_view test) {
    if (!pass) throw std::runtime_error(std::string(test));
}

void close(float actual, float expected, std::string_view test) {
    if (!std::isfinite(actual) || std::abs(actual - expected) > 2e-6f) {
        std::cerr << test << ": expected " << expected << ", got " << actual << '\n';
        throw std::runtime_error(std::string(test));
    }
}

float gain(int at) {
    return ((at - start) / gateCycle) % 2 == 0 ? 1.0304f : .1288f;
}

void process(StageChart& stage, Pcm& out, const std::vector<int16_t>& pcm,
             int first, int last) {
    stage.processAudio(out.data() + 2 * first, last - first, first, pcm);
}

Pcm render(const char* first, const char* second, const Pcm& dry,
           const std::vector<int16_t>& pcm, bool split = false) {
    StageChart stage(chart(first, second), false, false, false);
    stage.press(4, 1500);
    Pcm output = dry;
    if (split) {
        // Deliberately put the earlier tap and later repeated sample in different callbacks.
        process(stage, output, pcm, 0, start + 67);
        process(stage, output, pcm, start + 67, start + repeatCycle + 17);
        process(stage, output, pcm, start + repeatCycle + 17, extent);
    } else {
        process(stage, output, pcm, 0, extent);
    }
    return output;
}
} // namespace

int main() try {
    std::vector<int16_t> pcm(extent * 2);
    Pcm dry(pcm.size());
    for (int i = 0; i < extent; ++i) {
        pcm[2 * i] = static_cast<int16_t>(2800 + i % 997);
        pcm[2 * i + 1] = static_cast<int16_t>(-4900 + i % 613);
        for (int c = 0; c < 2; ++c) dry[2 * i + c] = pcm[2 * i + c] / 32768.f;
    }

    const auto bypass = render(off, off, dry, pcm);
    const auto gateOnly = render(gate, off, dry, pcm);
    const auto repeatOnly = render(off, repeat, dry, pcm);
    const auto chain = render(gate, repeat, dry, pcm);
    const auto swapped = render(repeat, gate, dry, pcm);
    const auto chunked = render(gate, repeat, dry, pcm, true);
    require(bypass == dry, "disabled stages must be dry");

    for (int c = 0; c < 2; ++c) {
        const auto at = 2 * probe + c;
        const float earlier = dry[2 * tap + c];
        close(gateOnly[at], dry[at] * gain(probe), "gate-only control");
        close(repeatOnly[at], earlier * .5f, "retrigger-only control");
        close(chain[at], earlier * gain(tap) * .5f, "row two must read prior row-one output");
        close(swapped[at], earlier * .5f * gain(probe), "swapped rows must use current gate phase");
        require(std::abs(swapped[at] - chain[at]) > .01f, "row order must change the result");
        close(chain[2 * (start - 1) + c], dry[2 * (start - 1) + c], "pre-hold dry");
        close(chain[2 * start + c], dry[2 * start + c] * gain(start), "hold starts on first frame");
        close(chain[2 * end + c], dry[2 * end + c], "hold ends before tail frame");
    }
    for (size_t i = 0; i < chain.size(); ++i)
        close(chunked[i], chain[i], "contiguous split callbacks must preserve stereo history");

    StageChart interrupted(chart(gate, repeat), false, false, false);
    interrupted.press(4, 1500);
    Pcm discontinuous = dry;
    process(interrupted, discontinuous, pcm, start, tap + 100);
    process(interrupted, discontinuous, pcm, probe, probe + 123);
    for (int c = 0; c < 2; ++c)
        close(discontinuous[2 * probe + c], dry[2 * tap + c] * .5f,
              "noncontiguous callback must not reuse stale intermediate audio");

    StageChart released(chart(gate, repeat), false, false, false);
    released.press(4, 1500);
    Pcm earlyRelease = dry;
    constexpr int releaseAt = start + rate / 8;
    process(released, earlyRelease, pcm, start, releaseAt);
    released.release(4, 1625);
    process(released, earlyRelease, pcm, releaseAt, extent);
    require(std::equal(earlyRelease.begin() + 2 * releaseAt, earlyRelease.end(),
                       dry.begin() + 2 * releaseAt), "early release must restore dry audio");

    std::cout << "PASS: chained FX order, stereo history, discontinuity and release\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
}
