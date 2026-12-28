#include "cabinet/cabinet.h"
#include "cabinet/views/layout.h"
#include "cabinet/common.h"

#include <RmlUi/Core.h>
#include <SDL3/SDL_stdinc.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace sdvx {

using namespace view_detail;

using cabinet_detail::wrap;

namespace {
constexpr const char* EntryNotices[] = {
#include "generated/entry_notice_2026101300.inc"
};
constexpr Color Glass{.035f, .065f, .059f, .86f};
constexpr Color Green{.69f, .89f, .30f, 1};
constexpr Color Cyan{.34f, .89f, .93f, 1};
constexpr Color ReceiptText{.878f, .878f, .878f, 1};
constexpr Color ReceiptAmount{0, .81f, .13f, 1};
constexpr std::array<int, 8> ModeTexts{5, 6, 7, 1, 2, 4, 8, 10};
constexpr int ModePriceWidth = 240, ModePriceHeight = 48;
Color uiColor(const Rml::Element& element, const char* attribute, Color fallback = White) {
    if (const auto* value = element.GetAttribute(attribute)) {
        const auto rgba = value->Get<std::string>();
        std::sscanf(rgba.c_str(), "%f %f %f %f", &fallback.r, &fallback.g, &fallback.b, &fallback.a);
    }
    return fallback;
}
} // namespace

void Cabinet::useField(Rml::Element& element) {
    if (element.IsClassSet("original-text")) uiLayers_.push_back(&element);
    else pendingFields_.push_back(&element);
}

void Cabinet::setUiText(Rml::Element& element, std::string_view value) {
    if (!element.GetNumChildren()) {
        element.AppendChild(document_->CreateTextNode(std::string(value)));
        uiDirty_ = true;
        return;
    }
    auto& text = static_cast<Rml::ElementText&>(*element.GetChild(0));
    if (text.GetText() != value) {
        text.SetText(std::string(value));
        uiDirty_ = true;
    }
}

void Cabinet::field(const char* id, std::string_view value) {
    if (!document_) return;
    auto& element = *document_->GetElementById(id);
    setUiText(element, value);
    useField(element);
}

void Cabinet::rowField(const char* id, int row, int column, std::string_view value) {
    if (!document_) return;
    auto& element = *document_->GetElementById(id)->GetChild(row)->GetChild(column);
    setUiText(element, value);
    useField(element);
}

void Cabinet::art(std::string_view name, Rect bounds) {
    render_.image("menu/art/" + std::string(name) + ".png", bounds);
}

void Cabinet::ap(std::string_view folder, std::string_view animation, std::string_view clip,
                 float x, float y, double ms, bool loop, const Bindings& bindings) {
    const auto size = render_.afpSize(folder, animation, clip);
    if (size.x > 0 && size.y > 0)
        render_.afp(folder, animation, clip, ms, loop, {x, y, size.x, size.y}, bindings);
}

void Cabinet::draw(double nowMs) {
    if (startup_) {
        drawStartup(startup_->started < 0 ? 0 : nowMs - startup_->started);
        return;
    }
    if (lanePreview_) {
        const double elapsed = nowMs - coveredAt_;
        if (settingsReturn_ == Page::Songs) drawSongs(elapsed);
        else if (settingsReturn_ == Page::Matching) drawMatching(elapsed);
        else if (settingsReturn_ == Page::Matchmake) drawBattleMatch();
        else drawRoom(nowMs - roomStarted_);
        flushLabels();
        const double opening = render_.afpDuration("selection_ui", "lane_preview", "in");
        render_.afp("selection_ui", "lane_preview", lanePreview_->timeMs < opening ? "in" : "in_end",
                    lanePreview_->timeMs);
        lanePreview_->draw(render_, nowMs, options_, held_);
        footer();
        flushLabels();
        return;
    }
    // NEXT AREA replaces the full canvas with opaque bg_iseki during its
    // entrance and hold. Keep drawing the destination under the exit AFP.
    if (transition_ && transition_->kind == TransitionKind::NextArea
        && transition_->phase != TransitionPhase::Opening) {
        drawTransition(*transition_, nowMs - transition_->started);
        return;
    }
    drawScene(std::max(0., nowMs - entered_));
    if (messageUntil_ > nowMs && page_ != Page::Stage) {
        flushLabels();
        render_.afp("session_dialog", "win_connect", "in_end", 0);
        field("notice", message_);
    }
    flushLabels();
    if (achievementPopupAt_ >= 0 && landscape()) {
        const double elapsed = nowMs - achievementPopupAt_;
        const double intro = render_.afpDuration("subscreen", "win_sbm_common_small", "in");
        render_.afp("subscreen", "win_sbm_common_small", elapsed < intro ? "in" : "in_end", elapsed, false, CrewPanel);
        if (elapsed >= intro) {
            field("achievement-heading", "ACHIEVEMENTを達成しました");
            field("achievement-message", achievementRewardText_);
            flushLabels();
        }
    }
    if (transition_) drawTransition(*transition_, nowMs - transition_->started);
}

