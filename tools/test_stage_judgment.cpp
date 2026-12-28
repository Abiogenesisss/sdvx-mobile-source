// Host regression using the user's 2026101300 VOX and exported judgment tables.
#include "chart/stage_chart.h"
#include "chart/vox.h"

#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using nlohmann::json;
using sdvx::StageChart;

void require(bool pass, const char* message) {
    if (!pass) throw std::runtime_error(message);
}
}

int main(int argc, char** argv) try {
    if (argc != 2) throw std::runtime_error("Expected the path to src/main/assets");
    const std::filesystem::path assets(argv[1]);
    std::ifstream file(assets / "music/1580_666_roughsketch/1580_666_roughsketch_5m.vox", std::ios::binary);
    const auto tables = json::parse(std::ifstream(assets / "songs/judgment.json"));
    const auto source = sdvx::parseVox(std::string(std::istreambuf_iterator<char>(file), {}), tables, 11517);
    const auto section = [&](int track, int first, int last) {
        auto chart = source;
        auto& events = chart["events"].get_ref<json::array_t&>();
        std::erase_if(events, [&](const json& row) {
            const int tick = row.at("tick");
            return row.at("track") != track || tick < first || tick > last;
        });
        return StageChart(chart, false, false, false);
    };

    // BT-A: 070,04,00 and 071,01,00 are just 90.09 ms apart.
    constexpr int headTick = 70 * 192;
    auto pair = section(3, headTick - 48, headTick);
    const double chip = pair.timeAt(headTick - 48), head = pair.timeAt(headTick);
    pair.press(0, chip);
    require(pair.stats().chain == 1 && pair.exScore() == 5 && !pair.holding(0), "chip reused by hold");
    pair.advance(head + 110);
    require(pair.stats().critical == 1 && pair.stats().errors == 3 && pair.stats().chain == 0 &&
            pair.stats().lastHitChain == 1 && pair.stats().lastHitGold, "consumed press survived into hold");
    auto again = section(3, headTick - 48, headTick);
    again.press(0, chip);
    again.release(0, chip + 20);
    again.press(0, head + 80);
    require(again.stats().critical == 4 && again.exScore() == 11 && again.holding(0), "late hold opening");

    // The sixth interior point measures coverage from point five, even across releases.
    for (double fraction : {.75, .76}) {
        auto span = section(3, headTick, headTick);
        const double a = span.timeAt(headTick + 120), b = span.timeAt(headTick + 144);
        span.press(0, head);
        span.release(0, a + (b - a) * fraction);
        span.advance(b);
        require(span.stats().critical == (fraction > .75 ? 7 : 6) &&
                span.stats().errors == (fraction > .75 ? 0 : 1), "hold coverage threshold");
    }

    // FX-L: the last scoring window closes before the physical tail.
    for (int offset : {140, 170}) {
        auto fx = section(2, 60 * 192, 60 * 192 + 144);
        const double start = fx.timeAt(60 * 192);
        fx.press(4, start);
        fx.release(4, start + 100);
        fx.press(4, start + offset);
        require(fx.stats().near == (offset == 170), "FX ownership at scoring tail");
    }

    // Miss the first slam, then turn left at 035,03,00 while detached.
    auto laser = section(1, 34 * 192, 40 * 192);
    const double turn = laser.timeAt(34 * 192 + 96);
    require(!laser.rotate(0, 4, turn - 5), "wrong turn direction");
    const auto* hit = laser.rotate(0, -4, turn);
    require(hit && hit->start.time == turn && !laser.rotate(0, -4, turn + 1), "detached or repeated slam");
    std::cout << "PASS: 666 MXM chip, hold windows, FX handoff, CHAIN snapshot and slam\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
}
