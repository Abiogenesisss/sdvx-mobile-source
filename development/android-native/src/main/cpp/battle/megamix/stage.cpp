#include "battle/megamix/stage.h"
#include "graphics/widgets.h"

#include "crew/catalog.h"
#include "chart/stage_chart.h"

#include <SDL3/SDL_stdinc.h>
#include <algorithm>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace sdvx {
namespace {
constexpr std::string_view hud = "megamix/hud";
constexpr std::string_view pad = "megamix/pad";
constexpr Rect portrait{0, 0, Width, Height};
constexpr Rect submonitor{0, 0, Height, Width};
constexpr Rect button{0, 607, 1920, 530};
constexpr auto gearSet = "megamix/sound/gear-set.wav", gearCancel = "megamix/sound/gear-cancel.wav";
constexpr auto newTurn = "megamix/sound/turn.wav", activated = "stage/sound/se_08_big008.wav";
constexpr auto atlas = "runtime/megamix-hud";
constexpr int height = 890;

ImageBinding art(float x, float y, float w, float h) {
    return {atlas, {x, height - y, w, -h}, {0, 0, w, h}};
}

void gearLayer(Render& render, std::string_view name, bool done, double age, const Bindings& bindings = {}) {
    if (done) {
        if (age < render.afpDuration(hud, name, "exg_ef_out"))
            render.afp(hud, name, "exg_ef_out", age, false, portrait, bindings);
        return;
    }
    const auto in = render.afpDuration(hud, name, "exg_ef_in");
    render.afp(hud, name, age < in ? "exg_ef_in" : "exg_ef_loop", age < in ? age : age - in, age >= in, portrait,
               bindings);
}

constexpr auto cardSound = "megamix/sound/card.wav", optionSound = "megamix/sound/option.wav";
constexpr int mirrorButton = 4, selectButton = 5, gearButton = 6, closeButton = 7;
int padAction(const GameInput& e) {
    if (e.x < 0 || e.x >= Height || e.y < 0 || e.y >= Width) return -1;
    if (e.x < 120 && e.y < 120) return closeButton;
    if (e.y >= 124 && e.y < 172) {
        if (e.x >= 788 && e.x < 1132) return mirrorButton;
        if (e.x >= 1508 && e.x < 1852) return selectButton;
    }
    if (e.y >= 120 && e.y < 650) return int(e.x / 480);
    if (e.y >= 671 && e.y < 1073) return gearButton;
    return -1;
}

// The same BASS channel owns the bus and DSP for all twelve turns. Release
// its lock before disposing of previous buffers or rebuilding render data.
struct MusicLock {
    Audio& audio;
    explicit MusicLock(Audio& music) : audio(music) { audio.lockMusic(true); }
    ~MusicLock() { audio.lockMusic(false); }
};
}

void MegamixSource::prepareVoices(int crew) {
    constexpr std::array lines{"mm01.wav", "mm02.wav", "mm03.wav", "mm04.wav"};
    for (size_t i = 0; i < lines.size(); ++i)
        if (const auto* voice = crewVoice(crew, lines[i]))
            gearVoices[i] = Audio::prepareVoice(voice->path, voice->gain);
}

MegamixStage::MegamixStage(const MegamixSet& set, const MegamixSource& source, const StageChart& chart)
    : source_(source), set_(set), timeline_(source.timeline), battle_(set, timeline_, chart),
      dryPcm_(source.intro->pcm.size()) {
    prepareNext();
}

