#pragma once

#include "game.h"

#include <vector>

namespace sdvx {

enum class MegamixPhrase { Intro, Main, Sub, Ending };
inline constexpr int MegamixLoopCount = 22;

struct MegamixPick {
    Selection selection;
    int slot = 1; // Original VOX slot, 1..6.
    MegamixPhrase phrase = MegamixPhrase::Main;
    int loop = 0;  // Outgoing pair, 0..21. Unused on the last turn.
    int owner = 0; // 0 player, 1 CPU
};

struct MegamixSet {
    std::array<MegamixPick, 12> picks;
    bool playerFirst = true;
    uint32_t seed = 1;
};

struct MegamixSegment {
    double startBar = 0, endBar = 0; // One-based, end exclusive.
    double sourceStartMs = 0, sourceEndMs = 0;
    double startMs = 0, endMs = 0; // Absolute mix clock.
    double noteEndMs = 0;          // A negative postMargin can stop notes before endMs.
    double beats = 0, pre = 0, post = 0;
    double preMs = 0, postMs = 0; // Signed offsets on the source tempo map.
    double firstBpm = 0, lastBpm = 0;
    double firstBeatMs = 0, lastBeatMs = 0;
    int flags = 0;
};

struct MegamixRound {
    std::vector<MegamixSegment> segments;
    double startMs = 0, endMs = 0;
};

struct MegamixBridge {
    // Absolute boundaries at 0, 0.25, ..., 32 beats and the BPM of each interval.
    std::array<double, 129> timesMs{};
    std::array<double, 128> bpms{};
};

struct MegamixTimeline {
    std::array<MegamixRound, 12> rounds;
    std::array<MegamixBridge, 11> bridges;
    double durationMs = 0;
};

bool hasMegamixPhrase(int songId, int slot, MegamixPhrase);
MegamixTimeline planMegamix(const MegamixSet&);

struct MegamixBlock {
    int64_t firstFrame = 0;
    std::vector<float> pcm; // Interleaved stereo at SampleRate, before the continuous bus.
    bool final = false;
    int64_t endFrame() const { return firstFrame + int64_t(pcm.size() / 2); }
};

class MegamixAudio {
public:
    MegamixAudio(const MegamixSet&, const MegamixTimeline&);
    // A turn starts with the outgoing tail and both cue halves of its incoming bridge.
    std::shared_ptr<const MegamixBlock> render(const MegamixSet&, const MegamixTimeline&, int turn) const;

private:
    struct Clip {
        int first, end;
        std::vector<int16_t> pcm;
    };
    struct Source {
        std::string path;
        bool external;
        std::vector<Clip> clips;
    };
    std::vector<Source> sources_;
    std::array<std::vector<int16_t>, MegamixLoopCount> loops_;
};

} // namespace sdvx