void Cabinet::drawStartup(double elapsed) {
    // Match the white flash, red field, logo fade and e-amusement dissolve in the arcade recording.
    const auto fade = [elapsed](double from, double to) {
        return static_cast<float>(std::clamp((elapsed - from) / (to - from), 0., 1.));
    };
    if (elapsed < 2325) {
        render_.image(StartupWarning, Screen);
        render_.rect(Screen, {1, 1, 1, fade(1980, 2325)});
    } else {
        constexpr Color KonamiRed{182 / 255.f, 0, 20 / 255.f};
        render_.rect(Screen, KonamiRed);
        render_.image(StartupKonami, Screen, {1, 1, 1, fade(2900, 3200) * (1 - fade(5350, 5550))});
        if (elapsed < 2650) render_.rect(Screen, {1, 1, 1, 1 - fade(2325, 2650)});
        if (elapsed >= 5770) render_.image(StartupAmusement, Screen, {1, 1, 1, fade(5770, 6145)});
    }
    constexpr Color credit{.58f, .66f, .52f};
    render_.text("EXTRA PASELI: 0", 61, 1893, 22, credit);
    render_.text("CREDIT: 0", 990, 1893, 22, credit, TextAlign::Right);
}

void Cabinet::flushLabels() {
    if (pendingFields_.empty() && uiLayers_.empty()) return;
    const bool hasOverlay = !pendingFields_.empty();
    // Flush at the existing AFP layer boundaries. Keep DOM nodes and the cached
    // overlay when the same fields are drawn again with the same values.
    if (!pendingFields_.empty() && visibleFields_ != pendingFields_) {
        for (auto* field : visibleFields_) field->SetClass("shown", false);
        for (auto* field : pendingFields_) field->SetClass("shown", true);
        visibleFields_.swap(pendingFields_);
        uiDirty_ = true;
    }
    pendingFields_.clear();
    if (hasOverlay) render_.drawUi(uiDirty_);
    drawUiLayers(!hasOverlay || !uiDirty_);
    uiDirty_ = false;
}

void Cabinet::drawUiLayers(bool updateLayout) {
    if (uiLayers_.empty()) return;
    if (updateLayout) document_->GetContext()->Update();
    for (auto* element : uiLayers_) drawUiElement(*element);
    uiLayers_.clear();
}

void Cabinet::uiImage(Rml::Element& element, std::string_view path) {
    element.SetAttribute("data-image", std::string(path));
}

void Cabinet::uiLayer(const char* id, std::string_view path) {
    if (!document_) return;
    auto& element = *document_->GetElementById(id);
    if (!path.empty()) uiImage(element, path);
    useField(element);
}

void Cabinet::drawUiElement(Rml::Element& element, float x, float y, float scale) {
    // RmlUi provides the unrounded layout. Draw these layers into the same
    // framebuffer as AFP to retain the original filtering and blend order.
    const auto local = uiBounds(element);
    const Rect bounds{x + local.x * scale, y + local.y * scale, local.w * scale, local.h * scale};
    if (const auto* polygon = element.GetAttribute("data-polygon")) {
        std::istringstream coordinates(polygon->Get<std::string>());
        std::vector<Vec2> points;
        for (float px, py; coordinates >> px >> py;)
            points.push_back({bounds.x + px * scale, bounds.y + py * scale});
        render_.polygon(points, uiColor(element, "data-color"));
        return;
    }
    if (const auto* image = element.GetAttribute("data-image")) {
        const auto path = image->Get<std::string>();
        if (!path.empty() && bounds.w > 0 && bounds.h > 0)
            render_.image(path, bounds, uiColor(element, "data-color"));
        return;
    }
    if (element.GetTagName() == "img") {
        render_.image(element.GetAttribute<std::string>("src", "").substr(3), bounds);
        return;
    }
    if (element.HasAttribute("data-background")) {
        const auto fill = element.IsClassSet("meter") ? Cyan : element.IsClassSet("highlight") ? Green : Glass;
        render_.rect(bounds, uiColor(element, "data-color", fill));
        return;
    }
    if (const auto* baseline = element.GetAttribute("data-baseline")) {
        const auto& style = element.GetComputedValues();
        const auto align = style.text_align() == Rml::Style::TextAlign::Center ? TextAlign::Center
            : style.text_align() == Rml::Style::TextAlign::Right ? TextAlign::Right : TextAlign::Left;
        const float textX = x + (local.x + (align == TextAlign::Center ? local.w * .5f : align == TextAlign::Right ? local.w : 0)) * scale;
        const float textY = y + (local.y + baseline->Get<float>()) * scale;
        auto font = TextFont::Body;
        const auto family = style.font_family();
        for (const auto candidate : {TextFont::Display, TextFont::MaruGothicW4, TextFont::Digital, TextFont::MaruGothicW4Fixed})
            if (SDL_strcasecmp(family.c_str(), Render::fontFamily(candidate)) == 0) { font = candidate; break; }
        const auto c = style.color();
        const Color color = element.IsClassSet("binding-prompt") ? Green
            : element.IsClassSet("bpm") ? Cyan
            : element.IsClassSet("receipt-text") ? ReceiptText
            : element.IsClassSet("receipt-amount") ? ReceiptAmount
            : Color{c.red / 255.f, c.green / 255.f, c.blue / 255.f, c.alpha / 255.f};
        const auto& value = static_cast<const Rml::ElementText&>(*element.GetChild(0)).GetText();
        const float stretch = element.GetAttribute<float>("data-scale-x", 1);
        if (stretch != 1) render_.pushTransform({stretch, 0, -textX * (stretch - 1), 0, 1, 0});
        const int outline = element.GetAttribute<int>("data-outline", 0);
        render_.text(value, textX, textY, style.font_size() * scale, uiColor(element, "data-color", color), align,
                     element.HasAttribute("data-unlimited") ? 0.f : bounds.w, font, outline,
                     uiColor(element, "data-outline-color", {0, 0, 0, 1}));
        if (stretch != 1) render_.popTransform();
        return;
    }
    const bool clip = element.GetComputedValues().overflow_x() == Rml::Style::Overflow::Hidden;
    if (clip) render_.pushClip(bounds);
    for (int i = 0; i < element.GetNumChildren(); ++i) drawUiElement(*element.GetChild(i), x, y, scale);
    if (clip) render_.popClip();
}