void MegamixStage::prepare(Render& render, Audio& audio, const PlayerCard& player, bool defer) {
    atlasReady_ = false;
    for (const auto* path : {gearSet, gearCancel, newTurn, activated, cardSound, optionSound})
        audio.prepareSample(path, 1);
    const auto image = [&](std::string_view path) {
        if (defer) render.queueImage(path, true);
        else render.imageSize(path);
    };
    const auto queue = [&](std::string_view folder, std::string_view movie, std::string_view clip) {
        if (defer)
            render.queueStageAfp(folder, movie, clip);
        else
            render.prefetchAfp(folder, movie, clip, AfpTextures::Clip);
    };
    queue(pad, "page_megamix_stagemain", "in");
    queue(pad, "mm_select_all", "in");
    queue(pad, "mm_jk_select", "jk_select_in");
    queue(pad, "button", "osenai_loop");
    queue(pad, "button", "oseru_loop");
    queue(pad, "button", "oshiteru_loop");
    queue(hud, "megamix_main", "megamix_in");
    queue(hud, "lot_turn", "in");
    queue(hud, "lot_turn", "out");
    image(set_.playerFirst ? "megamix/hud/text_your_senkou.png" : "megamix/hud/text_your_koukou.png");
    queue(hud, "mm_time", "music_start");
    queue(hud, "hud_track_base", "0");
    queue(hud, "score_mine", "0");
    queue(hud, "score_rival", "0");
    queue(hud, "score_vs", "0");
    queue(hud, "finish", "in");
    queue(hud, "mm_jaket_now", "center_loop");
    queue(hud, "mm_star", "star_loop");
    queue(hud, "mm_side", "point_in");
    queue(hud, "ex_gauge", "fill");
    queue(hud, "set_exgear", "set_in");
    queue(hud, "set_exgear", "set_loop");
    for (const auto* name :
         {"ef_exg_on_sita", "ef_exg_on_sita_red", "ef_exg_on_sita_both", "ef_exg_on_ue", "ef_exg_on_main"})
        for (const auto* clip : {"exg_ef_in", "exg_ef_loop", "exg_ef_out"}) queue(hud, name, clip);
    for (const auto* name : {"eg_top_lv_left", "eg_top_lv_right", "sel_rival", "tex_select_your"})
        for (const auto* clip : {"in", "in_end", "out"}) queue(hud, name, clip);
    for (const auto* clip : {"jk_in_left", "jk_in_right", "left_loop", "right_loop", "left_to_center",
                             "right_to_center", "center_out"})
        queue(hud, "mm_jaket_now", clip);
    for (const auto* side : {"pace_left_", "pace_right_"})
        for (const auto* suffix : {"uc", "puc", "spuc"}) queue(hud, std::string(side) + suffix, "in");

    // Cache the display glyphs for BPM, lane speed and signed score difference.
    render.textWidth("0123456789.", 23, TextFont::Display);
    render.textWidth("0123456789+-", 27, TextFont::Display);
    // AFP only knows about its own textures. Keep the replacement art for
    // both seats resident across turns, including digits absent for many frames.
    for (int level = 1; level <= 3; ++level) {
        const auto key = "lv" + std::to_string(level);
        queue(hud, "gauge_eglv", key + "_loop");
        image("megamix/hud/f_" + key + ".png");
        image("megamix/hud/icon_eg_" + key + "_s.png");
        image("megamix/hud/side_eg_" + key + ".png");
        image("megamix/hud/side_eg_" + key + "_failed.png");
    }
    for (int digit = 0; digit < 10; ++digit) {
        const auto suffix = std::to_string(digit) + ".png";
        scoreDigits_[digit] = "megamix/hud/num_mmscore_" + suffix;
        pointDigits_[digit] = "megamix/hud/num_mmpoint_" + suffix;
        image(scoreDigits_[digit]);
        image(pointDigits_[digit]);
    }
    for (const auto* file : {"text_rivalsel", "text_yoursel", "frame_jaket_lrival", "frame_jaket_lyour",
                             "frame_star_red", "gauge_blue", "gauge_red", "score_rivalstar_red",
                             "score_yourstar_blue", "text_next_track_mega", "text_next_you", "text_next_rival"})
        image("megamix/hud/" + std::string(file) + ".png");
    image("megamix/psd_crew_cpu.png");
    image("subscreen/cards/ap_07_0001.png");
    if (const auto& preview = crewInfo(player.crew).preview; !preview.empty()) image(preview);
    if (!player.appealImage.empty()) image(player.appealImage);
    for (const auto& pick : set_.picks) image(pick.selection.asset(pick.selection.jacket));

    hudBindings_ = {{"left_name", art(0, 776, 246, 48)}, {"right_name", art(255, 776, 246, 48)},
                    {"left_crew", crewInfo(player.crew).preview}, {"right_crew", "megamix/psd_crew_cpu.png"},
                    {"left_apica", player.appealImage}, {"right_apica", "subscreen/cards/ap_07_0001.png"},
                    {"left_force", art(510, 773, 166, 70)}, {"right_force", ""}, {"speed", ""}, {"bpm", ""}};
    starBindings_ = {{"right_star", "megamix/hud/frame_star_red.png"}};
    boundScores_.fill(-1);
    boundStars_.fill(-1);
}

