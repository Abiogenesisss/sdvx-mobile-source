#pragma once

#include "audio/audio.h"
#include "game.h"
#include "graphics/render.h"
#include "battle/megamix/rules.h"

#include <future>

namespace sdvx {

// These sources are prepared once by the existing MATCHING worker. All branch
// preparation during play reads only the cropped song audio and the parsed VOX.
struct MegamixSource {
    explicit MegamixSource(const MegamixSet& set)
        : timeline(planMegamix(set)), charts(set), audio(set, timeline), intro(audio.render(set, timeline, 0)) {}
    MegamixTimeline timeline;
    MegamixCharts charts;
    MegamixAudio audio;
    std::shared_ptr<const MegamixBlock> intro;
    std::array<std::shared_ptr<const Audio::Voice>, 4> gearVoices;
    void prepareVoices(int crew);
};

class MegamixStage {
public:
    MegamixStage(const MegamixSet&, const MegamixSource&, const StageChart&);
    void prepare(Render&, Audio&, const PlayerCard&, bool defer);
    bool update(StageChart&, double clock, Audio&, const PlayOptions&);
    bool input(const GameInput&, double clock, Audio&, PlayOptions&);
    void processAudio(StageChart&, float* samples, int frames, int64_t firstFrame);
    bool landscape() const { return padOpen_; }
    int turn() const { return battle_.turn(); }
    bool exceed() const { return battle_.current().gear || battle_.current().cpuGear; }
    bool gearActive() const { return exceed() && !battle_.current().done; }
    const MegamixResult& result() const { return battle_.result(); }
    double finishAt() const {
        // 18040a082 and 180484778 wait until the fifth whole second.
        return (std::floor(timeline_.rounds.back().endMs / 1000) + 5) * 1000;
    }
    bool readyToFinish(double clock) const { return battle_.complete() && clock >= finishAt(); }
    void drawBack(Render&, double clock, int priority, const PlayerCard&);
    void drawHud(Render&, double clock, double age, double bpm, const PlayOptions&, const PlayerCard&);
    void drawPad(Render&, double clock, const PlayOptions&);

private:
    const MegamixSource& source_;
    MegamixSet set_;
    MegamixTimeline timeline_;
    MegamixBattle battle_;
    struct Choice {
        MegamixSet set;
        MegamixTimeline timeline;
        std::shared_ptr<const MegamixBlock> block;
    };
    std::vector<Choice> choices_;
    std::future<std::vector<Choice>> preparing_;
    std::future<std::unique_ptr<StageChart>> nextChart_;
    int queued_ = -1, choice_ = 0;
    uint16_t mirrorMask_ = 0;
    bool locked_ = false;
    int64_t dryFirstFrame_ = 0;
    std::vector<int16_t> dryPcm_;
    int announcedTurn_ = -1;
    double previousClock_ = 0;
    std::array<float, 2> displayedScores_{};
    Bindings hudBindings_, starBindings_;
    std::array<std::string, 10> scoreDigits_, pointDigits_;
    std::array<int, 2> boundScores_{-1, -1}, boundStars_{-1, -1};
    struct Pace {
        int current = 0, previous = 0;
        double changed = 0;
    };
    std::array<Pace, 2> pace_{};
    bool atlasReady_ = false;
    bool padOpen_ = false;
    double padAt_ = 0, gearAt_ = -1, choiceAt_ = -1;
    struct Touch {
        int64_t finger;
        int action;
    };
    std::optional<Touch> touch_;
    int cardCount() const;
    double lockTime() const;
    bool acceptsGear(double clock) const;
    void prepareNext();
    void publishChoice(Audio&);
    bool commitNext(StageChart&, double clock, Audio&, const PlayOptions&);
    void prepareLabels(Render&, const PlayerCard&);
};
} // namespace sdvx