void Cabinet::drawScene(double elapsed) {
    switch (page_) {
    case Page::Title:
        render_.afp("title_original", "title", "in", elapsed, true);
        field("title-credit", "CREDIT: " + std::to_string(credits_));
        break;
    case Page::Pin: drawPin(elapsed); break;
    case Page::Room: drawRoom(now_ - roomStarted_); break;
    case Page::Generator: case Page::Valkyrie: drawGenerator(elapsed); break;
    case Page::Crew: drawCrew(elapsed); break;
    case Page::Caution: {
        art("bg_iseki", Screen);
        const double closing = render_.afpDuration("shutter_nabla", "shutter_default", "in");
        const bool covered = elapsed >= closing;
        // Keep the logo and center plates underneath the caution AFP so that
        // its last frames reveal the same shutter that opens onto the wheel.
        render_.afp("shutter_nabla", "shutter_default", covered ? "loop" : "in",
                    covered ? elapsed - closing : elapsed, covered);
        render_.afp("caution_original", "caution", "0", elapsed);
        if (sessionPaidWithPaseli_)
            field("caution-paseli", "PASELI: " + std::to_string(paseli_));
        field("caution-credit", "CREDIT: " + std::to_string(credits_));
        break;
    }
    case Page::Mode: drawMode(elapsed); break;
    case Page::Skill: drawSkill(elapsed); break;
    case Page::Credit: drawCredit(elapsed); break;
    case Page::BattleFormat: drawBattleFormat(); break;
    case Page::Matchmake: drawBattleMatch(); break;
    case Page::Songs: drawSongs(elapsed); break;
    case Page::ArenaLevel: drawArenaLevel(elapsed); break;
    case Page::Matching: drawMatching(elapsed); break;
    case Page::Result:
        drawResult(elapsed);
        if (elapsed < resultShineDuration_ && !characterView_ && !(held_[FXL] && held_[FXR]))
            render_.afp("result_grade", resultShine_, resultShineClip(), elapsed, false, Screen);
        if (blasterUnlock_ && blasterUnlock_->opened >= 0) drawBlasterUnlock();
        break;
    case Page::Summary:
        if (megamix_) drawMegamixResult(elapsed);
        else if (arena_) drawArenaBoard(elapsed);
        else drawSummary(elapsed);
        break;
    case Page::Exit: drawExit(elapsed); break;
    case Page::Saved: {
        art("bg_iseki", Screen);
        const auto duration = render_.afpDuration("session_dialog", "win_connect", "in");
        render_.afp("session_dialog", "win_connect", elapsed < duration ? "in" : "in_end", elapsed);
        if (elapsed >= duration)
            field("saved", "プレーデータを保存しました");
        break;
    }
    case Page::GameEnd: {
        const auto intro = render_.afpDuration("entry_flow", "game_over_all", "in");
        render_.afp("entry_flow", "game_over_all", elapsed < intro ? "in" : "loop",
                    elapsed < intro ? elapsed : elapsed - intro, elapsed >= intro);
        const double artwork = elapsed - 850;
        if (artwork >= 0)
            render_.afp("entry_flow", "2025nabla", artwork < 2500 ? "in" : "300", artwork);
        break;
    }
    case Page::Settings: drawSettings(elapsed); break;
    case Page::Stage: break;
    }
}