int MegamixStage::cardCount() const {
    const int next = battle_.turn() + 1;
    if (next > 10 || set_.picks[next].owner) return 0;
    // 180372b10 shows entries 0..3 of the remaining five-song deck.
    return std::min(4, 1 + (10 - next) / 2);
}

double MegamixStage::lockTime() const {
    const int turn = battle_.turn();
    // 180414ad4 / 180408a31. OUTRO is already fixed when T11 ends.
    if (turn >= 10) return timeline_.rounds[turn].endMs;
    return timeline_.bridges[turn].timesMs[64] - 1000;
}

bool MegamixStage::acceptsGear(double clock) const {
    return battle_.canRequest() && clock < timeline_.rounds[battle_.turn() + 1].startMs;
}

void MegamixStage::prepareNext() {
    locked_ = false;
    gearAt_ = -1;
    queued_ = -1;
    choice_ = 0;
    choiceAt_ = -1;
    const int next = battle_.turn() + 1;
    if (next >= 12) return;
    // While the current chart plays, prepare only the legal incoming bridges.
    // Move the chosen card to the front without moving any transition cues.
    preparing_ =
        std::async(std::launch::async, [set = set_, next, count = std::max(1, cardCount()), &source = source_] {
            std::vector<Choice> choices(count);
            for (int i = 0; i < count; ++i) {
                auto& c = choices[i];
                c.set = set;
                for (int pos = next + 2 * i; pos > next; pos -= 2) {
                    auto& a = c.set.picks[pos];
                    auto& b = c.set.picks[pos - 2];
                    std::swap(a.selection, b.selection);
                    std::swap(a.slot, b.slot);
                }
                c.timeline = planMegamix(c.set);
                c.block = source.audio.render(c.set, c.timeline, next);
            }
            return choices;
        });
}

void MegamixStage::publishChoice(Audio& audio) {
    if (queued_ == choice_ || choices_.empty()) return;
    auto& candidate = choices_[choice_];
    if (!audio.queueMegamix(candidate.block, candidate.timeline.durationMs))
        throw std::runtime_error("Failed to queue the next MEGAMIX phrase");
    queued_ = choice_;
}

bool MegamixStage::commitNext(StageChart& chart, double clock, Audio& audio, const PlayOptions& options) {
    using namespace std::chrono_literals;
    if (preparing_.valid() && (preparing_.wait_for(0s) == std::future_status::ready || battle_.waiting())) {
        choices_ = preparing_.get();
        publishChoice(audio);
    }
    if (!battle_.waiting()) return false;
    const int next = battle_.turn() + 1;
    if (!locked_ && clock >= lockTime()) {
        locked_ = true;
        auto& selected = choices_[choice_];
        // No holds cross a bridge. The upcoming DSP can use a fresh dry
        // history for this block instead of keeping eight minutes of PCM.
        std::vector<int16_t> history(selected.block->pcm.size());
        {
            MusicLock lock(audio);
            dryFirstFrame_ = selected.block->firstFrame;
            dryPcm_.swap(history);
        }
        set_ = std::move(selected.set);
        timeline_ = std::move(selected.timeline);
        choices_.clear();
        if (choice_) atlasReady_ = false;
        if (choice_ || (mirrorMask_ & (1 << next))) {
            // Only the committed variation needs a chart. The first 16 beats
            // run at the outgoing BPM, followed by the authored sweep.
            nextChart_ = std::async(std::launch::async, [&charts = source_.charts, set = set_, timeline = timeline_,
                                                         mask = mirrorMask_, options] {
                auto data = charts.prepare(set, timeline, mask);
                return std::make_unique<StageChart>(data, options.mirror, false, false, options.autoPlay, -1,
                                                    options.randomMode, options.randomSeed, false);
            });
        }
    }
    if (!nextChart_.valid()) return false;
    if (clock < timeline_.bridges[next - 1].timesMs[64] && nextChart_.wait_for(0s) != std::future_status::ready)
        return false;
    auto prepared = nextChart_.get();
    {
        MusicLock lock(audio);
        chart.replaceFuture(std::move(*prepared), next);
    }
    battle_.replaceFuture(timeline_, chart, choice_);
    return true;
}

