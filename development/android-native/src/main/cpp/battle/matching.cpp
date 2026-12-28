#include "cabinet/cabinet.h"
#include "graphics/widgets.h"

#include <SDL3/SDL.h>
#include <cmath>

namespace sdvx {
namespace {
// Both modes use the same original payment, room code and search movies.
constexpr std::string_view matchFolder = "megamix/match";
constexpr Rect screen{0, 0, Width, Height};

} // namespace

void Cabinet::chooseBattleFormat(bool second, bool rotary) {
    auto& m = battleMatch_;
    const double ready = render_.afpDuration(matchFolder, "page_arena", "in")
                       + (rotary ? render_.afpDuration(matchFolder, "cursor_02", "in") : 0.);
    if (m.phase != BattleMatch::Phase::Format || now_ - m.since < ready ||
        (second && lightStart()) || (rotary && m.second == second)) return;
    m.second = second;
    if (rotary) {
        m.cursorAt = now_;
        play("menu/audio/cursor/se_04_cursor001_modeselect.wav", 1);
    } else confirmBattleMatch();
}

void Cabinet::setMatchPhase(BattleMatch::Phase phase) {
    using enum BattleMatch::Phase;
    auto& m = battleMatch_;
    m.phase = phase;
    m.since = now_;
    switch (phase) {
    case Format:
        m.deadline = std::min(modeStarted_ + ModeTime, now_ + 20000);
        render_.queueAfp("megamix/match", "matching_mode_all", "in");
        render_.queueAfp("megamix/match", "tenkey", "in");
        if (arenaMode()) {
            render_.queueAfp("arena/match", "window_mode_sel", "in");
            render_.queueAfp("arena/match", "window_mode_voting", "in_vote");
        }
        play(EntryOpenHigh, 1);
        break;
    case Decide:
        m.cursorY = m.second ? 775 : 652;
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
        m.deadline = now_ + (megamix_ && m.second ? 45000 : 90000);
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
        [[fallthrough]];
    case Vote:
        audio_.startEffectLoop("megamix/match/sound/lottery-loop.wav", .56234133f);
        break;
    case Reveal: case Rule:
        audio_.stopEffectLoop();
        play("megamix/match/sound/lottery-flame.wav", twoDxGain(63));
        play("megamix/match/sound/lottery-success.wav", twoDxGain(63));
        break;
    case Close: case CloseRule: break;
    }
}

void Cabinet::toggleMatchPad() {
    auto& m = battleMatch_;
    if (m.phase == BattleMatch::Phase::Search) {
        openSettings();
    } else if (m.phase == BattleMatch::Phase::RoomCode) {
        m.pad = !m.pad;
        m.padAt = now_;
        resetInput();
    }
}

void Cabinet::matchDigit(int digit) {
    auto& m = battleMatch_;
    if (m.phase != BattleMatch::Phase::RoomCode || m.fullAt >= 0 || now_ >= m.deadline ||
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

void Cabinet::confirmBattleMatch(bool timeout) {
    using enum BattleMatch::Phase;
    const auto& m = battleMatch_;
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
        if (age > 1500) setMatchPhase(arenaMode() ? Vote : Draw);
        break;
    default: break;
    }
}

void Cabinet::updateBattleMatch() {
    using enum BattleMatch::Phase;
    auto& m = battleMatch_;
    const double age = now_ - m.since;
    switch (m.phase) {
    case Format: {
        if (now_ >= m.deadline) { confirmBattleMatch(true); return; }
        // 1800ca74f advances the cursor in integer pixels at 120 Hz.
        const int target = m.second ? 775 : 652;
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
        if (m.fullAt >= 0 ? now_ - m.fullAt > 3000 : now_ >= m.deadline) confirmBattleMatch(true);
        break;
    case CloseCode:
        if (age >= render_.afpDuration("entry_checkin", "win_paseli_gray", "out")) setMatchPhase(Search);
        break;
    case Search:
        if (now_ >= m.deadline) confirmBattleMatch(true);
        break;
    case Fill:
        if (age > 1000) setMatchPhase(Paired);
        break;
    case Paired:
        if (age > 3000) confirmBattleMatch(true);
        break;
    case Vote:
        if (age > 1000) setMatchPhase(Rule);
        break;
    case Rule:
        if (age > 3000) setMatchPhase(CloseRule);
        break;
    case CloseRule:
        if (age >= render_.afpDuration("arena/match", "window_mode_voting", "out_result"))
            go(Page::Songs, true);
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

// The AFP layer owns its geometry. Only the rectangular source in our
// offscreen framebuffer is upside down.
ImageBinding Cabinet::captured(const char* path, int height, Rect rect) {
    return {path, {rect.x, height - rect.y, rect.w, -rect.h}, {0, 0, rect.w, rect.h}};
}

PlayerCard cpuCard(int seat) {
    return {"PLAYER" + std::to_string(seat + 1), "subscreen/cards/ap_07_0001.png"};
}

void Cabinet::drawBattleProfile(int seat, float y) {
    if (seat == 0) {
        drawProfile({0,y,960,360}, false);
        return;
    }
    render_.afp("result_profile", "nameplate", "0", 0, false, {0,y,960,360},
                {{"nameplate_background", boardBases_.front().image}, {"nameplate_frame", ""}, {"stamp_canvas", ""}});
    drawProfileCard(render_, {30,y+30,300,300}, cpuCard(seat), true);
}

void Cabinet::drawBattleFormat() {
    using Phase = BattleMatch::Phase;
    auto& m = battleMatch_;
    const auto age = now_ - m.since;
    const auto intro = render_.afpDuration(matchFolder, "page_arena", "in");
    const bool entering = m.phase == Phase::Format && age < intro;
    const bool leaving = m.phase == Phase::LeaveFormat;
    drawRoomArt();
    render_.afp(matchFolder, "paseli_credit", "page_change_end", 0);
    constexpr auto labels = "runtime/battle-format";
    if (!m.labelsReady) {
        render_.captureImage(labels, 700, 108, [&] {
            for (int row = 0; row < 2; ++row) {
                const auto first = arenaMode()
                    ? row ? "全員が同じ難易度で EX スコアを競います。" : "対戦相手の曲は難易度を選択できます。"
                    : row ? "同じ店舗のプレーヤーと自分の選択した難易度で" : "全国のプレーヤーと自分の選択した難易度で";
                const auto second = !arenaMode() ? "『メガミックスバトル』を1試合プレーすることができます。"
                    : row && lightStart() ? "STANDARD START 専用" : "CPU 3人とオフラインで対戦します。";
                const auto width = arenaMode() ? 510.f : 690.f;
                render_.text(first, width / 2 + 5, row * 54 + 21, 20, White, TextAlign::Center, width,
                             TextFont::MaruGothicW4, 5, {0,0,0,1});
                render_.text(second, width / 2 + 5, row * 54 + 49, 20, White, TextAlign::Center, width,
                             TextFont::MaruGothicW4, 5, {0,0,0,1});
                if (arenaMode() && (!row || !lightStart()))
                    render_.image("arena/match/fuda_mode_vote.png", {525, row * 54.f + 17, 164, 36});
            }
        });
        m.labelsReady = true;
    }
    ImageBinding second{arenaMode() ? "arena/match/text_match_ult.png" : "megamix/match/text_match_local.png"};
    if (arenaMode() && lightStart()) second.tint = {.45f, .45f, .45f, 1};
    render_.afp(matchFolder, "page_arena", leaving ? "out" : entering ? "in" : "in_end", age, false, screen,
                {{"title_1", "megamix/match/text_match_online.png"}, {"title_2", second},
                 {"text_1", captured(labels, 108, {0,0,700,54})}, {"text_2", captured(labels, 108, {0,54,700,54})}});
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

void Cabinet::drawBattleMatch() {
    using Phase = BattleMatch::Phase;
    auto& m = battleMatch_;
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
                if (arenaMode()) {
                    line("ルームIDを入力できます。", 843);
                    line("オフライン対戦のため、入力内容は送信されません。", 877);
                    line("※STARTボタンでルームIDを入力せずに進みます", 1100);
                } else {
                    line("テンキーでルームIDを指定すると、", 843);
                    line("同じルームIDを入力した人同士でマッチングできます。", 877);
                    line("※このままSTARTボタンを押すと通常のオンラインマッチに移行します", 1100);
                }
            } else line("ルームIDを設定しました！", 862);
            for (int i = 0; i < 6; ++i) {
                const char digit = i < int(m.digits.size()) ? m.digits[i] : '_';
                render_.text({&digit,1}, x+540+(i-2.5f)*86, y+994, 64, White, TextAlign::Center, 64, TextFont::Display);
            }
        }
        if (wide) render_.popClip();
    } else {
        const auto cards = arenaMode() ? "runtime/arena-match" : "runtime/megamix-match";
        const int seats = arenaMode() ? 4 : 2;
        if (!m.labelsReady) {
            render_.captureImage(cards, 960, 360 * seats, [&] {
                for (int seat = 0; seat < seats; ++seat) drawBattleProfile(seat, 360.f * seat);
            });
            m.labelsReady = true;
        }
        const auto intro = render_.afpDuration("matching", "big_2_ready", "in");
        for (int i = m.joinedAt < 0 ? 0 : seats - 1; i >= 0; --i) {
            const auto at = now_ - (i ? m.joinedAt : m.searchAt);
            render_.afp("matching", "big_2_ready", at < intro ? "in" : "in_end", at, false, {0,1013.f-307*i,1080,500},
                        {{"nameplate", captured(cards, 360 * seats, {0,360.f*i,960,360})}, {"level", ""}});
        }
    }
    if (!wide && !lanePreview_) footer();
    if (arenaMode()) {
        drawArenaVote(age);
        return;
    }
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
} // namespace sdvx
