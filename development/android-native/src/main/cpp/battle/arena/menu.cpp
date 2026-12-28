#include "cabinet/cabinet.h"
#include "crew/catalog.h"
#include "graphics/widgets.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>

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

namespace {
constexpr std::string_view matchFolder = "arena/match";
constexpr std::string_view resultFolder = "arena/result";
constexpr Rect screen{0, 0, Width, Height};
std::string rankIcon(int rank) {
    static constexpr std::array labels{"1st", "2nd", "3rd", "4th"};
    return std::string("arena/result/arena_totalresult_icon_") + labels[rank - 1] + ".png";
}
}

void Cabinet::drawArenaVote(double age) {
    using enum BattleMatch::Phase;
    const auto& m = battleMatch_;
    if (m.phase == Search || m.phase == Fill) {
        const auto open = render_.afpDuration(matchFolder, "window_mode_sel", "in");
        const auto close = render_.afpDuration(matchFolder, "window_mode_sel", "out");
        const auto decision = m.points ? "decide_point" : "decide_score";
        const auto decided = render_.afpDuration(matchFolder, "mode_sel", decision);
        if (m.phase == Fill && age >= decided + close) return;
        const bool closing = m.phase == Fill && age >= decided;
        render_.afp(matchFolder, "window_mode_sel", closing ? "out" : m.phase == Search && age < open ? "in" : "in_end",
                    closing ? age - decided : age);
        if (!closing && (m.phase == Fill || age >= open)) {
            render_.afp(matchFolder, "mode_sel", m.phase == Fill ? decision : m.points ? "loop_point" : "loop_score",
                        m.phase == Fill ? age : age - open, m.phase == Search, {0,680,1080,560});
        }
        return;
    }
    if (m.phase == Vote) {
        const auto intro = render_.afpDuration(matchFolder, "window_mode_voting", "in_vote");
        render_.afp(matchFolder, "window_mode_voting", age < intro ? "in_vote" : "vote",
                    age < intro ? age : age - intro, age >= intro);
    } else if (m.phase == Rule || m.phase == CloseRule) {
        const Bindings result{{"mode", m.points ? "arena/match/text_mode_point.png" : "arena/match/text_mode_score.png"}};
        if (m.phase == Rule) {
            const auto intro = render_.afpDuration(matchFolder, "page_voting_result", "in");
            render_.afp(matchFolder, "window_mode_voting", "in_end", 0);
            render_.afp(matchFolder, "page_voting_result", age < intro ? "in" : "in_end", age, false,
                        {0,460,1080,1000}, result);
        } else render_.afp(matchFolder, "window_mode_voting", "out_result", age, false, screen, result);
    }
}

void Cabinet::drawArenaLevel(double elapsed) {
    render_.afp("menu", "bg_room", "60", elapsed, true);
    const auto owner = arenaRound().owner;
    drawProfileCard(render_, {390,205,300,300}, cpuCard(int(owner)), true);
    drawHorizontalLevel(render_, stageTrack().arena->opponents, {440,510,200,50});
    drawSongOverlay();
    render_.image("arena/match/text_level_select.png", {336,1390,408,24});
    footer();
}

