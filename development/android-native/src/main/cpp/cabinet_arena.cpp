#include "cabinet.h"

#include <SDL3/SDL.h>
#include <algorithm>

namespace sdvx {

bool Cabinet::dealArena() {
    // Use the current installed library and the same difficulty boundaries
    // as ordinary selection. A search or folder filter only affects the human.
    std::vector<arena::Song> pool;
    pool.reserve(songs_.size());
    for (int i = 0; i < int(songs_.size()); ++i) {
        const auto& song = songs_[i];
        const auto [first, end] = chartRange(song);
        if (first == end) continue;
        arena::Song entry{song.charts.front().track.id, {}};
        for (int j = first; j < end; ++j) {
            const auto& row = song.charts[j];
            if (row.installed) entry.charts.push_back({i, j, row.musicType, row.track.level});
        }
        if (!entry.charts.empty()) pool.push_back(std::move(entry));
    }
    const auto& player = chart();
    const arena::Pick pick{visibleSongs_[songIndex_], chartIndex_, player.musicType, player.track.level};
    auto game = arena::deal(pool, pick, SDL_rand_bits(), arenaUltimate(), battleMatch_.points);
    if (!game) {
        notice("楽曲不足　拡張曲パックを導入してください");
        if (now_ - entered_ >= songTime()) entered_ = now_;
        return false;
    }
    arena_.emplace(ArenaSelection{std::move(*game), 0, {}});
    return true;
}

void Cabinet::beginArenaRound() {
    auto& battle = *arena_;
    const auto& round = arenaRound();
    battle.chart = round.pick.chart;
    const auto& track = chart().track;
    battle.stage = track;
    battle.stage.arena = std::make_shared<ArenaTrack>(ArenaTrack{track, round.seed, battle.series.ultimate});
    render_.queueAfp("next_area", "loading", "loading_in");
    go(battle.series.chooseLevel(track_) ? Page::ArenaLevel : Page::Matching);
}

void Cabinet::selectArenaLevel(int level) {
    if (now_ - entered_ < render_.afpDuration("selection_ui", "window_select", "in")) return;
    const auto& song = songs_[arenaRound().pick.song];
    const auto [first, end] = chartRange(song);
    const auto next = std::clamp(level, first, end - 1);
    auto& battle = *arena_;
    if (next == battle.chart || !song.charts[next].installed) return;
    battle.chart = next;
    auto opponents = std::move(battle.stage.arena);
    battle.stage = chart().track;
    battle.stage.arena = std::move(opponents);
    play("menu/audio/cursor/se_04_cursor003_difficulty.wav");
}

void Cabinet::voteArena(bool points) {
    if (!arenaMode() || battleMatch_.phase != BattleMatch::Phase::Search || battleMatch_.points == points) return;
    battleMatch_.points = points;
    play("menu/audio/cursor/se_04_cursor001_modeselect.wav", 1);
}

void Cabinet::switchArenaResult() {
    if (now_ - entered_ < arena_->boardDelay) return;
    arena_->personal = !arena_->personal;
    play(Cursor);
}
} // namespace sdvx
