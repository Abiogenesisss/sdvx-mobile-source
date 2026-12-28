#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace sdvx {
struct ScoreTimeline;

namespace arena {

struct Pick {
    int song, chart; // Local catalog indices
    int slot, level; // Zero-based music type, difficulty in tenths
};

struct Song {
    int id;
    std::vector<Pick> charts;
};

struct Round {
    Pick pick{};
    int owner = 0;
    uint32_t seed = 0;
};

using Scores = std::array<int, 4>;
struct Board {
    Scores scores{}, exScores{}, gained{}, totals{}, ranks{}, previous{};
    std::array<int, 4> order{0,1,2,3};
};

struct Series {
    bool ultimate, points;
    std::array<Round, 4> rounds{};
    Board board{};
    bool chooseLevel(int track) const { return !ultimate && rounds[track - 1].owner != 0; }
    void finish(const Scores& scores, const Scores& exScores);
};

std::optional<Series> deal(std::span<Song> songs, Pick own, uint32_t seed, bool ultimate, bool points);

struct Pulse {
    double time;
    std::array<int, 3> scores{}, exScores{};
    std::array<float, 3> gauges{};
};

struct Live {
    Scores scores{}, exScores{}, ranks{};
    std::array<float, 3> gauges{};
};

std::vector<Pulse> simulate(const ScoreTimeline&, int level, uint32_t seed);
Live live(std::span<const Pulse>, double clock, int score, int ex, bool ultimate);

} // namespace arena
} // namespace sdvx
