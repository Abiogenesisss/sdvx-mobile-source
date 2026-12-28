#pragma once

#include <array>
#include <cstdint>
#include <random>
#include <utility>

namespace sdvx::battle {

inline constexpr int fullScore = 10'000'000;

unsigned draw(std::mt19937& generator, unsigned count);

template <typename Range> void shuffle(Range& values, std::mt19937& generator) {
    for (size_t i = 1; i < values.size(); ++i)
        std::swap(values[i], values[draw(generator, unsigned(i + 1))]);
}

struct Points {
    int halfHits = 0, ex = 0, pace = 2;
    void add(bool chip, int judgment);
    int score(int total) const { return int(5'000'000LL * halfHits / total); }
};

// The chart supplies the event times. Stock judgments are drawn without replacement.
class JudgmentPool {
public:
    void reset(std::mt19937& generator, int chips, int sustained, int target, float percent);
    int take(bool chip);
private:
    std::mt19937 assignments_;
    std::array<int, 4> chipPool_{}; // S-CRITICAL, CRITICAL, NEAR, ERROR
    int longHits_ = 0, chipsLeft_ = 0, sustainedLeft_ = 0;
};

} // namespace sdvx::battle