void MegamixStage::processAudio(StageChart& chart, float* samples, int frames, int64_t firstFrame) {
    const int64_t start = (firstFrame - dryFirstFrame_) * 2;
    const auto from = std::max<int64_t>(0, -start);
    const auto end = std::min<int64_t>(2 * frames, int64_t(dryPcm_.size()) - start);
    for (auto i = from; i < end; ++i)
        dryPcm_[start + i] = int16_t(std::clamp(std::lrint(samples[i] * 32767.f), -32768L, 32767L));
    chart.processAudio(samples, frames, firstFrame, dryPcm_, dryFirstFrame_);
}

bool MegamixStage::update(StageChart& chart, double clock, Audio& audio, const PlayOptions& options) {
    const bool changed = commitNext(chart, clock, audio, options);
    const int before = battle_.turn();
    battle_.update(chart, clock);
    if (battle_.turn() != before) prepareNext();
    const auto& current = battle_.current();
    // The display follows the judgement score. It never feeds back into a
    // CPU decision, a star award, or the stored result (18037478f).
    for (int side = 0; side < 2; ++side) {
        float& display = displayedScores_[side];
        const float delta = float(side ? current.cpu : current.you) - display;
        const float step = std::max(286.5f, std::abs(delta) * float(clock - previousClock_) * .01f);
        display += std::clamp(delta, -step, step);
        auto& pace = pace_[side];
        const int next = battle_.pace(side);
        if (announcedTurn_ != battle_.turn() || next != pace.current) pace = {next, pace.current, clock};
    }
    previousClock_ = clock;
    if (announcedTurn_ != battle_.turn()) {
        announcedTurn_ = battle_.turn();
        if (exceed()) {
            audio.stopSample(newTurn);
            audio.sfx(activated, .501187f * 63 / 127, 1);
        } else if (announcedTurn_ > 0)
            audio.sfx(newTurn, .501187f * 96 / 127, 1);
        if (current.gear && options.systemVoice) {
            // 180379036: the local player alone owns the activation line.
            const int index = current.gear < 3 ? current.gear : SDL_rand(10) == 9 ? 0 : 3;
            if (const auto& voice = source_.gearVoices[index]) audio.announce(*voice);
        }
    }
    // Keep the phone in portrait through every bridge unless the player
    // explicitly opens the submonitor. Finish its READY clip before closing.
    if (padOpen_ && (!battle_.waiting() || clock >= lockTime() ||
                     (gearAt_ >= 0 && clock - gearAt_ >= 40000. / 120))) {
        padOpen_ = false;
        touch_.reset();
    }
    return changed;
}

bool MegamixStage::input(const GameInput& e, double clock, Audio& audio, PlayOptions& options) {
    using Type = GameInput::Type;
    const bool press = e.type == Type::KeyDown && !e.repeat;
    if (e.type == Type::FocusLost) {
        touch_.reset();
        return false;
    }
    if (!battle_.waiting()) return false;
    const bool open = clock < lockTime() && !locked_;
    const bool reopen =
        !padOpen_ && e.type == Type::TouchDown && e.x >= 870 && e.x < Width && e.y >= 578 && e.y < 978;
    if (open && (reopen || (press && e.button == Subscreen))) {
        padOpen_ = !padOpen_;
        padAt_ = clock;
        gearAt_ = -1;
        touch_.reset();
        return true;
    }
    int action = -1;
    if (padOpen_) {
        if (e.type == Type::Back || (e.type == Type::KeyUp && e.button == Back)) action = closeButton;
        if (e.type == Type::TouchDown && !touch_) touch_ = Touch{e.finger, padAction(e)};
        if ((e.type == Type::TouchUp || e.type == Type::TouchCancel) && touch_ && touch_->finger == e.finger) {
            if (e.type == Type::TouchUp && touch_->action == padAction(e)) action = touch_->action;
            touch_.reset();
        }
    }
    if (action == closeButton) {
        padOpen_ = false;
        touch_.reset();
        return true;
    }
    if ((action == gearButton || (press && e.button == Start)) && acceptsGear(clock)) {
        battle_.toggleGear();
        gearAt_ = clock;
        audio.sfx(battle_.requested() ? gearSet : gearCancel, battle_.requested() ? .43655f : .31270f, 1);
        return true;
    }
    if (!open) return padOpen_;
    if (press && e.button >= BTA && e.button <= BTD && options.megamixButtons) action = e.button - BTA;
    if (action >= 0 && action < cardCount()) {
        choice_ = action;
        choiceAt_ = clock;
        publishChoice(audio);
        audio.sfx(cardSound, .75f, 1);
        return true;
    }
    if (action == selectButton || action == mirrorButton) {
        if (action == selectButton)
            options.megamixButtons = !options.megamixButtons;
        else
            mirrorMask_ ^= 1 << (battle_.turn() + 1);
        audio.sfx(optionSound, .4121346f, 1);
        return true;
    }
    return padOpen_;
}