void Cabinet::header(std::string_view name) {
    ap("menu", "cmn_title", "in_end", 0, 0, 0);
    if (name == "titletext_title_generator") {
        render_.image("entry_flow/txt_generator.png", {0, HeaderTextY, 1082, 42});
        return;
    }
    const auto folder = name == "titletext_track_2nd" || name == "titletext_track_final" ||
        name == "titletext_track_ex" ? "track_header"
        : name == "titletext_title_entry" || name == "titletext_title_total_result" || name == "titletext_track_premium"
        ? "entry_flow" : "menu";
    ap(folder, name, "in_end", 0, HeaderTextY, 0);
}

void Cabinet::footer(bool result) {
    const auto page = lanePreview_ ? settingsReturn_ : premiumExit() ? Page::Songs : page_;
    const double entered = lanePreview_ ? coveredAt_ : entered_;
    const bool practice = practiceUntil_ > 0 && (page == Page::Songs || page == Page::Matching || page == Page::Result);
    double deadline = entered + songTime();
    switch (page) {
    case Page::Pin: deadline = entered_ + PinTime; break;
    case Page::Mode: case Page::Credit: deadline = modeStarted_ + ModeTime; break;
    case Page::BattleFormat: case Page::Matchmake: {
        const auto& match = battleMatch_;
        deadline = match.deadline + (match.joinedAt < 0 ? 0 : now_ - match.joinedAt);
        break;
    }
    case Page::Room: deadline = roomStarted_ + RoomTime; break;
    case Page::ArenaLevel: deadline = entered_ + ArenaLevelTime; break;
    case Page::Skill: deadline = entered_ + skillReadyMs_ + SongTime; break;
    case Page::Exit: deadline = entered_ + ContinueTime; break;
    case Page::Result: deadline = entered_ + ResultTime; break;
    case Page::Summary:
        deadline = skillTitleAt_ < 0 ? entered_ + SummaryTime + (arena_ ? arena_->boardDelay : 0.) :
            skillTitleAt_ + render_.afpDuration("skill_effects/windows", "win_skill_change", "in") + SkillTitleTime;
        break;
    default: break;
    }
    if (practice) deadline = practiceUntil_;
    const int remaining = static_cast<int>(std::ceil(std::max(0., deadline - now_) / 1000));
    const int time = practice ? remaining : std::min(99, remaining); // 18025fae5..18025faf8
    const auto digit=[](int n){return "cabinet_timer/num_time_"+std::to_string(n)+".png";};
    Bindings digits=practice ? Bindings{{"timer_1000_usr",digit(time/600%10)},{"timer_0100_usr",digit(time/60%10)},
        {"timer_0010_usr",digit(time%60/10)},{"timer_0001_usr",digit(time%10)}}
        : Bindings{{"timer_10_usr",digit(time/10%10)},{"timer_01_usr",digit(time%10)}};
    // cmn_sys/time_usr: center(540,1770), origin(540,150). The original
    // nested transforms retain the stagger, 10-degree tilt and drop shadow.
    ap("cabinet_timer",practice?"p_time":"time","loop_timer",0,1620,now_-entered,true,digits);
    field("footer-credit", "CREDIT: " + std::to_string(credits_));
    if (page != Page::Pin)
        field("footer-paseli", "PASELI: " + std::to_string(paseli_));
    if (result && arena_ && page == Page::Summary)
        render_.afp("megamix/result", "operation_result", "operation_03", 0, false, {0,1794,1000,70});
    else if (result) ap("cabinet", "operation_result", "operation_01", 0, 1785, 0);
}

void Cabinet::drawTransition(const Transition& transition, double elapsed) {
    if (transition.kind == TransitionKind::MatchingOut) return;
    const double hold = transition.holdMs;
    if (transition.kind == TransitionKind::NextArea) {
        const bool leaving = transition.phase == TransitionPhase::Opening;
        drawNextArea(leaving ? elapsed - transition.inMs - hold : elapsed, leaving);
        return;
    }
    const bool announcement = transition.kind == TransitionKind::TrackIntro;
    if (announcement && transition.phase == TransitionPhase::Opening) {
        const double phase = elapsed - transition.inMs - hold;
        const bool leaving = transition.announcementOutOffset >= 0;
        render_.afp("track_intro", trackIntroName(), leaving ? "out" : "in",
            leaving ? phase - transition.announcementOutOffset : phase);
    }
    if (transition.kind == TransitionKind::Shutter || announcement) {
        const bool closing = elapsed < transition.inMs;
        const bool closed = transition.phase == TransitionPhase::WaitingForStage || elapsed < transition.inMs + hold
            || (announcement && transition.phase == TransitionPhase::Covering);
        const auto clip = closing ? "in" : closed ? "loop" : "out";
        const double phase = closing ? elapsed : closed ? elapsed - transition.inMs : elapsed - transition.inMs - hold;
        if (!announcement || closing || closed || phase < render_.afpDuration("shutter_nabla", "shutter_default", "out"))
            render_.afp("shutter_nabla", "shutter_default", clip, phase, closed);
        return;
    }
    if (elapsed < transition.inMs) render_.afp("track_entry", "loading", "loading_in", elapsed);
    else if (elapsed < transition.inMs + hold) render_.afp("track_entry", "loading", "loading_loop", elapsed - transition.inMs, true);
    else render_.afp("track_entry", "loading", "loading_out", elapsed - transition.inMs - hold);
    ap("track_entry", sessionType_ == StartType::Premium ? "track_premium"
       : exTrack() ? "track_ex"
       : track_ == 1 ? "track_1st" : track_ == 2 ? "track_2nd" : "track_final", "loop", 405, 946, elapsed, true);
}

