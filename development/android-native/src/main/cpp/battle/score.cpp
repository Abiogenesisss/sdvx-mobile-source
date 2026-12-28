#include "battle/score.h"
#include "chart/stage_chart.h"

#include <algorithm>

namespace sdvx::battle {

// 18012e420 and 180306a50 draw a 32-bit MT value, reject the incomplete
// final group, then take the remainder. A singleton consumes no random bits.
unsigned draw(std::mt19937& generator, unsigned count) {
    if (count == 1) return 0;
    constexpr uint64_t span = 1ULL << 32;
    const uint64_t limit = span - span % count;
    unsigned n;
    do n = generator();
    while (n >= limit);
    return n % count;
}

void Points::add(bool chip, int judgment) {
    if (judgment < 2 || judgment > 8) {
        pace = 0;
        return;
    }
    const bool near = judgment == 2 || judgment == 8;
    if (near)
        pace = std::min(pace, 1);
    else if (chip && judgment != 4 && judgment != 6)
        pace = std::min(pace, 2);
    halfHits += near ? 1 : 2;
    if (!chip || near)
        ex += 2;
    else
        ex += judgment == 4 || judgment == 6 ? 5 : 4;
}

void JudgmentPool::reset(std::mt19937& generator, int chips, int sustained, int target, float percent) {
    chipsLeft_ = chips;
    sustainedLeft_ = sustained;
    const int total = chips + sustained;

    // 180359422. Only a chip can carry an odd half-hit (NEAR).
    const int halves = int((target + 1LL) * 2 * total / fullScore);
    int chipHalves = int(1LL * halves * chips / total);
    if (chips && ((chipHalves ^ halves) & 1)) ++chipHalves;
    longHits_ = (halves - chipHalves) / 2;
    const int hits = chipHalves / 2, odd = chipHalves % 2;
    const int pairs = std::min(hits, chips - odd - hits);

    // 180358f94 copies the assignment stream before the per-round split.
    assignments_ = generator;
    const int split = pairs / 2 + int(draw(generator, unsigned(pairs - pairs / 2 + 1)));
    const int critical = hits - split;
    const int sCritical = int(float(critical) * percent * .01f);
    chipPool_ = {sCritical, critical - sCritical, odd + 2 * split, chips - odd - hits - split};
}

int JudgmentPool::take(bool chip) {
    if (chip) {
        int n = int(draw(assignments_, unsigned(chipsLeft_--)));
        size_t group = 0;
        while (n >= chipPool_[group]) n -= chipPool_[group++];
        --chipPool_[group];
        constexpr int ids[] = {6, 7, 8, 10};
        return ids[group];
    } else {
        const bool hit = int(draw(assignments_, unsigned(sustainedLeft_--))) < longHits_;
        if (hit) --longHits_;
        return hit ? judgmentCritical : judgmentMiss;
    }
}

} // namespace sdvx::battle