void MegamixStage::drawPad(Render& render, double clock, const PlayOptions& options) {
    const auto age = std::max(0., clock - padAt_);
    const auto enter = [&](std::string_view movie, std::string_view start, std::string_view loop, Rect area,
                           double elapsed, const Bindings& art = {}) {
        const auto duration = render.afpDuration(pad, movie, start);
        const bool active = elapsed >= duration;
        render.afp(pad, movie, active ? loop : start, active ? elapsed - duration : elapsed, active, area, art);
    };
    enter("page_megamix_stagemain", "in", "in_end", submonitor, age);
    enter("mm_select_all", "in", "loop", submonitor, age);
    const double in = render.afpDuration(pad, "mm_jk_select", "jk_select_in");
    for (int i = 0; i < 4; ++i) {
        const float x = 480.f * i;
        const Rect region{x, 120, 480, 530};
        if (i >= cardCount()) {
            render.afp(pad, "mm_jk_select", "emp_loop", age, true, region);
            continue;
        }
        const auto& track = set_.picks[battle_.turn() + 1 + 2 * i].selection;
        const Bindings art{{"jacket", track.asset(track.jacket)}, {"level", ""}, {"title", ""}};
        const bool selected = choice_ == i;
        if (selected && age >= in)
            enter("mm_jk_select", "jk_select_1tap", "jk_select_1tap_loop", region,
                  std::min(age - in, clock - choiceAt_), art);
        else
            enter("mm_jk_select", "jk_select_in", "jk_select_loop", region, age, art);
        if (age >= in) {
            drawHorizontalLevel(render, track, {x + 140, selected ? 495.f : 515.f, 200, 50});
            render.text(track.title, x + 240, selected ? 585 : 605, 24, White, TextAlign::Center, 420,
                        TextFont::MaruGothicW4);
        }
    }
    const bool mirror = options.mirror != bool(mirrorMask_ & (1 << (battle_.turn() + 1)));
    render.afp(pad, "bt_mirror", "0", 0, false, {788, 124, 344, 48},
               {{"text", mirror ? "megamix/pad/text_mirror_on.png" : "megamix/pad/text_mirror_off.png"}});
    render.afp(
        pad, "bt_select", "0", 0, false, {1508, 124, 344, 48},
        {{"text", options.megamixButtons ? "megamix/pad/text_bt_sel_on.png" : "megamix/pad/text_bt_sel_off.png"}});
    if (!battle_.canRequest())
        enter("button", "osenai_in", "osenai_loop", button, age);
    else if (battle_.requested())
        enter("button", "oshiteru_in", "oshiteru_loop", button, gearAt_ >= 0 ? clock - gearAt_ : age);
    else if (gearAt_ >= 0)
        render.afp(pad, "button", "oshiteru_to_oseru", clock - gearAt_, false, button);
    else
        enter("button", "oseru_in", "oseru_loop", button, age);
}

void MegamixStage::prepareLabels(Render& render, const PlayerCard& player) {
    if (!atlasReady_) {
        render.captureImage(atlas, 840, height, [&] {
            for (int i = 0; i < 12; ++i) {
                const auto& pick = set_.picks[i].selection;
                const float y = i * 64.f;
                drawHorizontalLevel(render, pick, {0, y, 200, 50}, .75f);
                render.text(pick.title + " / " + pick.artist, 414, y + 22, 21, White, TextAlign::Center, 420,
                            TextFont::MaruGothicW4);
                render.text(std::to_string(i + 1), 654, y + 24, 24, White, TextAlign::Center, 44, TextFont::Display);
            }
            render.text(player.name, 123, 816, 44, White, TextAlign::Center, 236, TextFont::Display, 5,
                        {.2f, .2f, .2f, 1});
            render.text("CPU", 378, 816, 44, White, TextAlign::Center, 236, TextFont::Display, 5, {.2f, .2f, .2f, 1});
            drawForceWidget(render, {510, 773, 166, 70}, player.force);
        });
        atlasReady_ = true;
    }
}