void Cabinet::drawStageShutter(double nowMs, bool subscreen) {
    if (subscreen) {
        drawSubscreenHeader(false);
        return;
    }
    if (matchingDeparture()) {
        navigator_.draw(CrewScene::Matching);
        const auto elapsed = nowMs - transition_->started;
        const auto duration = render_.afpDuration("matching", "hispeed", "hispeed_out");
        if (elapsed < duration) render_.afp("matching", "hispeed", "hispeed_out", elapsed);
    } else if (stageTransition()) drawTransition(*transition_, nowMs - transition_->started);
}

void Cabinet::drawPin(double) {
    art("bg_iseki", Screen);
    const bool covered = transition_ && transition_->next == Page::Pin;
    const double elapsed = now_ - entryAt_;
    const bool deciding = entryNext_ && now_ < entryOutAt_;
    const bool leaving = entryNext_ && !deciding;
    if (!covered && (entryStep_ == EntryStep::CardRead || entryStep_ == EntryStep::Loading
            || entryStep_ == EntryStep::PaymentCheck || entryStep_ == EntryStep::PaymentNotice)) {
        const bool closing = entryOutAt_ >= 0;
        const auto folder = entryFolder();
        const auto movie = entryMovie();
        const double intro = render_.afpDuration(folder, movie, "in");
        Bindings text;
        if (folder == "entry_wait") text.emplace("text_usr", entryStep_ == EntryStep::Loading
            ? ImageBinding{"entry_wait/txt_wait.png", {}, {221,88,638,24}} : ImageBinding{""});
        render_.afp(folder, movie, closing ? "out" : elapsed < intro ? "in" : "in_end",
                    closing ? now_ - entryOutAt_ : elapsed, false, Screen, text);
        if (!closing && elapsed >= intro) {

            if (entryStep_ == EntryStep::CardRead || entryStep_ == EntryStep::PaymentCheck) {
                field("entry-confirmation", entryStep_ == EntryStep::CardRead ? "確認しました！" : "PASELI確認中。");
            } else if (entryStep_ == EntryStep::PaymentNotice) {
                field("entry-notice-1", EntryNotices[0]);
                field("entry-notice-2", EntryNotices[1]);
                field("entry-notice-3", EntryNotices[2]);
                field("entry-notice-4", EntryNotices[3]);
                field("entry-notice-5", EntryNotices[4]);
                field("entry-notice-6", EntryNotices[5]);
            }
            flushLabels();
        }
    } else if (!covered) {
        const auto movie = entryMovie();
        const double intro = render_.afpDuration(entryFolder(), movie, "in");
        const bool opening = elapsed < intro;
        const auto clip = leaving ? "out" : opening ? "in" : "in_end";
        const double clipTime = leaving ? now_ - entryOutAt_ : opening ? elapsed : elapsed - intro;
        Bindings bindings;
        const auto glyph = [](char c) -> std::string {
            const auto name = c == ' ' ? "sp" : c == '!' ? "exc" : c == '?' ? "ques" : c == '#' ? "sharp"
                : c == '$' ? "dollar" : c == '&' ? "and" : c == '*' ? "ast" : c == '.' ? "dot" : c == '-' ? "bar" : "";
            return "entry_original/name_moji_" + (name[0] ? std::string(name) : lower(std::string(1,c))) + ".png";
        };
        const auto selectedGlyph = nameIndex_ < int(NameCharacters.size()) ? glyph(NameCharacters[nameIndex_])
            : nameIndex_ == int(NameCharacters.size()) ? "entry_original/name_moji_back.png" : "entry_original/name_moji_ok.png";
        bindings["name_selection"] = selectedGlyph;
        bindings["profile"] = ImageBinding{"runtime/entry-profile", {0,500,1080,-500}};
        render_.afp(entryFolder(), movie, clip, clipTime, false, Screen, bindings);
        if (!leaving && !opening) {
            std::string code = cardId_;
            if (code.size() == 16) {
                if (!held_[FXL]) code.replace(4,8,"XXXXXXXX");
                for (int at=12; at>0; at-=4) code.insert(at," ");
            }
            switch (entryStep_) {
            case EntryStep::Registration:
                ap("entry_original", "confirmation_new", deciding ? (entryFocus_ ? "decide_transfer" : "decide_new") : entryFocus_ ? "transfer_loop" : "new_loop", 125,804,deciding ? now_ - entryOutAt_ + 420 : elapsed-intro,!deciding);
                break;
            case EntryStep::Terms:
                ap("session_dialog", "yes_no", entryFocus_ ? "no_loop" : "yes_loop", 0,1233,elapsed-intro,true);
                break;
            case EntryStep::Transfer:
                field("transfer-code", code);
                break;
            case EntryStep::Code:
                field("entry-code", code);
                break;
            case EntryStep::Profile:
                field("profile-code", code);
                break;
            case EntryStep::Name: {
                constexpr std::array<float,10> centers{125,193,261,329,397,683,751,819,887,955};
                for (int i=0; i<10; ++i) {
                    const int offset = i<5 ? i-5 : i-4;
                    const int index = wrap(nameIndex_+offset,int(NameCharacters.size())+2);
                    const auto image = index<int(NameCharacters.size()) ? glyph(NameCharacters[index])
                        : index==int(NameCharacters.size()) ? "entry_original/name_moji_back.png" : "entry_original/name_moji_ok.png";
                    render_.image(image,{centers[i]-43.2f,847.2f,86.4f,89.6f});
                }
                ap("entry_original","entry_09_scroll","min",90,979,nameIndex_*7500./(NameCharacters.size()+1));
                constexpr std::array<float,8> positions{315,379,444,508,573,637,702,766};
                for (size_t i=0; i<draftName_.size(); ++i)
                    render_.image(glyph(draftName_[i]),{positions[i]-32.4f,1048.4f,64.8f,67.2f});
                const int cursor = std::min(int(draftName_.size()),7);
                const auto size = render_.afpSize("entry_original","name_eff","loop");
                ap("entry_original","name_eff","loop",positions[cursor]-size.x/2,1082-size.y/2,elapsed,true);
                break;
            }
            case EntryStep::Pin: {
                const auto text = entryAuthenticated_ ? (pinPhase_ == PinPhase::Verify ? "txt_correct" : "txt_complete")
                    : !pinError_.empty() ? (pinPhase_ == PinPhase::Verify ? "txt_incorrect" : "txt_retry")
                    : pinPhase_ == PinPhase::Create ? "txt_newnumber" : pinPhase_ == PinPhase::Repeat ? "txt_again" : "txt_pinnumber";
                const auto size = render_.imageSize(std::string("entry_original/")+text+".png");
                render_.image(std::string("entry_original/")+text+".png",{540-size.x/2,685-size.y/2,size.x,size.y});
                Bindings pin;
                const bool submitted = pinVerification_ || entryAuthenticated_;
                for (int digit=1;digit<=4;++digit) {
                    pin.emplace("pin_"+std::to_string(digit),submitted || digit<=int(pin_.size()) ? "entry_original/num_on.png":"entry_original/num_off.png");
                    const bool newFilled=pinPhase_==PinPhase::Repeat || submitted || digit<=int(pin_.size());
                    const bool confirmFilled=submitted || (pinPhase_==PinPhase::Repeat && digit<=int(pin_.size()));
                    pin.emplace("new_"+std::to_string(digit),newFilled?"entry_original/num_on.png":"entry_original/num_off.png");
                    pin.emplace("confirm_"+std::to_string(digit),confirmFilled?"entry_original/num_on.png":"entry_original/num_off.png");
                }
                ap("entry_original",pinPhase_==PinPhase::Verify?"pin_01":"pin_02","0",558,750,0,false,pin);
                field("pin-code", code);
                break;
            }
            default: break;
            }
        }
    }
    header("titletext_title_entry");
    // Registration in the recording has no countdown. Existing-card verification retains its timeout.
    if (!covered && entryStep_ == EntryStep::Pin && pinPhase_ == PinPhase::Verify) footer();
    else field("pin-credit", "CREDIT: " + std::to_string(credits_));
    if (!covered && entryStep_ == EntryStep::PaymentNotice)
        field("pin-paseli", "PASELI: " + std::to_string(paseli_));
    ap("cabinet_timer","operation_card_entry","operation_01",0,1794,0);
}

