#include "cabinet/cabinet.h"
#include "crew/catalog.h"
#include "graphics/widgets.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>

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

namespace {
constexpr std::string_view selectFolder = "megamix/select";
constexpr std::string_view resultFolder = "megamix/result";
constexpr Rect screen{0, 0, Width, Height};
}

void Cabinet::drawMegamixSelection() {
    auto& mm = *megamix_;
    const double elapsed = now_ - entered_;
    const auto intro =
        mm.first ? "selection_ui/text_mega_senkou_mssel.png" : "selection_ui/text_mega_koukou_mssel.png";
    render_.afp(selectFolder, "draw_type", "0", 0, false, screen, {{"text", intro}});
    render_.afp(selectFolder, "operation_ms_sel", "operation_02", 0, false, {0, 1794, 1000, 70});
    if (wheel_ == Wheel::Songs) {
        render_.afp(selectFolder, "box_mix_slot", "0", 0, false, {866, 885, 170, 32}, {{"count", ""}});
        render_.text(std::to_string(mm.own.size()) + "/5", 1001, 906, 24, White, TextAlign::Center, 52,
                     TextFont::Display);
    }
    if (!mm.choosingLevels()) return;

    constexpr auto window = "window_megamix_level_sel";
    const bool rival = mm.choosingRival();
    const bool out = mm.leaving >= 0;
    const auto age = now_ - (out ? mm.leaving : mm.entered);
    const auto duration = render_.afpDuration(selectFolder, window, out ? "out" : "in");
    const auto clip = out ? "out" : age < duration ? "in" : "in_end";
    const std::string type = !rival ? "zisen" : mm.first ? "tasen_intro" : "tasen_outro";
    Bindings data{{"info", "selection_ui/text_info_mega_" + type + ".png"},
                  {"operation", "selection_ui/text_sousa_mega_" + type + ".png"}};
    if (rival) {
        data["top"] = "megamix/select/megasel_tasen_top.png";
        data["header"] = "selection_ui/text_megasel_rivalrsel.png";
    } else
        data["glow"] = "megamix/select/glow_green_i_feb.png";
    if (!mm.canReturnToSongs()) data["back"] = "";
    render_.afp(selectFolder, window, clip, age, false, screen, data);
    if (out || age < duration) return;

    const auto& picks = mm.deck();
    const auto selected = [&](int i) -> const Selection& {
        return songs_[picks[i].song].charts[picks[i].chart].track;
    };
    constexpr auto atlas = "runtime/megamix-selection";
    constexpr int height = 320;
    if (!mm.labelsReady) {
        render_.captureImage(atlas, 860, height, [&] {
            for (int i = 0; i < 5; ++i) {
                const auto& track = selected(i);
                const float y = i * 64.f;
                drawHorizontalLevel(render_, track, {0, y, 200, 50}, .75f);
                render_.text(track.title + " / " + track.artist, 204, y + 24, 22, White, TextAlign::Left, 596,
                             TextFont::MaruGothicW4);
            }
        });
        mm.labelsReady = true;
    }
    for (int i = 0; i < 5; ++i) {
        const auto& track = selected(i);
        const auto state = i == mm.focus ? "select_on" : "select_off";
        const float x = i == 0 ? 123.f : 119.f + 208.5f * i, y = 908.f + i * 63;
        const float row = i * 64.f;
        render_.afp(selectFolder, "fuda_jk_mega", state, age - duration, false, {x - 107, 633, 214, 222},
                    {{"jacket", track.asset(track.jacket)}});
        render_.afp(selectFolder, "fuda_track_mega", state, age - duration, false, {0, y - 35, 1080, 70},
                    {{"level", captured(atlas, height, {0, row, 200, 50})},
                     {"title", captured(atlas, height, {204, row, 650, 30})}});
        if (rival && mm.edge == i) {
            const std::string icon = mm.first ? "icon_megasel_intro" : "icon_megasel_outro";
            render_.afp(selectFolder, icon, "loop", elapsed, true, {x - 97, i == mm.focus ? 643.f : 651.f, 194, 194});
            render_.afp(selectFolder, icon + "_s", "loop", elapsed, true, {55, y - 35, 970, 70});
        }
    }
    render_.afp(selectFolder, "fuda_start_mega", "0", age - duration, true, {54, 1193, 972, 95.4f});
}

