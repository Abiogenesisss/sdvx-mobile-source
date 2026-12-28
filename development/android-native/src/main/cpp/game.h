#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace sdvx {

enum Button { BTA, BTB, BTC, BTD, FXL, FXR, Start, Back, Subscreen, ButtonCount };
enum class ControllerMode { None, KeyboardMouse, Joystick };
struct GameInput {
    enum class Type { KeyDown, KeyUp, Rotary, TouchDown, TouchMove, TouchUp, TouchCancel, Scroll, Back, FocusLost, Text, Composition };
    Type type;
    double time = 0;
    int key = 0;
    int button = -1;
    float x = 0, y = 0;
    float left = 0, right = 0;
    bool repeat = false;
    int64_t finger = 0;
    std::string text{};
    int controllerKey = 0;
};

inline constexpr double PremiumRetryHoldMs = 1000;

inline std::string lower(std::string_view value) {
    std::string result(value);
    for (char& c : result) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return result;
}

struct MegamixSet;
struct MegamixResult;
struct ArenaTrack;
struct Selection {
    std::string folder, chart, jacket, title, artist, difficulty, label, charter, illustrator;
    int id = 0, level = 0, bpmMin = 0, bpmMax = 0, background = 0;
    std::string music = "music.wav";
    bool externalChart = false, externalMusic = false, externalPreview = false;
    std::string preview = "preview.wav";
    int maxExscore = 0;
    std::string chartKey{}; // Stable difficulty key for scores and authored stage routes.
    std::shared_ptr<const MegamixSet> megamix{};
    std::shared_ptr<const ArenaTrack> arena{};
    std::string asset(std::string_view file) const { return "music/" + folder + "/" + std::string(file); }
    std::string presentation(std::string_view file) const {
        return "songs/" + std::to_string(id == 1580 ? 666 : id) + "/" + std::string(file);
    }
};

// Changing difficulty in a free match leaves the AI on the submitted chart.
struct ArenaTrack {
    Selection opponents;
    uint32_t seed;
    bool ultimate;
};

struct PlayerCard {
    std::string name = "LOCAL PLAYER", appealImage;
    int crew = 0, style = 0, force = 0;
    int skillLevel = 0;
    int skillTitle = 0;
    int skillFrame = 0;
};

inline constexpr int DefaultNemsysSkin = 47, NemsysSkinCount = 60;
struct NemsysSkin { std::string image, io; };
const NemsysSkin& nemsysSkin(int id);

struct PlayOptions {
    int trackNumber = 1;
    int courseTracks = 0;
    double permissiveRate = -1;
    double speed = 7.0;
    double displayOffset = 0;
    double judgmentOffset = 0;
    std::array<bool, 2> fineTiming{};
    double practiceUntil = 0;
    bool mirror = false, excessive = false, ultra = false, ars = false, exScore = false;
    bool autoRetry = false, sCritical = false, constantSpeed = false, autoPlay = false;
    bool megamixButtons = true;
    int crew = 0;
    int cueStyle = 1;
    int brightness = 100, timingPosition = 0, leftColor = 0, rightColor = 1;
    bool timingColor = true;
    int timingMsStyle = 1, randomMode = 0, challenge = 0, target = 0, bestScore = 1;
    uint32_t randomSeed = 1;
    bool systemVoice = true, valkyrieEffect = true, showRank = true, average = false;
    int nemsys = DefaultNemsysSkin;

    double timingStep(int index) const { return fineTiming[index] ? 1. : 4.; }
    int timingLimit(int index) const { return fineTiming[index] ? 64 : 16; }
    int timingValue(int index) const {
        return static_cast<int>(std::lround((index == 0 ? judgmentOffset : displayOffset) / timingStep(index)));
    }
    void setTimingValue(int index, int value) {
        (index == 0 ? judgmentOffset : displayOffset) = std::clamp(value, -timingLimit(index), timingLimit(index)) * timingStep(index);
    }
    void toggleTimingPrecision(int index) {
        const double offset = index == 0 ? judgmentOffset : displayOffset;
        fineTiming[index] = !fineTiming[index];
        setTimingValue(index, fineTiming[index] ? static_cast<int>(std::lround(offset))
                                             : static_cast<int>(offset / timingStep(index)));
    }
};

inline int scoreGrade(int score) {
    constexpr std::array thresholds{6500000, 7500000, 8700000, 9000000, 9300000, 9500000, 9700000, 9800000, 9900000};
    return 1 + int(std::upper_bound(thresholds.begin(), thresholds.end(), score) - thresholds.begin());
}

struct Result {
    bool excessive = false, ultra = false;
    std::string outcome, grade;
    int score = 0, exScore = 0, maxExScore = 0;
    int critical = 0, sCritical = 0, near = 0, error = 0, maxChain = 0, judgments = 0;
    float gauge = 0;
    double progress = 0;
    std::array<float, 100> gaugeHistory{};
    std::array<std::array<int, 3>, 3> objectCounts{};
    std::array<int, 5> timingCounts{};
    bool retry = false, cancelled = false, autoPlay = false;
    std::shared_ptr<const MegamixResult> megamix{};
    std::array<int, 4> arenaScores{}, arenaExScores{};
};

} // namespace sdvx
