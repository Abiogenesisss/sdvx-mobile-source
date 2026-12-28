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
    render_.queueAfp("megamix/select", "box_mix_slot", "0");
    render_.queueAfp("megamix/select", "window_megamix_level_sel", "in");
    return true;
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