void Cabinet::drawArenaBoard(double elapsed) {
    const auto& game = arena_->series;
    const auto& board = game.board;
    const int round = int(sessionResults_.size());
    const bool final = round == 4;
    if (elapsed < arena_->boardDelay) {
        // 1803a5460: announce the local rank at info_in, hold loop, then out.
        const auto movie = arena_->finale();
        const auto info = render_.afpDuration(resultFolder, movie, "in");
        const auto loop = info + render_.afpDuration(resultFolder, movie, "info_in");
        const auto out = loop + 2000.;
        const auto clip = elapsed < info ? "in" : elapsed < loop ? "info_in" : elapsed < out ? "loop" : "out";
        const auto time = elapsed - (elapsed < info ? 0. : elapsed < loop ? info : elapsed < out ? loop : out);
        const auto card = playerCard();
        render_.afp(resultFolder, movie, clip, time, false, screen,
                    {{"appeal", card.appealImage}, {"crew", crewInfo(card.crew).preview},
                     {"rank", rankIcon(board.ranks[0])}});
        if (elapsed >= loop && elapsed < out)
            render_.text(card.name, 540, 1180, 73, White, TextAlign::Center, 600, TextFont::Display);
        return;
    }
    if (arena_->personal) {
        drawResult(now_ - resultRewardsAt_);
        return;
    }
    elapsed -= arena_->boardDelay;
    constexpr auto profiles = "runtime/arena-profiles";
    constexpr auto cards = "runtime/arena-rows";
    constexpr int profileHeight = 4 * 360 + 50;
    constexpr int height = 4 * 500;
    if (!arena_->labelsReady) {
        render_.captureImage(profiles, 960, profileHeight, [&] {
            for (int i = 0; i < 4; ++i) drawBattleProfile(i, 360.f * i);
            drawHorizontalLevel(render_, stageTrack(), {0,1440,200,50});
            drawHorizontalLevel(render_, stageTrack().arena->opponents, {200,1440,200,50});
        });
        render_.captureImage(cards, 1080, height, [&] {
            for (int row = 0; row < 4; ++row) {
                const auto i = board.order[row];
                const auto y = row * 500.f;
                const int rank = board.ranks[i];
                const int delta = board.previous[i] - rank;
                const auto arrow = delta > 0 ? "up" : delta < 0 ? "down" : "equal";
                const auto badge = rankIcon(rank);
                render_.afp(resultFolder, "big_3_result", "0", 0, false, {0,y,1080,500},
                    {{"nameplate", captured(profiles, profileHeight, {0,360.f*i,960,360})},
                     {"level", captured(profiles, profileHeight, {i ? 200.f : 0.f,1440,200,50})},
                     {"rank", badge}, {"arrow", !board.previous[i] ? "" : std::string("arena/result/arena_arrow_") + arrow + ".png"},
                     {"mine", i ? "" : "arena/result/txt_your_ranking.png"}});
                // 1803a941d: even in STAR POINT the main digits show the
                // cumulative score. The diff slot alone changes into eight stars.
                const bool ex = game.ultimate;
                int value = ex ? board.exScores[i] : board.scores[i];
                Bindings digits;
                for (int d=0; d < (ex ? 5 : 8); ++d) {
                    auto& number = digits["digit_" + std::to_string(d)];
                    number.path = "hud/num_score_" + std::to_string(value % 10) + ".png";
                    if (!value && d) number.tint = ScoreLeadingZero;
                    value /= 10;
                }
                const bool sub = ex || stageOptions_.sCritical || result_.autoPlay;
                if (!sub) digits["arena_exscore_base"] = "";
                render_.afp(resultFolder, ex ? "arena_score_ex" : "arena_score", "0", 0, false, {0,y,1080,500}, digits);
                char text[16];
                if (sub) {
                    std::snprintf(text, sizeof(text), ex ? "%08d" : "%05d", ex ? board.scores[i] : board.exScores[i]);
                    render_.text(text, ex ? 957 : 970, y+370, 24, ex ? Color{.56f,.86f,.97f,1} : Color{.97f,.86f,.56f,1},
                                 TextAlign::Center, 136, TextFont::Display, 4, ex ? Color{.1f,.43f,.47f,1} : Color{.47f,.31f,.1f,1});
                }
                const auto gap = board.totals[board.order[0]] - board.totals[i];
                if (!game.points && gap) {
                    render_.afp(resultFolder, "score_diff", "0", 0, false, {257,y+362,288,50});
                    std::snprintf(text, sizeof(text), ex ? "%05d" : "%08d", gap);
                    render_.text(text, 471, y+395, 24, {.99f,.45f,.45f,1}, TextAlign::Center, 118, TextFont::Display);
                }
            }
        });
        arena_->labelsReady = true;
    }
    Bindings data{{"title", final ? "arena/result/txt_title_final.png" : "arena/result/txt_title_midterm.png"},
                  {"round", final ? "arena/result/arena_roundfinal.png" : "arena/result/arena_round" + std::to_string(round) + ".png"}};
    for (int row = 0; row < 4; ++row) {
        data["player_" + std::to_string(row + 1)] =
            captured(cards, height, {0,500.f*row,1080,500});
    }
    const auto open = render_.afpDuration(resultFolder, "result_all_arena", "in");
    render_.afp(resultFolder, "result_all_arena", elapsed < open ? "in" : "loop",
                elapsed < open ? elapsed : elapsed - open, elapsed >= open, screen, data);
    if (game.points && elapsed >= open) {
        for (int row = 0; row < 4; ++row) {
            const auto i = board.order[row];
            const int old = board.totals[i] - board.gained[i];
            static constexpr std::array x{20,54,88,123,157,191,225,259};
            for (int n = 0; n < board.totals[i]; ++n)
                render_.afp(resultFolder, n < old ? "star_old" : "star_new", "loop", elapsed - open, true,
                            {216.5f + x[n],508.5f + 340*row,81,81});
        }
    }
    footer(true);
}

} // namespace sdvx
