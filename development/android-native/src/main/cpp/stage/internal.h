#pragma once

#include "stage/stage.h"
#include "stage/scene.h"
#include "battle/arena/rules.h"
#include "battle/megamix/stage.h"

#include <array>
#include <cmath>
#include <deque>
#include <numbers>
#include <unordered_map>

namespace sdvx {

namespace stage_detail {

inline constexpr float judgeY = 1350, consoleY = 1082, laneWidth = 770, laneHeight = 1502;
inline constexpr float touchKeysY = judgeY + 18, touchFxY = touchKeysY + 264;
inline constexpr std::array<Rect, 6> touchKeys{{
    {12, touchKeysY, 264, 264}, {276, touchKeysY, 264, 264},
    {540, touchKeysY, 264, 264}, {804, touchKeysY, 264, 264},
    {12, touchFxY, 528, 184}, {540, touchFxY, 528, 184}
}};
inline constexpr auto touchNoteFace = "stage/touch/note.png";
inline constexpr double megamixTurnDisplayMs = 2500;
// 180485e70 enters world step 1 only after lot_turn/out_end. 180484200
// then waits on its own clock and the audio channel.
inline constexpr double megamixSyncMs = 1500;
inline constexpr auto touchFxFace = "stage/touch/fx.png";
inline constexpr float laneBackDepth = .1f;
inline constexpr float playfieldMaskBackDepth = .05f;
inline constexpr float rotationY = 660;
inline constexpr float defaultPitch = .720471919f, defaultRadius = 60.12f;
inline constexpr std::array<std::string_view, 6> lights{
    "io_button1", "io_button2", "io_button3", "io_button4", "io_long1", "io_long2"
};
inline constexpr int firstFxSample = 2, lastFxSample = 14;
inline constexpr std::array<std::string_view, 5> endingAnimations{"complete", "crash", "ultimate", "perfect", "perfect_s"};
inline constexpr std::array<std::string_view, 2> laserReleaseEffects{"ef_vol_out_l", "ef_vol_out_r"};
inline constexpr std::array<std::string_view, 2> laserCriticalEffects{"ef_vol_cri_l", "ef_vol_cri_r"};
inline constexpr std::array<std::array<std::string_view, 3>, 2> laserCornerEffects{{
    {"ef_vo_corner_l_l", "ef_vo_corner_l_c", "ef_vo_corner_l_r"},
    {"ef_vo_corner_r_l", "ef_vo_corner_r_c", "ef_vo_corner_r_r"}
}};
inline constexpr std::array<std::string_view, 2> cursorTexture{"stage/vol_cursor_left.png", "stage/vol_cursor_right.png"};
inline constexpr std::array<std::string_view, 2> notices{"vol_left_notice", "vol_right_notice"};

struct LaserArt {
    std::array<std::string, 3> ribbon;
    std::string head;
    std::string_view holdEffect;
    std::array<std::string_view, 3> slamEffects;
};
struct LaserFx {
    double heldAt = -1, turnedAt = -1;
    const StageLaser* turn = nullptr;
};

struct Curve {
    double start = 0, end = 0;
    float from = 0, to = 0;
    void apply(const StageCue& cue, const std::array<float,3>* realize = nullptr) {
        const float previous = at(cue.time);
        start = cue.time;
        end = cue.end;
        const auto parameter = [&](size_t i) {
            const auto& value = cue.parameters.at(i);
            if (value.front() == 'd') return std::stof(value.substr(1)) * std::numbers::pi_v<float> / 180;
            if (value.front() == 'f') return std::stof(value.substr(1));
            const float v = std::stof(value);
            if (realize && (cue.mode & 15) >= 1 && (cue.mode & 15) <= 3)
                return (*realize)[0]*v*v + (*realize)[1]*v + (*realize)[2];
            return v;
        };
        // CameraUpdater/GeometryUpdater: mode 2 provides an explicit start;
        // the other mode continues from the value at the event time.
        from = cue.mode == 2 ? parameter(0) : previous;
        to = parameter(1);
    }
    float at(double time) const {
        if (time >= end) return to;
        if (time <= start) return from;
        return std::lerp(from, to, static_cast<float>((time - start) / (end - start)));
    }
};

struct StagePostEffects {
    Curve chromatic, radialBlur, crtDistortion, crtActive;
    Curve radialX{0, 0, .5f, .5f}, radialY{0, 0, .5f, .5f};
    Curve crtSpeed{0, 0, 1, 1}, crtScanline{0, 0, .2f, .2f}, crtDarkEdge{0, 0, 1, 1};
    Curve noiseStrength, noiseShift, noiseRandom, noiseStart, noiseEnd;
    Curve luminousStrength, luminousMax, luminousAdd;
    Curve shake;
    struct Conversion { Curve mode, strength; };
    std::array<Conversion, 2> conversion;