void Cabinet::prepareModeArtwork() {
    for (int row = 0; row < int(ModeLetters.size()); ++row) {
        int low = 0, high = 0, creditPrice = 0;
        // FRIEND advertises the same cabinet rates as NORMAL.
        for (const auto& offer : modePayments(row == 4 ? NormalMode : row)) {
            if (offer.paseli) {
                low = low ? std::min(low, offer.price) : offer.price;
                high = std::max(high, offer.price);
            } else {
                creditPrice = offer.price;
            }
        }
        std::string amount = std::to_string(low);
        if (low != high) amount += "～" + std::to_string(high);
        render_.captureImage("runtime/mode-credit-" + std::to_string(row), ModePriceWidth * 2, ModePriceHeight * 2, [&] {
            // 180257610 uses font 12, at 25 px in choice_usr and 20 px in the list.
            for (int compact = 0; compact < 2; ++compact) {
                const float y = ModePriceHeight * float(compact);
                const float fontSize = compact ? 20.f : 25.f;
                const Color ink = compact ? Color{.788f,.788f,.788f,1} : White;
                if (low)
                    render_.text(amount + " 円", 0, y + 27, fontSize, ink,
                        TextAlign::Left, 0, TextFont::MaruGothicW4, 1, {0,0,0,1});
                if (creditPrice)
                    render_.text(std::to_string(creditPrice) + " CREDIT(S)", ModePriceWidth, y + 27, fontSize, ink,
                        TextAlign::Left, 0, TextFont::MaruGothicW4, 1, {0,0,0,1});
            }
        });
        render_.queueImage("menu/art/6_panel_s_title01" + std::string(1, ModeLetters[row]) + ".png");
        render_.queueImage("menu/art/6_panel_s_text01" + std::string(1, ModeLetters[row]) + ".png");
        render_.queueImage("menu/art/6_panel_title01" + std::string(1, ModeLetters[row]) + ".png");
        render_.queueImage("mode_flow/description_" + std::to_string(ModeTexts[row]) + ".png");
    }
    for (auto movie : {"mode_select", "mode_current"})
        render_.queueAfp("mode_flow", movie, "in");
    audio_.prepareSample("entry_flow/mode.wav");
    modeLabelsReady_ = true;
}

