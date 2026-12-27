#include "cabinet.h"

#include <SDL3/SDL.h>
#include <algorithm>

namespace sdvx {
namespace {
constexpr auto LevelIn = "selection_ui/audio/se_02_in003_difficulty.wav";
constexpr auto LevelOut = "selection_ui/audio/se_03_out004_difficulty.wav";
constexpr auto MusicCursor = "menu/audio/cursor/se_04_cursor002_musicselect.wav";
constexpr auto LevelCursor = "menu/audio/cursor/se_04_cursor003_difficulty.wav";
constexpr auto MoreMusic = "楽曲不足　拡張曲パックを導入してください";
}

bool Cabinet::prepareMegamix() {
    MegamixSelection draft;
    int count = 0;
    for (int s = 0; s < int(songs_.size()); ++s) {
        auto& song = songs_[s];
        song.megamixCharts = 0;
        // The 20260915 phrase masks cover the normal ladder through slot 5.
        // A chart can be used for any of INTRO, a middle turn, or OUTRO.
        for (const auto& row : song.charts) {
            const int slot = row.musicType + 1, id = row.track.id;
            if (!row.installed || !hasMegamixPhrase(id, slot, MegamixPhrase::Main) ||
                !hasMegamixPhrase(id, slot, MegamixPhrase::Intro) ||
                !hasMegamixPhrase(id, slot, MegamixPhrase::Ending))
                break;
            draft.candidates.push_back({s, song.megamixCharts++, slot, row.track.level});
        }
        if (song.megamixCharts) ++count;
    }
    if (count < 5) {
        notice(MoreMusic);
        return false;
    }
    draft.seed = SDL_rand_bits();
    megamix_.emplace(std::move(draft));
    render_.queueAfp("megamix/match", "paseli_credit", "page_change");
    render_.queueAfp("megamix/match", "page_arena", "in");
    render_.queueAfp("megamix/match", "cursor_02", "in");
    render_.queueAfp("megamix/select", "box_mix_slot", "0");
    render_.queueAfp("megamix/select", "window_megamix_level_sel", "in");
    return true;
}

void Cabinet::setMatchPhase(MegamixMatch::Phase phase) {
    using enum MegamixMatch::Phase;
    auto& m = megamix_->match;
    m.phase = phase;
    m.since = now_;
    switch (phase) {
    case Format:
        m.deadline = std::min(modeStarted_ + ModeTime, now_ + 20000);
        render_.queueAfp("megamix/match", "matching_mode_all", "in");
        render_.queueAfp("megamix/match", "tenkey", "in");
        play(EntryOpenHigh, 1);
        break;
    case Decide:
        m.cursorY = m.local ? 775 : 652;
        play(Cabinet::Decide, 1);
        break;
    case LeaveFormat:
        play(EntryCloseHigh, 1);
        break;
    case RoomCode:
        // The room-ID function is available on ONLINE only. The digits
        // belong exclusively to this scene, never to the card or its PIN.
        m.pad = true;
        m.padAt = now_;
        m.deadline = now_ + 30000;
        play("megamix/match/sound/room-in.wav", .44668359f);
        break;
    case CloseCode: break;
    case Search:
        m.pad = false;
        m.digits.clear();
        m.labelsReady = false;
        m.searchAt = now_;
        m.deadline = now_ + (m.local ? 45000 : 90000);
        navigator_.play(NavigatorCue::ArenaSearch, selectedCrew_, now_);
        audio_.startEffectLoop("entry_original/audio/s221_general_waiting_loop_02.wav", twoDxGain(94), 28620);
        break;
    case Fill:
        audio_.stopEffectLoop();
        navigator_.play(NavigatorCue::Leave, selectedCrew_, now_);
        play("flow/se_01_short002_matching_ok.wav", 1);
        break;
    case Paired:
        m.joinedAt = now_;
        play("megamix/match/sound/join.wav", twoDxGain(73));
        break;
    case Draw:
        megamix_->first = megamixPlayerFirst(megamix_->seed);
        audio_.startEffectLoop("megamix/match/sound/lottery-loop.wav", .56234133f);
        break;
    case Reveal:
        audio_.stopEffectLoop();
        play("megamix/match/sound/lottery-flame.wav", twoDxGain(63));
        play("megamix/match/sound/lottery-success.wav", twoDxGain(63));
        break;
    case Close: break;
    }
}

void Cabinet::toggleMatchPad() {
    auto& m = megamix_->match;
    if (m.phase == MegamixMatch::Phase::Search) {
        openSettings();
    } else if (m.phase == MegamixMatch::Phase::RoomCode) {
        m.pad = !m.pad;
        m.padAt = now_;
        resetInput();
    }
}

void Cabinet::matchDigit(int digit) {
    auto& m = megamix_->match;
    if (m.phase != MegamixMatch::Phase::RoomCode || m.fullAt >= 0 || now_ >= m.deadline ||
        now_ - m.since < render_.afpDuration("entry_checkin", "win_paseli_gray", "in")) return;
    if (digit < 0) {
        if (!m.digits.empty()) m.digits.pop_back();
        return;
    }
    audio_.sfx(PinInput, twoDxGain(78), 1);
    m.digits.push_back(char('0' + digit));
    if (m.digits.size() == 6) {
        m.fullAt = now_;
        play("megamix/match/sound/room-full.wav", .5371284f);
    }
}

void Cabinet::confirmMegamixMatch(bool timeout) {
    using enum MegamixMatch::Phase;
    const auto& m = megamix_->match;
    const double age = now_ - m.since;
    switch (m.phase) {
    case Format:
        if (timeout || now_ >= m.deadline) setMatchPhase(LeaveFormat);
        else if (age >= render_.afpDuration("megamix/match", "page_arena", "in")) setMatchPhase(Decide);
        break;
    case RoomCode:
        if (age >= render_.afpDuration("entry_checkin", "win_paseli_gray", "in") &&
            (m.fullAt < 0 || now_ - m.fullAt > 1000)) setMatchPhase(CloseCode);
        break;
    case Search:
        if (age <= 2000) return;
        if (!timeout) play("megamix/match/sound/skip.wav", twoDxGain(28));
        setMatchPhase(Fill);
        break;
    case Paired:
        if (age > 1500) setMatchPhase(Draw);
        break;
    default: break;
    }
}

void Cabinet::updateMegamixMatch() {
    using enum MegamixMatch::Phase;
    auto& m = megamix_->match;
    const double age = now_ - m.since;
    switch (m.phase) {
    case Format: {
        if (now_ >= m.deadline) { confirmMegamixMatch(true); return; }
        // 1800ca74f advances the cursor in integer pixels at 120 Hz.
        const int target = m.local ? 775 : 652;
        if (m.cursorY == target) break;
        const int ticks = int((now_ - m.cursorAt) * .12);
        for (int i = 0; i < ticks && m.cursorY != target; ++i) {
            const int delta = target - m.cursorY;
            m.cursorY += std::abs(delta) < 10 ? delta : int(.4f * delta);
        }
        m.cursorAt += ticks * 1000. / 120;
        break;
    }
    case Decide:
        if (age >= render_.afpDuration("megamix/match", "cursor_02", "decide_1")) setMatchPhase(LeaveFormat);
        break;
    case LeaveFormat:
        if (age > 167) enter(Page::Room);
        break;
    case RoomCode:
        if (m.fullAt >= 0 ? now_ - m.fullAt > 3000 : now_ >= m.deadline) confirmMegamixMatch(true);
        break;
    case CloseCode:
        if (age >= render_.afpDuration("entry_checkin", "win_paseli_gray", "out")) setMatchPhase(Search);
        break;
    case Search:
        if (now_ >= m.deadline) confirmMegamixMatch(true);
        break;
    case Fill:
        if (age > 1000) setMatchPhase(Paired);
        break;
    case Paired:
        if (age > 3000) confirmMegamixMatch(true);
        break;
    case Draw:
        if (age > 1000) setMatchPhase(Reveal);
        break;
    case Reveal:
        if (age > 4000) setMatchPhase(Close);
        break;
    case Close:
        if (age >= render_.afpDuration("megamix/match", "window_mode_voting", "out_result"))
            go(Page::Songs, true);
        break;
    }
}

void Cabinet::changeMegamixStep(MegamixSelection::Step next) {
    auto& mm = *megamix_;
    const bool wasLevel = mm.choosingLevels();
    mm.step = next;
    mm.labelsReady = false;
    mm.entered = now_;
    if (mm.choosingRival()) {
        // 18027e03c..27e0bd grants a separate rival-chart selection window.
        entered_ = now_;
        mm.limit = 30000;
    } else if (now_ - entered_ >= mm.limit) {
        // 18027d7c1: a time-up auto-fill still allows difficulty adjustment.
        entered_ = now_;
        mm.limit = 10000;
    }
    mm.leaving = -1;
    mm.focus = mm.choosingRival() ? mm.edge : 0;
    mm.stage = {};
    resetInput();
    audio_.stopPreview(true);
    previewAt_ = -1;
    if (mm.choosingLevels()) {
        play(LevelIn);
    } else {
        if (wasLevel) play(LevelOut);
        startSongSelectionAudio();
    }
}

void Cabinet::confirmMegamix(bool timeout) {
    auto& mm = *megamix_;
    using Step = MegamixSelection::Step;
    if (!mm.choosingLevels()) {
        songPromptPending_ = false;
        if (timeout) {
            // A time-up draw contains no duplicate songs, including the
            // titles already selected by the player. Keep the chosen order.
            std::vector<int> rest;
            for (int i = 0; i < int(songs_.size()); ++i)
                if (songs_[i].megamixCharts && std::ranges::find(mm.own, i, &MegamixCandidate::song) == mm.own.end())
                    rest.push_back(i);
            while (mm.own.size() < 5) {
                const auto index = SDL_rand(int(rest.size()));
                const int s = rest[index];
                rest.erase(rest.begin() + index);
                const auto& entry = songs_[s];
                const int c = 0;
                const auto& row = entry.charts[c];
                mm.own.push_back({s, c, row.musicType + 1, row.track.level});
            }
        } else {
            const auto selected = visibleSongs_[songIndex_];
            auto existing = std::ranges::find(mm.own, selected, &MegamixCandidate::song);
            if (existing != mm.own.end()) {
                mm.own.erase(existing);
                songFolders_[folderIndex(FolderKind::MixSlot)].count = int(mm.own.size());
                mm.focus = std::max(0, int(mm.own.size()) - 1);
                if (activeFolderKind() == FolderKind::MixSlot) rebuildSongs();
                play(LevelOut);
                return;
            }
            const auto& row = chart();
            mm.own.push_back({selected, chartIndex_, row.musicType + 1, row.track.level});
            mm.focus = int(mm.own.size()) - 1;
            play(Decide);
        }
        songFolders_[folderIndex(FolderKind::MixSlot)].count = int(mm.own.size());
        if (mm.own.size() == 5) changeMegamixStep(Step::OwnLevels);
        return;
    }

    if (mm.leaving >= 0) return;
    if (!timeout && now_ - mm.entered < render_.afpDuration("megamix/select", "window_megamix_level_sel", "in"))
        return;
    if (!mm.choosingRival()) {
        const int peak = std::ranges::max_element(mm.own, {}, &MegamixCandidate::level)->level;
        auto deck = megamixCpuDeck(mm.candidates, peak, mm.seed);
        if (deck.size() < 5) {
            // Keep the arcade difficulty band. The player can adjust the
            // five picks or install the expansion, without a second payment.
            mm.focus = 0;
            entered_ = now_;
            notice(MoreMusic);
            return;
        }
        mm.rival = std::move(deck);
        mm.edge = 0;
        // 18027e4f1..27e5d4 submits the CPU's INTRO or OUTRO before
        // constructing the offline match. Both use the player's full deck.
        mm.rivalEdge = SDL_rand(5);
    }
    play("megamix/sound/decide.wav");
    play(LevelOut);
    mm.leaving = now_;
    resetInput();
}

void Cabinet::backMegamix() {
    auto& mm = *megamix_;
    if (mm.leaving >= 0) return;
    if (mm.choosingRival()) {
        changeMegamixStep(MegamixSelection::Step::OwnLevels);
    } else {
        const auto pick = mm.own[mm.focus];
        mm.own.erase(mm.own.begin() + mm.focus);
        songFolders_[folderIndex(FolderKind::MixSlot)].count = int(mm.own.size());
        changeMegamixStep(MegamixSelection::Step::Songs);
        mm.focus = 3;
        const auto find = std::ranges::find(visibleSongs_, pick.song);
        if (find != visibleSongs_.end()) {
            songIndex_ = int(find - visibleSongs_.begin());
            chartIndex_ = visibleCharts_[songIndex_] < 0 ? pick.chart : visibleCharts_[songIndex_];
        }
    }
}

void Cabinet::moveMegamix(int side, int steps, bool dragCard) {
    auto& mm = *megamix_;
    if (!steps || mm.leaving >= 0) return;
    auto& deck = mm.deck();
    if (side == 1) {
        const bool reorder = (held_[FXL] || dragCard) && !mm.choosingRival();
        if (reorder && held_[FXL]) fxCombined_ = true;
        const int to = std::clamp(mm.focus + steps, 0, int(deck.size()) - 1);
        if (mm.focus == to) return;
        if (reorder) {
            mm.labelsReady = false;
            std::swap(deck[mm.focus], deck[to]);
            mm.focus = to;
            if (activeFolderKind() == FolderKind::MixSlot) rebuildSongs();
        } else {
            mm.focus = to;
            if (mm.choosingRival()) mm.edge = to;
        }
        play(reorder ? "megamix/sound/reorder.wav" : MusicCursor);
    } else if (mm.focus < int(deck.size())) {
        auto& pick = deck[mm.focus];
        const auto& song = songs_[pick.song];
        const int next = std::clamp(pick.chart + steps, 0, song.megamixCharts - 1);
        if (next == pick.chart) return;
        const auto& row = song.charts[next];
        pick = {pick.song, next, row.musicType + 1, row.track.level};
        mm.labelsReady = false;
        play(LevelCursor);
    }
}

void Cabinet::launchMegamix() {
    auto& mm = *megamix_;
    auto set = std::make_shared<MegamixSet>();
    set->playerFirst = mm.first;
    set->seed = mm.seed;
    auto& stage = mm.stage;
    stage.folder = "megamix";
    stage.chart = "megamix";
    stage.chartKey = "megamix";
    stage.title = "MEGAMIX BATTLE";
    stage.artist = stage.charter = stage.illustrator = "？？？？？";
    stage.jacket = "jk_megamix_b.png";
    stage.music = "megamix.wav";
    // The two boundary excerpts are additional plays. Their source titles
    // remain in the original five-song decks for their ordinary turns.
    for (int t = 0; t < 12; ++t) {
        const bool mine = t == 0 ? !mm.first : t == 11 ? mm.first : (t % 2 == 1) == mm.first;
        const int index = t == 0 || t == 11 ? (mine ? mm.rivalEdge : mm.edge) : (t - 1) / 2;
        const auto& pick = (mine ? mm.own : mm.rival)[index];
        const auto& song = songs_[pick.song].charts[pick.chart].track;
        const auto phrase = t == 0 ? MegamixPhrase::Intro : t == 11 ? MegamixPhrase::Ending : MegamixPhrase::Main;
        set->picks[t] = {song, pick.slot, phrase, t == 11 ? 0 : SDL_rand(MegamixLoopCount), int(!mine)};
        stage.bpmMin = t ? std::min(stage.bpmMin, song.bpmMin) : song.bpmMin;
        stage.bpmMax = std::max(stage.bpmMax, song.bpmMax);
    }
    stage.background = 85;
    stage.megamix = std::move(set);
    mm.leaving = -1;
    go(Page::Stage);
}
} // namespace sdvx