    bool apply(const StageCue& cue, size_t index);
    void drawChromatic(Render& render, double time, bool includeRadial = true) const;
    void drawNoise(Render& render, double time) const;
    void drawCrt(Render& render, double time) const;
    bool active(int effect, size_t index, double time) const;
    void draw(Render& render, int effect, size_t index, double time) const;
};

struct Projection {
    float pitch, radius, shift, cosine, sine;
    float pitchCosine = std::cos(pitch), pitchSine = std::sin(pitch);
    static constexpr float focal = 1707.207184f;
    static constexpr float depthScale = 2.000400066f;

    Render::Projected project(float x, float y, int half, float height = 0) const {
        // 1804dcef0 note-space scale (61,250,755); 1804d5550 supplies
        // the transposed view/projection. The original vertex shader uses
        // its first THREE rows (v0.xyz), so w = 2.000400066 * world.z.
        // 180480029 adds (0,390); 180480097 sets the rotation pivot to 660.
        const float z = (1-y/laneHeight)*755;
        const float worldY = height*250*pitchCosine+z*pitchSine;
        const float worldZ = radius-height*250*pitchSine+z*pitchCosine;
        const float w = depthScale*worldZ;
        const float dx = focal*((x/laneWidth-.5f)*61+half*shift);
        const float dy = (judgeY-rotationY)*w-focal*worldY;
        return {Width*.5f*w+dx*cosine-dy*sine, rotationY*w+dx*sine+dy*cosine, w};
    }
    Vec2 point(float x, float y, int half, float height = 0) const {
        const auto p = project(x, y, half, height);
        return {p.x / p.w, p.y / p.w};
    }
    std::optional<Vec2> tunnelCenter() const {
        // 1804bd989 projects the anchor (0, .15, 1) through the note space.
        // 1804d5710 divides by the full projection's w, including the camera offset.
        const float y = 37.5f * pitchCosine + 755 * pitchSine;
        const float z = radius - 37.5f * pitchSine + 755 * pitchCosine;
        const float w = depthScale * z + 3;
        if (w <= 0) return std::nullopt;
        const float dy = judgeY - rotationY - focal * y / w;
        return Vec2{Width * .5f - dy * sine, rotationY + dy * cosine};
    }
    std::array<Render::Projected, 4> quad(float x1, float x2, float y1, float y2, int half, float height = 0) const {
        return {project(x1, y1, half,height), project(x2, y1, half,height), project(x2, y2, half,height), project(x1, y2, half,height)};
    }
};

} // namespace stage_detail

struct Stage::Impl {
    enum class Phase { Ready, Playing, Ending, Complete };
    Render& render;
    Audio& audio;
    Selection selection;
    PlayOptions options;
    std::unique_ptr<StageChart> playChart;
    std::shared_ptr<const SongData> song;
    std::unique_ptr<MegamixStage> megamix;
    std::string jacket, title;
    PlayerCard player;
    int previousBest = 0;
    bool deferTextures;
    bool musicPrepared = false;
    StageScene scene;
    Color laneColor = White, laneClearColor = Transparent;
    struct NemsysView {
        Bindings art;
        std::array<std::string, 6> buttons;
        std::array<std::string, 2> knobs;
    };
    std::unordered_map<int, NemsysView> nemsysViews;
    const NemsysView* console = nullptr;
    stage_detail::Curve morph, pitch{0,0,stage_detail::defaultPitch,stage_detail::defaultPitch}, radius{0,0,stage_detail::defaultRadius,stage_detail::defaultRadius}, billboardRotation, laneY;
    std::array<stage_detail::StagePostEffects, 2> postEffects;
    std::array<std::optional<stage_detail::Curve>, 2> laserPitch;
    std::array<float,3> radiusRealize{46.5f,3.50000286f,60.12f},
        pitchRealize{.641408503f,.205076218f,.720471919f}, laserPitchRealize = pitchRealize;
    size_t nextCue = 0;
    std::array<bool, 6> buttons{};
    std::array<bool, 6> physicalButtons{};
    std::array<std::optional<int64_t>, 6> touchButtons{};
    struct TouchDial { int64_t finger; float x; };
    std::array<std::optional<TouchDial>, 2> touchDials{};
    bool touchControls = false;
    std::array<float, 2> speedRemainder{};
    bool startHeld = false;
    double shortcutAt = -1;
    std::array<double, 6> hitAt{}, feedbackAt{};
    struct TimingCue { double at = -1, offsetMs = 0; int result = 0; };
    std::array<TimingCue, 2> timingCues;
    struct HoldEffect { double started = -1, released = -1; };
    std::array<HoldEffect, 6> holdEffects;
    std::array<unsigned, 6> feedbackSeen{};
    std::array<float, 100> gaugeHistory{};
    size_t nextGauge = 0;
    Bindings hudBindings, gaugeBindings, chainBindings, milestoneBindings;
    int displayedScore = -1, chainHitsSeen = 0, chainMilestone = 0, chainTurn = 0;
    double chainVisibleUntil = 0;
    double chainMilestoneAt = -1;
    Phase phase = Phase::Ready;
    double clock = 0, phaseAt = -1, startedAt = 0, lastFrame = -1, postRollAt = -1;
    double readyDuration = 0, turnAt = 0, endDuration = 0, frozen = 0;
    float roll = 0;
    ClearType outcome = ClearType::Crash;
    bool forcedCrash = false;
    bool readySound = false;
    std::optional<Result> result;
    std::array<stage_detail::LaserArt, 2> laserArt;
    std::array<stage_detail::LaserFx, 2> laserFx;
    std::array<float, stage_detail::lastFxSample - stage_detail::firstFxSample + 1> fxSampleGains;
    struct ButtonSound { double due; int sample; };
    std::deque<ButtonSound> buttonSounds;
    struct SceneSound { double due; std::string path; float gain; };
    std::vector<SceneSound> sceneSounds;
    size_t nextSceneSound = 0;
    std::deque<double> slamSoundDue;
    // Long notes can overlap later short notes. Prefix maxima keep the
    // search ordered while retaining any hold whose tail is still visible.
    std::vector<double> noteTailMax;
    struct LaserGeometry {
        double trimStart, slamEnd, tailEnd, furthestTail;
        float afterSlam;
    };
    std::vector<LaserGeometry> laserGeometry;
    std::vector<double> laserSuffixStart;
    struct LaserStrip {
        std::array<Render::Projected, 4> points;
        std::string_view path;
        Rect uv;
        bool glow;
    };
    std::vector<LaserStrip> laserStrips;