void Cabinet::drawMode(double) {
    drawRoomArt();
    // Captured framebuffer textures have their origin at the bottom.
    const auto price = [](int row, bool compact, bool credit) {
        return ImageBinding{"runtime/mode-credit-" + std::to_string(row),
            {credit ? float(ModePriceWidth) : 0, compact ? float(ModePriceHeight) : float(ModePriceHeight * 2),
             ModePriceWidth, -ModePriceHeight}, {0, 0, ModePriceWidth, ModePriceHeight}};
    };
    if (!modeLabelsReady_) prepareModeArtwork();
    Bindings modes;
    for (const int slot : {1, 2, 4, 5}) {
        const int row = wrap(modeIndex_ + slot - 3, ModeCount);
        const auto suffix = std::to_string(slot);
        modes["title_" + suffix] = "menu/art/6_panel_s_title01" + std::string(1, ModeLetters[row]) + ".png";
        modes["description_" + suffix] = "menu/art/6_panel_s_text01" + std::string(1, ModeLetters[row]) + ".png";
        modes["paseli_" + suffix] = price(row, true, false);
        modes["credit_" + suffix] = price(row, true, true);
    }
    modes["selected_title"] = "menu/art/6_panel_title01" + std::string(1, ModeLetters[modeIndex_]) + ".png";
    modes["selected_description"] = "mode_flow/description_" + std::to_string(ModeTexts[modeIndex_]) + ".png";
    modes["selected_paseli"] = price(modeIndex_, false, false);
    modes["selected_credit"] = price(modeIndex_, false, true);
    const auto outAt = page_ == Page::Credit ? paymentModeOutAt() : -1;
    const bool departing = outAt >= 0 && now_ >= outAt;
    const double intro = render_.afpDuration("mode_flow", "mode_select", "in");
    const double elapsed = now_ - modeStarted_;
    const bool entering = !departing && elapsed < intro;
    const auto phase = departing ? "out" : entering ? "in" : "loop";
    const double age = departing ? now_ - outAt : entering ? elapsed : elapsed - intro;
    render_.afp("mode_flow", "mode_select", phase, age, !departing && !entering, Screen, modes);
    render_.afp("mode_flow", "mode_current", phase, age, !departing && !entering, Screen, modes);
    if (page_ != Page::Credit) {
        footer();
        ap("payment", "operation_mode_credit", "operation_01", 0, 1792, 0);
        header(entering ? "titletext_title_entry" : "titletext_modesel");
    }
}

