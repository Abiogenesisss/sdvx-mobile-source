#pragma once

#include "megamix_audio.h"

#include <nlohmann/json_fwd.hpp>
#include <random>

namespace sdvx {

class StageChart;

struct MegamixCandidate {
    int song, chart; // Indices in the installed catalog.
    int slot, level; // VOX slot 1..6, difficulty in tenths.
};

std::vector<MegamixCandidate> megamixCpuDeck(std::span<const MegamixCandidate> candidates, int maxPlayerLevel,
                                             uint32_t seed);
bool megamixPlayerFirst(uint32_t seed);

class MegamixCharts {
public:
    explicit MegamixCharts(const MegamixSet&);
    // Each set bit inverts the global mirror option for that zero-based turn.
    nlohmann::json prepare(const MegamixSet&, const MegamixTimeline&, uint16_t mirrorMask = 0) const;

private:
    struct Data;
    std::shared_ptr<const Data> data_;
};

struct MegamixRoundScore {
    int you = 0, cpu = 0; // Active comparison scores on the 10,000,000 scale.
    int gear = 0, cpuGear = 0;
    int yours = 0, theirs = 0; // Stars awarded for this round.
    bool done = false;
};

struct MegamixResult {
    std::array<MegamixRoundScore, 12> rounds{};
    std::array<int, 2> stars{};                                      // Player, CPU.
    std::array<int, 12> order{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}; // Indices in the opening set.
};

class MegamixBattle {
public:
    MegamixBattle(const MegamixSet&, const MegamixTimeline&, const StageChart&);
    void replaceFuture(const MegamixTimeline&, const StageChart&, int choice);
    void update(const StageChart&, double clockMs);
    int turn() const { return turn_; } // Zero-based, including INTRO and OUTRO.
    int gauge() const { return static_cast<int>(gauge_); }
    int level() const;
    bool waiting() const { return current().done && !complete(); }
    bool complete() const { return result_.rounds.back().done; }
    bool canRequest() const { return waiting() && turn_ < 10 && level() > 0; }
    bool requested() const { return requested_; }
    int pace(int side) const {
        if (!current().done) return 0; // Posted with the turn result, 18040478d.
        return side ? cpu_.pace : player_.pace;
    }
    void toggleGear() {
        if (canRequest()) requested_ = !requested_;
    }
    const MegamixRoundScore& current() const { return result_.rounds[turn_]; }
    const MegamixResult& result() const { return result_; }

private:
    struct Points {
        int halfHits = 0, ex = 0, pace = 2;
        void add(bool chip, int judgment);
    };
    struct Round {
        double startMs, endMs;
        int chips, sustained;
    };
    void loadRounds(const MegamixTimeline&, const StageChart&, size_t from);
    void begin();
    void finish(int normal);
    void charge(int amount);

    std::array<Round, 12> rounds_{};
    MegamixResult result_;
    bool playerFirst_, requested_ = false;
    int turn_ = 0;
    float gauge_ = 0, multiplier_ = 1;
    std::array<int, 4> history_{9'500'000};
    int historySize_ = 1;
    std::mt19937 random_, assignments_;
    std::array<int, 4> chipPool_{}; // S-CRITICAL, CRITICAL, NEAR, ERROR.
    int longHits_ = 0, chipsLeft_ = 0, sustainedLeft_ = 0;
    size_t playerIndex_ = 0, cpuIndex_ = 0;
    Points player_, cpu_;
};

} // namespace sdvx