    enum class ConsoleLayer { JudgeLine, ButtonsAndKnobs, ButtonHits, LaserHits, LaserCursor, Body };
    enum class PlayfieldLayer { LaserUnderlay, LaneEffects, FxHolds, FxHoldEffects, BtHoldEffects, Notes, Lasers };

    Impl(Render& graphics, Audio& sound, Selection track, PlayOptions settings, PlayerCard profileCard,
         int best, std::shared_ptr<const SongData> data, bool defer, std::unique_ptr<StageChart> prepared);
    void configureArt();
    void prepareChartGraphics();
    const NemsysView& prepareNemsys(int id);
    double chartTime(double now) const;
    void queueButtonSound(int number, double due);
    void hitSlam(const StageLaser& laser, double musicTime, double now);
    void stopInputs(double time);
    void setButton(int button, bool down, double time, double inputAt, double now);
    void syncJudgmentFeedback(double now);
    void finish(double now, bool challengeFailed = false);
    arena::Live standings(double clock) const;
    void makeResult(double now);
    void quickRetry();
    void applyCue(const StageCue& cue);
    void drawOriginalStage(double now, double time, const stage_detail::Projection& projection, float autoTilt, float angle);
    void queueSceneGraphics();
    void drawPlayfield(double now, double time, const stage_detail::Projection& projection);
    void drawLane(const stage_detail::Projection& projection, double drawTime, double now, PlayfieldLayer layer);
    Color color(int side) const;
    void drawConsole(double now, const stage_detail::Projection& projection, double drawTime, ConsoleLayer layer);
    void drawTouchButtons();
    void drawHud(double now);
    void drawHudTrack();
    void drawCombo(double now, bool milestone);
    void drawJudgments(double now);
};

} // namespace sdvx