void Cabinet::drawMegamixResult(double elapsed) {
    auto& mm = *megamix_;
    const auto& set = *mm.stage.megamix;
    const auto& result = *result_.megamix;
    const auto card = playerCard();
    constexpr auto atlas = "runtime/megamix-results";
    constexpr int height = 1000;
    if (!mm.labelsReady) {
        render_.captureImage(atlas, 1000, height, [&] {
            for (int i = 0; i < 12; ++i) {
                const auto& track = set.picks[result.order[i]].selection;
                const auto& score = result.rounds[i];
                const float y = i * 70.f;
                drawHorizontalLevel(render_, track, {0, y, 200, 50}, .75f);
                render_.text(track.title + " / " + track.artist, 202, y + 21, 21, White, TextAlign::Left, 700,
                             TextFont::MaruGothicW4);
                render_.text(std::to_string(i + 1), 930, y + 29, 30, White, TextAlign::Center, 50, TextFont::Display);
                for (int s = 0; s < 2; ++s) {
                    char number[12];
                    std::snprintf(number, sizeof(number), "%08d", s ? score.cpu : score.you);
                    render_.text(number, 280 + s * 170, y + 51, 21, White, TextAlign::Center, 156, TextFont::Display);
                }
            }
            render_.text(card.name, 200, 900, 43, White, TextAlign::Center, 396, TextFont::Display);
            render_.text("CPU", 620, 900, 43, White, TextAlign::Center, 396, TextFont::Display);
            drawForceWidget(render_, {830, 852, 166, 70}, card.force);
            if (sessionBlocks_) {
                render_.text("メガミックスバトルボーナス", 0, 956, 14, White, TextAlign::Left, 300,
                             TextFont::MaruGothicW4);
                render_.text(std::to_string(sessionBlocks_), 380, 958, 18, White, TextAlign::Right, 70,
                             TextFont::Display);
            }
        });
        mm.labelsReady = true;
    }
    render_.afp(resultFolder, "result_all_megamix", "0", 0);
    for (int side = 0; side < 2; ++side) {
        const int stars = result.stars[side], other = result.stars[1 - side];
        const auto victory = stars > other ? "tex_win_mres" : stars < other ? "tex_lose_mmres" : "tex_draw_mmres";
        const auto color = side ? "color_bg_red_mres.png" : "color_bg_blue_mres.png";
        const Bindings player{{"victory", "megamix/result/" + std::string(victory) + ".png"},
                              {"color", "megamix/result/" + std::string(color)},
                              {"name", captured(atlas, height, {side * 420.f, 852, 400, 60})},
                              {"force", side ? ImageBinding{} : captured(atlas, height, {830, 852, 166, 70})},
                              {"skill", ""},
                              {"crew", side ? "megamix/psd_crew_cpu.png" : crewInfo(card.crew).preview},
                              {"apica", side ? "subscreen/cards/ap_07_0001.png" : card.appealImage}};
        render_.afp(resultFolder, side ? "player_right" : "player_left", "0", 0, false, {side * 540.f, -38, 540, 550},
                    player);
    }
    for (int s = 0; s < 2; ++s) {
        const int stars = result.stars[s];
        const auto digit = [](int d) { return "megamix/hud/num_mmpoint_" + std::to_string(d) + ".png"; };
        render_.afp(resultFolder, "num_star_all", "0", 0, false, {360.35f + 232 * s, 364.68f, 127.3f, 128.64f},
                    {{"digit_0", digit(stars % 10)}, {"digit_1", stars >= 10 ? digit(stars / 10) : ""}});
    }
    for (int i = 0; i < 12; ++i) {
        const auto& track = set.picks[result.order[i]].selection;
        const auto& row = result.rounds[i];
        const float y = i * 70.f;
        const auto gear = [](int level) {
            return level ? "megamix/result/icon_ex_lv" + std::to_string(level) + "_mres.png" : std::string{};
        };
        Bindings info{{"jacket", track.asset(track.jacket)},
                      {"level", captured(atlas, height, {0, y, 200, 50})},
                      {"title", captured(atlas, height, {202, y, 700, 24})},
                      {"turn", captured(atlas, height, {905, y, 50, 34})},
                      {"you_score", captured(atlas, height, {202, y + 31, 156, 25})},
                      {"rival_score", captured(atlas, height, {372, y + 31, 156, 25})},
                      {"exceed_left", gear(row.gear)},
                      {"exceed_right", gear(row.cpuGear)}};
        for (int s = 0; s < 2; ++s) {
            const int points = s ? row.theirs : row.yours;
            const std::string prefix = s ? "star_right_" : "star_left_";
            const std::string digits =
                points ? "result_original/num_score_gold_" : "result_original/num_score_silver_";
            info[prefix + "0"] = digits + std::to_string(points) + ".png";
            info[prefix + "1"] = digits + "0.png";
        }
        const int frame = std::clamp(269 + (row.you - row.cpu) / 3000, 0, 538); // 1803be707
        render_.afp(resultFolder, "fuda_turn", "0", frame * 1000. / 120 + .01, false, {42, 540 + i * 94.f, 996, 90},
                    info);
    }
    if (sessionBlocks_) {
        const float x = 325.f + std::clamp((60.f - float(std::floor(elapsed * .12))) * 11, 5.f, 1080.f);
        render_.afp(resultFolder, "bonus_fuda", "0", 0, false, {x, 1692, 430, 30},
                    {{"text", captured(atlas, height, {0, 940, 300, 20})},
                     {"amount", captured(atlas, height, {310, 940, 70, 20})}});
    }
    footer(true);
    render_.afp(resultFolder, "operation_result", "operation_03", elapsed, false, {0, 1794, 1000, 70});
}

} // namespace sdvx
