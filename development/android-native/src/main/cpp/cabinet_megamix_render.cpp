#include "cabinet.h"
#include "cabinet_crew_catalog.h"

#include <algorithm>
#include <cstdio>

namespace sdvx {
namespace {
constexpr std::string_view matchFolder = "megamix/match";
constexpr std::string_view selectFolder = "megamix/select";
constexpr std::string_view resultFolder = "megamix/result";
constexpr Rect screen{0, 0, Width, Height};

// The AFP layer owns its geometry. Only the rectangular source in our
// offscreen framebuffer is upside down.
ImageBinding bound(const char* path, int height, Rect rect) {
    return {path, {rect.x, height - rect.y, rect.w, -rect.h}, {0, 0, rect.w, rect.h}};
}
}

void Cabinet::drawMegamixFormat() {
    using Phase = MegamixMatch::Phase;
    auto& m = megamix_->match;
    const auto age = now_ - m.since;
    const auto intro = render_.afpDuration(matchFolder, "page_arena", "in");
    const bool entering = m.phase == Phase::Format && age < intro;
    const bool leaving = m.phase == Phase::LeaveFormat;
    drawRoomArt();
    render_.afp(matchFolder, "paseli_credit", "page_change_end", 0);
    constexpr auto labels = "runtime/megamix-format";
    if (!m.labelsReady) {
        render_.captureImage(labels, 700, 108, [&] {
            for (int row = 0; row < 2; ++row) {
                const auto line = row ? "同じ店舗のプレーヤーと自分の選択した難易度で"
                                      : "全国のプレーヤーと自分の選択した難易度で";
                render_.text(line, 350, row * 54 + 21, 20, White, TextAlign::Center, 690,
                             TextFont::MaruGothicW4, 5, {0,0,0,1});
                render_.text("『メガミックスバトル』を1試合プレーすることができます。", 350, row * 54 + 49,
                             20, White, TextAlign::Center, 690, TextFont::MaruGothicW4, 5, {0,0,0,1});
            }
        });
        m.labelsReady = true;
    }
    render_.afp(matchFolder, "page_arena", leaving ? "out" : entering ? "in" : "in_end", age, false, screen,
                {{"title_1", "megamix/match/text_match_online.png"}, {"title_2", "megamix/match/text_match_local.png"},
                 {"text_1", bound(labels, 108, {0,0,700,54})}, {"text_2", bound(labels, 108, {0,54,700,54})}});
    if (!entering && !leaving) {
        render_.afp(matchFolder, "matching", "off", 0, false, {150,685.5f,17.7f,117});
        const auto open = render_.afpDuration(matchFolder, "cursor_02", "in");
        const bool decided = m.phase == Phase::Decide;
        const auto cursorAge = decided ? age : age - intro;
        const bool loop = !decided && cursorAge >= open;
        render_.afp(matchFolder, "cursor_02", decided ? "decide_1" : loop ? "loop" : "in",
                    loop ? cursorAge - open : cursorAge, loop, {67, float(m.cursorY), 946, 184});
    }
    footer();
    ap("payment", "operation_mode_credit", "operation_02", 0, 1792, 0);
    header("titletext_modesel");
}

void Cabinet::drawMegamixMatch() {
    using Phase = MegamixMatch::Phase;
    auto& m = megamix_->match;
    const double age = now_ - m.since;
    const bool code = m.phase == Phase::RoomCode || m.phase == Phase::CloseCode;
    const bool wide = landscape();
    if (wide) {
        render_.afp("crew_selector/background", "bg", "0", now_ - roomStarted_, true, CrewPanel);
        render_.afp("subscreen", "common_frame", "0", 0, false, CrewPanel, {{"tenkey_mini_4b57c137ff", ""}});
        render_.afp("subscreen", "tab_option", "idle", 0, false, {131,23,250,90});
        render_.afp(matchFolder, "tenkey_mini", "press", 0, false, {10,7,106,106});
        static const auto digits = [] {
            Bindings keys{{"blank", ""}, {"digit_00", "megamix/match/tenkey_num_00.png"}};
            for (int d = 0; d < 10; ++d) {
                const auto num = std::to_string(d);
                keys.emplace("digit_" + num, "megamix/match/tenkey_num_" + num + ".png");
            }
            return keys;
        }();
        const bool closing = m.phase == Phase::CloseCode;
        const auto open = render_.afpDuration(matchFolder, "tenkey", "in");
        render_.afp(matchFolder, "tenkey", closing ? "out" : now_ - m.padAt < open ? "in" : "in_end",
                    closing ? age : now_ - m.padAt, false, CrewPanel, digits);
        if (!closing && now_ - m.padAt >= open && finger_ && m.fullAt < 0) {
            const auto d = m.pressedDigit;
            if (d == -1) {
                render_.afp(matchFolder, "key_tenkey_delete", "press", 0, false, {184.5f,892,198,94});
            } else if (d >= 0) {
                const auto key = d == 0 ? 9 : (2 - (d - 1) / 3) * 3 + (d - 1) % 3;
                render_.afp(matchFolder, "key_tenkey_num", "press", 0, false,
                            {84.f+102*(key%3),493+97.5f*(key/3),96,94}, {{"digit",digits.at("digit_" + std::to_string(d))}});
            }
        }
    } else {
        const auto open = render_.afpDuration(matchFolder, "matching_mode_all", "in");
        const double scene = now_ - entered_;
        art("bg_iseki", screen);
        navigator_.draw(CrewScene::Matching);
        render_.afp(matchFolder, "matching_mode_all", scene < open ? "in" : "in_end", scene, false, screen,
                    m.phase == Phase::Search ? Bindings{} : Bindings{{"skip", ""}});
    }
    if (code) {
        // In landscape the phone shows the main-screen prompt beside the
        // original keypad, so the six positions stay visible while typing.
        const float x = wide ? 700.f : 0.f, y = wide ? -420.f : 0.f;
        const auto open = render_.afpDuration("entry_checkin", "win_paseli_gray", "in");
        const bool closing = m.phase == Phase::CloseCode;
        if (wide) render_.pushClip({x, y+735, 1080, 450});
        render_.afp("entry_checkin", "win_paseli_gray", closing ? "out" : age < open ? "in" : "in_end",
                    age, false, {x, y, 1080, 1920});
        if (!closing && age >= open) {
            const auto line = [&](std::string_view text, float baseline) {
                render_.text(text, x+540, y+baseline, 22, White, TextAlign::Center, 960, TextFont::MaruGothicW4);
            };
            if (m.fullAt < 0) {
                line("テンキーでルームIDを指定すると、", 843);
                line("同じルームIDを入力した人同士でマッチングできます。", 877);
                line("※このままSTARTボタンを押すと通常のオンラインマッチに移行します", 1100);
            } else line("ルームIDを設定しました！", 862);
            for (int i = 0; i < 6; ++i) {
                const char digit = i < int(m.digits.size()) ? m.digits[i] : '_';
                render_.text({&digit,1}, x+540+(i-2.5f)*86, y+994, 64, White, TextAlign::Center, 64, TextFont::Display);
            }
        }
        if (wide) render_.popClip();
    } else {
        constexpr auto cards = "runtime/megamix-match";
        if (!m.labelsReady) {
            render_.captureImage(cards, 960, 720, [&] {
                drawProfile({0,0,960,360}, false);
                render_.afp("result_profile", "nameplate", "0", 0, false, {0,360,960,360},
                            {{"nameplate_background", boardBases_.front().image}, {"nameplate_frame", ""}, {"stamp_canvas", ""}});
                drawProfileCard(render_, {30,390,300,300}, {"PLAYER2","subscreen/cards/ap_07_0001.png"}, true);
            });
            m.labelsReady = true;
        }
        const auto intro = render_.afpDuration("matching", "big_2_ready", "in");
        for (int i = m.joinedAt < 0 ? 0 : 1; i >= 0; --i) {
            const auto at = now_ - (i ? m.joinedAt : m.searchAt);
            render_.afp("matching", "big_2_ready", at < intro ? "in" : "in_end", at, false, {0,1013.f-307*i,1080,500},
                        {{"nameplate", bound(cards, 720, {0,360.f*i,960,360})}, {"level", ""}});
        }
    }
    if (!wide && !lanePreview_) footer();
    constexpr auto window = "window_mode_voting";
    if (m.phase == Phase::Draw) {
        const auto intro = render_.afpDuration(matchFolder, window, "in_draw");
        render_.afp(matchFolder, window, age < intro ? "in_draw" : "draw", age < intro ? age : age-intro, age >= intro);
    } else if (m.phase == Phase::Reveal || m.phase == Phase::Close) {
        const Bindings result{{"text", megamix_->first ? "megamix/match/text_senkou_mat.png"
                                                      : "megamix/match/text_koukou_mat.png"}};
        if (m.phase == Phase::Reveal) {
            const auto intro = render_.afpDuration(matchFolder, "page_draw_result", "in");
            render_.afp(matchFolder, window, "in_end", 0);
            render_.afp(matchFolder, "page_draw_result", age < intro ? "in" : "in_end", age, false,
                        {0,460,1080,1000}, result);
        } else render_.afp(matchFolder, window, "out_result", age, false, screen, result);
    }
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
                    {{"level", bound(atlas, height, {0, row, 200, 50})},
                     {"title", bound(atlas, height, {204, row, 650, 30})}});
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
                              {"name", bound(atlas, height, {side * 420.f, 852, 400, 60})},
                              {"force", side ? ImageBinding{} : bound(atlas, height, {830, 852, 166, 70})},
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
                      {"level", bound(atlas, height, {0, y, 200, 50})},
                      {"title", bound(atlas, height, {202, y, 700, 24})},
                      {"turn", bound(atlas, height, {905, y, 50, 34})},
                      {"you_score", bound(atlas, height, {202, y + 31, 156, 25})},
                      {"rival_score", bound(atlas, height, {372, y + 31, 156, 25})},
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
                    {{"text", bound(atlas, height, {0, 940, 300, 20})},
                     {"amount", bound(atlas, height, {310, 940, 70, 20})}});
    }
    footer(true);
    render_.afp(resultFolder, "operation_result", "operation_03", elapsed, false, {0, 1794, 1000, 70});
}
} // namespace sdvx