void Cabinet::drawCredit(double elapsed) {
    drawMode(elapsed);
    const double intro = render_.afpDuration("payment", "paseli_credit", "in");
    const bool leaving = paymentAcceptedAt_ >= 0;
    const double phase = leaving ? now_ - paymentAcceptedAt_ : elapsed;
    if (leaving && battleMode() && !paymentCanceled_) {
        const double change = render_.afpDuration("megamix/match", "paseli_credit", "page_change");
        render_.afp("megamix/match", "paseli_credit", phase < change ? "page_change" : "page_change_end", phase);
    } else if (!leaving || phase < render_.afpDuration("payment", "paseli_credit", "out"))
        render_.afp("payment", "paseli_credit", leaving ? "out" : elapsed < intro ? "in" : "loop", phase);
    if (paymentReceiptAt_ >= 0) {
        constexpr auto folder = "entry_checkin";
        constexpr auto movie = "win_paseli_green";
        const double age = now_ - paymentReceiptAt_;
        const bool closing = paymentReceiptOutAt_ >= 0;
        const double closeAge = now_ - paymentReceiptOutAt_;
        const bool opening = age < render_.afpDuration(folder, movie, "in");
        if (!closing || closeAge < render_.afpDuration(folder, movie, "out"))
            render_.afp(folder, movie, closing ? "out" : opening ? "in" : "in_end", closing ? closeAge : age);
        if (!closing && !opening) {
            field("receipt-title", "PASELIを使用しました。");
            field("receipt-label-0", "使用");
            field("receipt-value-0", std::to_string(paymentReceiptPrice_));
            field("receipt-unit-0", "円");
            field("receipt-label-1", "残高");
            field("receipt-value-1", std::to_string(paseli_));
            field("receipt-unit-1", "円");
            flushLabels();
        }
    }
    footer();
    ap("payment", "operation_mode_credit", "operation_01", 0, 1792, 0);
    if (leaving || elapsed < intro) {
        header("titletext_modesel");
        return;
    }
    if (document_) {
        auto& list = *document_->GetElementById("payment-labels");
        const auto offers = modePayments(modeIndex_);
        const int count = static_cast<int>(offers.size());
        for (int row = 0; row < list.GetNumChildren() - 1; ++row) {
            auto& item = *list.GetChild(row);
            const auto image = [&](const char* selector, std::string_view name) {
                auto& element = *item.QuerySelector(selector);
                uiImage(element, "menu/art/" + std::string(name) + ".png");
                useField(element);
            };
            const auto text = [&](const char* selector, std::string_view value) {
                auto& element = *item.QuerySelector(selector);
                setUiText(element, value);
                useField(element);
            };
            if (row < count) {
                const auto& offer = offers[row];
                image(".payment-plate", offer.paseli ? "6_pay_fuda_paseli" : "6_pay_fuda_credit");
                image(".payment-title", offer.titleArt);
                if (modeIndex_ == BlasterMode) {
                    text(".payment-premium-one", "必ず4曲遊べます。");
                    text(".payment-premium-two", "「VARIANT POWER」が貯まりやすくなります。");
                } else if (modeIndex_ == PremiumMode) {
                    text(".payment-premium-one", "10分間レベル制限無く楽曲が遊べます。");
                    text(".payment-premium-two", "「演奏途中終了機能」や「リトライ機能」が使えます。");
                } else if (modeIndex_ == ArenaMode) {
                    const bool standard = offer.session == StartType::ArenaStandard;
                    text(".payment-premium-one", standard ? "STANDARD START　通常・ULTIMATE 対応" : "LIGHT START　通常対戦");
                    text(".payment-premium-two", "CPU 3人と全4曲で対戦します。");
                } else if (modeIndex_ == MegamixMode) {
                    // 18097e490, local payment description for one complete battle.
                    text(".payment-premium-one", "「メガミックスバトル」を");
                    text(".payment-premium-two", "1試合プレーすることができます。");
                } else if (modeIndex_ == NormalMode || modeIndex_ == SkillMode) {
                    const bool standard = offer.titleArt == "6_pay_text_01b";
                    text(".payment-description", modeIndex_ == SkillMode ? "コースを選択してプレーできます"
                        : standard ? "必ず 3 曲プレーできます" : "1～3 曲プレーできます");
                    useField(*item.QuerySelector(".payment-detail-one"));
                    image(".payment-detail-two", standard ? "6_pay_text_08c" : "6_pay_text_08d");
                    image(".payment-detail-three", standard ? "6_pay_text_08e" : "6_pay_text_08f");
                }
                const int balance = offer.paseli ? paseli_ : credits_;
                const auto amount = offer.paseli ? std::to_string(offer.price)
                    : std::to_string(credits_) + "/" + std::to_string(offer.price);
                text(balance >= offer.price ? ".payment-amount" : ".payment-amount-disabled", amount);
                image(".payment-unit", offer.paseli ? "6_pay_text_03" : "6_pay_text_04");
            } else image(".payment-plate", "6_pay_fuda_non");
            if (creditFocus_ != count && row == creditFocus_) useField(*item.QuerySelector(".payment-focus"));
        }
        auto& back = *list.GetChild(list.GetNumChildren() - 1);
        useField(*back.QuerySelector(".payment-plate"));
        useField(*back.QuerySelector(".payment-back"));
        if (creditFocus_ == count) useField(*back.QuerySelector(".payment-focus"));
        drawUiLayers();
    }
    header("titletext_modesel");
}

} // namespace sdvx
