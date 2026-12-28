#include "battle/arena/rules.h"
#include "battle/score.h"
#include "chart/stage_chart.h"

#include <algorithm>
#include <stdexcept>

namespace sdvx::arena {
namespace {
Scores ranks(const Scores& values) {
    Scores places{};
    for (size_t i = 0; i < values.size(); ++i)
        places[i] = 1 + int(std::ranges::count_if(values, [&](int value) { return value > values[i]; }));
    return places;
}

// 18035e57e..35e841. Unranked CPU seats have rank ID 0. Keep single
// precision and truncate the original inclusive bounds before the draw.
struct Parameters { int low, high; float precision; };
Parameters cpuParameters(int tenths) {
    const float level = float(tenths / 10);
    const float ability = std::max(level - 1.f, 1.f);
    const float gap = level - (ability - 1.5f);
    const float precision = gap < 0 ? 100.f - 50.f / (1.f - 2.f * gap) : std::max(50.f - 10.f * gap, 20.f);
    const auto score = [level](float skill) {
        const float delta = skill - level;
        const float amount = delta > 0 ? delta * -100'000.f : -delta * 300'000.f;
        return std::clamp(9'500'000 - int(amount), 8'500'000, battle::fullScore);
    };
    const float center = (ability + level) * .5f;
    return {score(center), score(std::max(center, ability + 2.f)), precision};
}
} // namespace

std::optional<Series> deal(std::span<Song> songs, Pick own, uint32_t seed, bool ultimate, bool points) {
    Series game{ultimate, points};
    game.rounds.front().pick = own;
    std::mt19937 random(seed);
    // 1800facd0 / 1806659e0: take the integer level and two below it.
    // Shuffle songs and difficulty slots separately. Only the exact pair is occupied.
    const int peak = own.level / 10;
    const int minimum = std::clamp(peak - 2, 1, 20);
    for (int seat = 1; seat < 4; ++seat) {
        battle::shuffle(songs, random);
        const auto occupied = std::span(game.rounds).first(seat);
        const auto choose = [&]() -> std::optional<Pick> {
            for (const auto& song : songs) {
                std::array slots{0,1,2,4,3,5};
                battle::shuffle(slots, random);
                if (song.id == 1259 || song.id == 1438 || song.id == 840 || song.id == 1219 || song.id == 1751)
                    continue;
                for (int slot : slots) {
                    for (const auto& pick : song.charts) {
                        if (pick.slot != slot || pick.level / 10 < minimum || pick.level / 10 > peak) continue;
                        if (std::ranges::none_of(occupied, [&](const Round& round) {
                            return round.pick.song == pick.song && round.pick.slot == pick.slot;
                        })) return pick;
                    }
                }
            }
            return std::nullopt;
        };
        auto next = choose();
        if (!next) return std::nullopt;
        game.rounds[seat].pick = *next;
    }
    for (int seat = 0; seat < 4; ++seat) {
        game.rounds[seat].owner = seat;
        game.rounds[seat].seed = random();
    }
    std::mt19937 order(seed);
    battle::shuffle(game.rounds, order);
    return game;
}

std::vector<Pulse> simulate(const ScoreTimeline& timeline, int level, uint32_t seed) {
    const auto& events = timeline.points;
    if (events.empty()) throw std::runtime_error("ARENA chart has no scoring events");
    const int chips = int(std::ranges::count(events, true, &StageScoreSection::Point::chip));
    const int total = int(events.size());
    const auto [low, high, precise] = cpuParameters(level);
    std::vector<Pulse> pulses(events.size());
    std::mt19937 random(seed);
    for (int seat = 0; seat < 3; ++seat) {
        const int target = low + int(battle::draw(random, unsigned(high - low + 1)));
        battle::JudgmentPool pool;
        pool.reset(random, chips, total - chips, target, precise);
        battle::Points points;
        double gauge = 0;
        for (size_t i = 0; i < events.size(); ++i) {
            const auto [time, chip] = events[i];
            const int result = pool.take(chip);
            points.add(chip, result);
            const auto delta = effectiveGaugeChange(timeline.gaugeGain, chip, result >= 2 && result <= 8,
                                                    result == 2 || result == 8);
            gauge = std::clamp(gauge + delta, 0., 1.);
            pulses[i].time = time;
            pulses[i].scores[seat] = points.score(total);
            pulses[i].exScores[seat] = points.ex;
            pulses[i].gauges[seat] = float(gauge);
        }
    }
    return pulses;
}

Live live(std::span<const Pulse> pulses, double clock, int score, int ex, bool ultimate) {
    Live current;
    current.scores[0] = score;
    current.exScores[0] = ex;
    // 180359e33 consumes events strictly before the clock, including same-tick groups.
    const auto next = std::ranges::lower_bound(pulses, clock, {}, &Pulse::time);
    if (next != pulses.begin()) {
        const auto& last = *std::prev(next);
        std::ranges::copy(last.scores, current.scores.begin() + 1);
        std::ranges::copy(last.exScores, current.exScores.begin() + 1);
        current.gauges = last.gauges;
    }
    current.ranks = ranks(ultimate ? current.exScores : current.scores);
    return current;
}

void Series::finish(const Scores& scores, const Scores& exScores) {
    const auto& main = ultimate ? exScores : scores;
    const auto places = ranks(main);
    board.previous = board.ranks;
    for (int i = 0; i < 4; ++i) {
        // 1801284ed..128719 awards the same stars to ties, consuming all tied seats.
        board.gained[i] = points ? std::max(3 - places[i], 0) : main[i];
        board.scores[i] += scores[i];
        board.exScores[i] += exScores[i];
        board.totals[i] += board.gained[i];
    }
    board.ranks = ranks(board.totals);
    board.order = {0,1,2,3};
    std::stable_sort(board.order.begin(), board.order.end(), [&](int a, int b) {
        return board.ranks[a] < board.ranks[b];
    });
}
} // namespace sdvx::arena