// 180480efc: static covers and GEAR effects are behind the playfield and
// use the same brightness pass as the background. Only the HUD sits above it.
void MegamixStage::drawBack(Render& render, double clock, int priority, const PlayerCard& player) {
    const int t = battle_.turn();
    const auto& round = timeline_.rounds[t];
    const auto& score = battle_.current();
    const double since = std::max(0., clock - round.startMs);
    const double gearAge = score.done ? clock - round.endMs : since;
    if (priority == 58) {
        if (exceed()) {
            const auto layer =
                score.cpuGear ? (score.gear ? "ef_exg_on_sita_both" : "ef_exg_on_sita_red") : "ef_exg_on_sita";
            gearLayer(render, layer, score.done, gearAge);
        }
        return;
    }
    prepareLabels(render, player);
    const auto jacket = [&](int i, std::string_view state, double ms) {
        const auto& pick = set_.picks[i];
        const bool plain = i == 0 || i == 11;
        render.afp(hud, "mm_jaket_now", state, ms, state.ends_with("loop"), portrait,
                   {{"jacket", pick.selection.asset(pick.selection.jacket)},
                    {"level", art(0, i * 64.f, 200, 50)},
                    {"select", plain        ? ""
                               : pick.owner ? "megamix/hud/text_rivalsel.png"
                                            : "megamix/hud/text_yoursel.png"},
                    {"frame", plain        ? ""
                              : pick.owner ? "megamix/hud/frame_jaket_lrival.png"
                                           : "megamix/hud/frame_jaket_lyour.png"}});
    };
    const auto tag = [&](int i, bool leaving) {
        if (i < 1 || i > 10) return;
        const bool rival = set_.picks[i].owner != 0;
        const auto name = rival ? "sel_rival" : "tex_select_your";
        const Rect bounds{rival ? 694.f : 0.f, 324, 386, 178};
        const auto in = render.afpDuration(hud, name, "in");
        if (leaving) {
            if (since < render.afpDuration(hud, name, "out")) render.afp(hud, name, "out", since, false, bounds);
        } else
            render.afp(hud, name, since < in ? "in" : "in_end", since, false, bounds);
    };
    if (priority == 59) {
        if (!t) jacket(0, "center_loop", since);
        if (t && since < render.afpDuration(hud, "mm_jaket_now", "center_out")) {
            jacket(t - 1, "center_out", since);
            tag(t - 1, true);
        }
        if (battle_.waiting() && clock >= lockTime()) {
            const double age = clock - lockTime();
            const std::string side = set_.picks[t + 1].owner ? "right" : "left";
            const double in = render.afpDuration(hud, "mm_jaket_now", "jk_in_" + side);
            jacket(t + 1, age < in ? "jk_in_" + side : side + "_loop", age);
        }
        return;
    }
    if (t) {
        const auto slide = set_.picks[t].owner ? "right_to_center" : "left_to_center";
        jacket(t, since < render.afpDuration(hud, "mm_jaket_now", slide) ? slide : "center_loop", since);
        tag(t, false);
    }
    if (exceed()) {
        const auto level = [](int v) { return v ? "megamix/hud/f_lv" + std::to_string(v) + ".png" : std::string{}; };
        gearLayer(render, "ef_exg_on_ue", score.done, gearAge,
                  {{"left_level", level(score.gear)}, {"right_level", level(score.cpuGear)}});
    }
}

