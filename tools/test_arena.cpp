// Host-only checks for the four-seat battle. No game assets or Android SDK required.
#include "battle/arena/rules.h"
#include "chart/stage_chart.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace sdvx;

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void selection(bool ultimate) {
    const arena::Pick own{0, 2, 2, 184};
    std::array songs{
        arena::Song{10, {own, {0,3,3,185}}},
        arena::Song{1438, {{1,2,2,180}}},
        arena::Song{12, {{2,0,0,159}, {2,1,1,160}, {2,3,3,190}}},
        arena::Song{13, {{3,2,2,174}}}
    };
    check(!arena::deal(std::span(songs).first(3), own, 237, ultimate, true), "short catalog");
    auto game = arena::deal(songs, own, 237, ultimate, true);
    check(game.has_value(), "eligible catalog");
    std::array<int, 4> owners{}, pairs{};
    for (int i = 0; i < 4; ++i) {
        const auto& round = game->rounds[i];
        owners[i] = round.owner;
        pairs[i] = round.pick.song * 10 + round.pick.slot;
        check(game->chooseLevel(i + 1) == (!ultimate && round.owner != 0), "difficulty choice");
    }
    std::ranges::sort(owners);
    std::ranges::sort(pairs);
    check(owners == std::array{0,1,2,3}, "one pick per seat");
    check(pairs == std::array{2,3,21,32}, "slot exclusion and integer level bounds");
}

void standings() {
    arena::Series game{false, true};
    game.finish({100,100,80,70}, {4,2,6,4});
    check(game.board.gained == arena::Scores{2,2,0,0}, "two winners consume two places");
    game.finish({20,15,20,30}, {6,7,8,9});
    check(game.board.previous == arena::Scores{1,1,3,3}, "previous ranks");
    check(game.board.totals == arena::Scores{3,2,1,2}, "second place tie");
    check(game.board.order == std::array{0,1,3,2}, "stable display order");
    check(game.board.scores == arena::Scores{120,115,100,100}, "point mode still tracks score");
    for (bool ultimate : {false, true}) {
        arena::Series score{ultimate, false};
        score.finish({40,80,60,70}, {5,4,3,2});
        score.finish({30,60,70,50}, {6,6,6,6});
        check(score.board.totals == (ultimate ? arena::Scores{11,10,9,8} : arena::Scores{70,140,130,120}),
              "cumulative score rule");
    }
    arena::Series ex{true, true};
    ex.finish({40,80,60,70}, {5,4,3,2});
    ex.finish({30,60,70,50}, {6,6,6,6});
    check(ex.board.totals == arena::Scores{4,3,2,2}, "EX points and four-way tie");
}

void timeline() {
    ScoreTimeline source{{}, 2.1 / 2500};
    for (int i = 0; i < 1000; ++i) source.points.push_back({double(i / 2), i % 2 == 0});
    const auto pulses = arena::simulate(source, 185, 1129);
    const auto before = arena::live(pulses, 20., 5, 4, false);
    const auto after = arena::live(pulses, 20.1, 5, 4, true);
    for (int i = 0; i < 3; ++i) {
        check(before.scores[i+1] == pulses[39].scores[i], "before chord");
        check(after.exScores[i+1] == pulses[41].exScores[i], "after chord");
        check(pulses.back().scores[i] >= 9'345'000 && pulses.back().scores[i] <= 9'600'000, "CPU range");
        for (size_t j = 1; j < pulses.size(); ++j) {
            check(pulses[j].scores[i] >= pulses[j-1].scores[i] &&
                  pulses[j].exScores[i] >= pulses[j-1].exScores[i], "monotonic scores");
            check(pulses[j].gauges[i] >= 0 && pulses[j].gauges[i] <= 1, "gauge range");
        }
    }
    check(arena::live(pulses, 500., 10'000'000, 1, false).ranks[0] == 1, "regular rank");
    check(arena::live(pulses, 500., 10'000'000, 1, true).ranks[0] == 4, "ultimate rank");
}
} // namespace

int main() try {
    selection(false);
    selection(true);
    standings();
    timeline();
    std::cout << "ARENA selection, standings and CPU timeline passed\n";
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