void MegamixStage::drawHud(Render& render, double clock, double age, double bpm, const PlayOptions& options,
                           const PlayerCard& player) {
    const int t = battle_.turn();
    const auto& round = timeline_.rounds[t];
    const auto& score = battle_.current();
    const auto& stars = battle_.result().stars;
    const bool waiting = battle_.waiting();
    const double gap = clock - round.endMs;
    const int label = t + int(waiting && clock >= lockTime());
    prepareLabels(render, player);
    const auto turn = art(632, t * 64.f, 44, 28);
    const auto movie = [&](std::string_view name, std::string_view entry, std::string_view loop, double ms,
                           Rect bounds, const Bindings& bindings = {}) {
        const auto duration = render.afpDuration(hud, name, entry);
        render.afp(hud, name, ms < duration ? entry : loop, ms < duration ? ms : ms - duration, ms >= duration,
                   bounds, bindings);
    };
    const auto text = [&](std::string_view value, float x, float y, float w, float size) {
        render.text(value, x, y, size, White, TextAlign::Center, w, TextFont::Display);
    };
    auto& bindings = hudBindings_;
    bindings["title"] = art(204, label * 64.f, 420, 26);
    bindings["level"] = art(0, label * 64.f, 200, 50);
    starBindings_["turn"] = turn;
    for (int side = 0; side < 2; ++side) {
        const std::string prefix = side ? "right_" : "left_";
        if (int value = int(displayedScores_[side]); value != boundScores_[side]) {
            boundScores_[side] = value;
            for (int d = 0; d < 8; ++d) {
                auto& number = bindings[prefix + "score_" + std::to_string(d)];
                number.path = scoreDigits_[value % 10];
                number.tint = d && !value ? ScoreLeadingZero : White;
                value /= 10;
            }
        }
        if (stars[side] != boundStars_[side]) {
            boundStars_[side] = stars[side];
            for (int d = 0; d < 2; ++d) {
                auto& digit = starBindings_[prefix + std::to_string(d)];
                digit.path = pointDigits_[stars[side] / (d ? 10 : 1) % 10];
                digit.tint = d && stars[side] < 10 ? ScoreLeadingZero : White;
            }
        }
    }
    const double intro = render.afpDuration(hud, "megamix_main", "megamix_in");
    const auto loopAt = intro + render.afpDuration(hud, "megamix_main", "end_hud_in");
    const auto clip = age < intro ? "megamix_in" : age < loopAt ? "end_hud_in" : "megamix_loop";
    const auto at = age < intro ? age : age < loopAt ? age - intro : age - loopAt;
    render.afp(hud, "megamix_main", clip, at, age >= loopAt, portrait, bindings);
    // 18041411f..41417c and 180378857..378938. The title may already
    // preview the next song while the completed turn's clock stays full.
    const double start = t ? round.startMs : 0.;
    const float progress = std::clamp(float((clock - start) / (round.endMs - start)), 0.f, 1.f);
    const auto bar = render.afpAnchor(hud, "megamix_main", clip, "mm_time_usr");
    if (bar.opacity > 0)
        render.afp(hud, "mm_time", "music_start", int(progress * 616) * 1000. / 120 + .01, false,
                   {bar.position.x - 308, bar.position.y - 17, 616, 34});
    const auto track = render.afpAnchor(hud, "megamix_main", clip, "hud_track_usr");
    if (track.opacity > 0) {
        bindings["title"].tint.a = bindings["level"].tint.a = track.opacity;
        render.afp(hud, "hud_track_base", "0", 0, false,
                   {track.position.x - 280, track.position.y - 13, 560, 26}, bindings);
    }
    char speed[16];
    std::snprintf(speed, sizeof(speed), "%.2f", options.speed);
    text(std::to_string(int(bpm)), 231, 668, 70, 23);
    text(speed, 231, 702, 70, 23);
    const int difference = int(displayedScores_[0]) - int(displayedScores_[1]);
    // 180374f6d..18037511e compresses the difference with two sine passes.
    const float ratio = std::clamp(difference, -1000000, 1000000) / 1000000.f;
    constexpr float halfPi = 1.57079632679f;
    const int frame = 540 + int(1080 * .2125f * std::sin(halfPi * std::sin(halfPi * ratio)));
    render.afp(hud, "score_vs", "0", frame * 1000. / 120 + .01, false, {0, 200, 1080, 124},
               {{"left", "megamix/hud/gauge_blue.png"}, {"right", "megamix/hud/gauge_red.png"}, {"diff", ""}});
    text((difference > 0 ? "+" : "") + std::to_string(difference), 540, 242, 168, 27);
    for (int s = 0; s < 2; ++s) {
        const auto& pace = pace_[s];
        constexpr std::array suffix{"", "uc", "puc", "spuc"};
        const std::string prefix = s ? "pace_right_" : "pace_left_";
        const double life = clock - pace.changed;
        const Rect area{0, 0, 1080, 324};
        if (pace.current)
            movie(prefix + suffix[pace.current], "in", "in_end", life, area);
        else if (pace.previous && life < render.afpDuration(hud, prefix + suffix[pace.previous], "out"))
            render.afp(hud, prefix + suffix[pace.previous], "out", life, false, area);
    }
    render.afp(hud, "score_mine", "0", 0, false, {0, 0, 1080, 324}, bindings);
    render.afp(hud, "score_rival", "0", 0, false, {0, 0, 1080, 324}, bindings);
    movie("mm_star", "star_in", "star_loop", age, portrait, starBindings_);

    const double since = std::max(0., clock - round.startMs);
    const int charge = battle_.gauge(), level = battle_.level();
    constexpr int costs[]{0, 10000, 25000, 40000};
    const int fill = level == 3 ? 240 : level * 80 + (charge - costs[level]) * 80 / (costs[level + 1] - costs[level]);
    constexpr Rect gauge{680, 250, 400, 660};
    render.afp(hud, "ex_gauge", "fill", fill * 1000. / 120 + .01, false, gauge);
    if (level) {
        const auto key = "lv" + std::to_string(level);
        render.afp(hud, "gauge_eglv", key + "_loop", clock, true, gauge);
    }
    if (battle_.requested()) movie("set_exgear", "set_in", "set_loop", clock - gearAt_, {870, 578, 210, 400});
    if (exceed()) {
        gearLayer(render, "ef_exg_on_main", score.done, score.done ? gap : since);
        for (int s = 0; s < 2; ++s) {
            const int gear = s ? score.cpuGear : score.gear;
            if (!gear) continue;
            const auto name = s ? "eg_top_lv_right" : "eg_top_lv_left";
            const Rect area{s * 540.f, -30, 540, 240};
            const Bindings number{{"level", "megamix/hud/icon_eg_lv" + std::to_string(gear) + "_s.png"}};
            if (!score.done)
                movie(name, "in", "in_end", since, area, number);
            else if (gap < render.afpDuration(hud, name, "out"))
                render.afp(hud, name, "out", gap, false, area, number);
        }
    }
    if (score.done) {
        // The one-second point pause and the add/out labels are independent
        // of the next downbeat (180379489..a8). Do not cover its preview.
        const double add = gap - 1000;
        const double out = add - render.afpDuration(hud, "mm_side", "add_in");
        const double duration = render.afpDuration(hud, "mm_side", "out");
        const auto notice = !waiting                  ? ""
                            : t == 10                 ? "megamix/hud/text_next_track_mega.png"
                            : set_.picks[t + 1].owner ? "megamix/hud/text_next_rival.png"
                                                      : "megamix/hud/text_next_you.png";
        const Bindings sideArt{{"turn", turn}, {"next", notice}};
        if (add <= 0)
            movie("mm_side", "point_in", "point_loop", gap, portrait, sideArt);
        else if (out < 0)
            render.afp(hud, "mm_side", "add_in", add, false, portrait, sideArt);
        else if (out < duration)
            render.afp(hud, "mm_side", "out", out, false, portrait, sideArt);
        for (int s = 0; s < 2 && out < duration; ++s) {
            const int gear = s ? score.cpuGear : score.gear;
            const int delta = s ? score.theirs : score.yours;
            const std::string bonus =
                gear ? "megamix/hud/side_eg_lv" + std::to_string(gear) + (delta ? ".png" : "_failed.png") : "";
            const Bindings award{
                {"base", s ? "megamix/hud/score_rivalstar_red.png" : "megamix/hud/score_yourstar_blue.png"},
                {"bonus", bonus}};
            const auto movieName = s ? "mm_side_right" : "mm_side_left";
            if (add <= 0)
                movie(movieName, "point_in", "point_loop", gap, portrait, award);
            else
                movie(movieName, delta ? "add_in" : "add_in_non", delta ? "add_in_loop" : "add_in_non_loop", add,
                      portrait, award);
            if (gap >= render.afpDuration(hud, movieName, "point_in")) {
                const float x = s ? 894.f : 186.f;
                const int total = stars[s] - (add <= 0 ? delta : 0);
                if (total >= 10)
                    render.image(pointDigits_[total / 10], {x - 94, 919, 94, 192});
                render.image(pointDigits_[total % 10], {total < 10 ? x - 47 : x, 919, 94, 192});
            }
        }
    }
    if (options.autoPlay) render.text("AUTO", 933, 1857, 20, White, TextAlign::Right, 85, TextFont::Display);
}
} // namespace sdvx
