#include "cabinet/cabinet.h"
#include "crew/catalog.h"
#include "cabinet/rewards.h"
#include "cabinet/views/layout.h"
#include "graphics/widgets.h"

#include <RmlUi/Core.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_stdinc.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace sdvx {

using namespace view_detail;

namespace {
constexpr std::array<const char*, ButtonCount> Buttons{
    "BT-A", "BT-B", "BT-C", "BT-D", "FX-L", "FX-R", "START", "BACK", "呼出副屏"};
} // namespace

void Cabinet::drawExit(double elapsed) {
    if (premiumExit()) {
        drawSongs(exitElapsed_);
        flushLabels();
        if (exitDecidedAt_ > 0 && now_ - exitDecidedAt_ >= 420) {
            render_.afp("session_dialog", "win_yes_no", "out", now_ - exitDecidedAt_ - 420);
            return;
        }
    } else art("bg_iseki", Screen);
    const auto duration = render_.afpDuration("session_dialog", "win_yes_no", "in");
    render_.afp("session_dialog", "win_yes_no", elapsed < duration ? "in" : "in_end", elapsed);
    if (elapsed < duration) return;
    field("exit-question", continuing_ ? "コンティニューしますか？" : premiumExit() ? "プレーを終了します。よろしいですか？" : "プレーを終了しますか？");
    const bool deciding = exitDecidedAt_ > 0;
    const double phase = elapsed - duration;
    const auto choiceIn = render_.afpDuration("session_dialog", "yes_no", "choice_in");
    const auto clip = deciding ? (exitFocus_ == 0 ? "decide_yes" : "decide_no")
        : phase < choiceIn ? "choice_in" : exitFocus_ == 0 ? "yes_loop" : "no_loop";
    ap("session_dialog", "yes_no", clip, 0, 961, deciding ? now_ - exitDecidedAt_ : phase,
       !deciding && phase >= choiceIn);
    if (continuing_) footer();
}

void Cabinet::drawGenerator(double elapsed) {
    const bool valkyrie = page_ == Page::Valkyrie;
    {
        render_.afp("generator_vii", "bg_gene", "in_end", 0);
        const auto selector = valkyrie ? "generator_sel" : "app_generator_sel";
        const double intro = render_.afpDuration("generator_vii", selector, "in");
        char banner[64];
        std::snprintf(banner, sizeof(banner), "valkyrie/banners/bn_gene_%02d.png", valkyrieVolume_);
        render_.afp("generator_vii", selector, elapsed < intro ? "in" : "in_end", elapsed, false, Screen,
                    {{"banner",valkyrie ? banner : "generator_vii/appeal-parts.png"}});
        if (elapsed >= intro) {
            if (!valkyrie) {
                field("generator-heading", "アピールパーツジェネレーター 第1弾");
                field("generator-price", std::to_string(GeneratorPrice) + " × " + std::to_string(generatorCount_));
                field("generator-owned", std::to_string(generatedParts_.size()) + "/162");
                field("generator-packets", std::to_string(packets_));
            } else field("valkyrie-heading", "VALKYRIE GENERATOR VOL." + std::to_string(valkyrieVolume_));
        }
        if (!valkyrie && generatorPhase_ == 1) {
            flushLabels();
            const auto phase = now_ - generatorAt_;
            const auto intro = render_.afpDuration("session_dialog", "win_yes_no", "in");
            render_.afp("session_dialog", "win_yes_no", phase < intro ? "in" : "in_end", phase);
            field("generator-question", "PACKETを" + std::to_string(GeneratorPrice * generatorCount_) + "消費して生成を開始します");
            ap("session_dialog", "yes_no", generatorFocus_ ? "no_loop" : "yes_loop", 0, 961, phase, true);
        }
    }
    if (!valkyrie && generatorPhase_ >= 2) {
        flushLabels();
        const auto& [base, image] = generatorRewards_[generatorRewardIndex_];
        render_.afp("generator_vii", generatorPhase_ == 2 ? "anime_gene" : "parts_get", "in", now_ - generatorAt_, false, Screen,
            {{"board_base", base ? image : ""}, {"board_sticker", base ? "" : image}});
    }
    ap("subscreen", valkyrie ? "operation_generator_valkyrie" : "operation_generator", "operation_01", 0,1785,0);
    field("generator-credit", "CREDIT: " + std::to_string(credits_));
}

void Cabinet::drawRoom(double elapsed) {
    drawRoomArt();
    const auto movie = std::array{"room_0", "room_1", "room_2"}[roomFocus_];
    constexpr auto folder = "room_flow";
    const auto panel = std::array{"panel_02_usr", "panel_03_usr", "panel_04_usr"}[roomFocus_];
    const bool departing = roomDepartureAt_ >= 0;
    auto clip = "in";
    double time = elapsed;
    if (departing) {
        const auto age = now_ - roomDepartureAt_;
        const auto decide = render_.afpDuration(folder, "cursor", "decide");
        clip = age < decide ? "decide" : "out";
        time = age < decide ? age : age - decide;
    }
    render_.afp(folder, movie, clip, time, !departing);
    // The original starts both movies together and positions the cursor from
    // the current panel transform (180512213–1805122b0, 180512a58).
    const auto selected = render_.afpAnchor(folder, movie, clip, panel);
    if (!departing || time < render_.afpDuration(folder, "cursor", clip))
        ap(folder, "cursor", clip, selected.position.x - 300, selected.position.y - 300, time, !departing);
    const auto caption = render_.afpAnchor(folder, movie, clip, "setsumei_usr");
    if (caption.opacity > 0) {
        constexpr std::array descriptions{"アピールパーツを生成できます", "マイルームを終了してゲームを始めます",
                                          "カスタマイズアイテムを生成できます"};
        render_.text(descriptions[roomFocus_], caption.position.x, caption.position.y + 7, 22,
                     {1, 1, 1, caption.opacity}, TextAlign::Center, 500, TextFont::MaruGothicW4);
    }
    if (!departing && !lanePreview_) footer();
    else field("room-credit", "CREDIT: " + std::to_string(credits_));
    ap("subscreen", "operation_my_room", "operation_01", 0,1785,0);
    header("titletext_my_room");
}

void Cabinet::drawRoomArt() {
    art("bg_iseki", Screen);
    navigator_.draw(CrewScene::Room);
}

void Cabinet::drawCrew(double elapsed) {
    if (roomTab_ == 4) {
        drawAchievements(elapsed);
        drawSubscreenHeader(true);
        return;
    }
    if (roomTab_ == 2 || roomTab_ == 3) {
        drawCustomization(elapsed);
        drawSubscreenHeader(true);
        return;
    }
    if (roomTab_ != 1) {
        render_.afp("crew_selector/background", "bg", "0", now_ - roomStarted_, true, CrewPanel);
        render_.afp("crew_selector", "bg_sub_myroom", "0", 0, false, CrewPanel);
        const auto name = roomPageName();
        const auto intro = render_.afpDuration("subscreen", name, "in");
        const bool leaving = crewLeavingAt_ >= 0;
        render_.afp("subscreen", name, leaving ? "out" : elapsed < intro ? "in" : "in_end",
                    leaving ? now_ - crewLeavingAt_ : elapsed, false, CrewPanel);
        drawSubscreenHeader(true);
        return;
    }
    const auto intro = render_.afpDuration("crew_selector", "myroom_crew", "in");
    const bool leaving = crewLeavingAt_ >= 0;
    const auto phase = leaving ? "out" : elapsed < intro ? "in" : "in_end";
    const auto time = leaving ? now_ - crewLeavingAt_ : elapsed;
    const auto& crew = crewInfo(crewPreview_);
    const auto& families = crewFamilies();
    const int current = crewFamilyIndex();
    constexpr auto focus = "runtime/crew-focus";
    constexpr auto idleFocus = "runtime/crew-focus-idle";
    const double focusElapsed = std::max(0., now_ - crewChangedAt_);
    const double focusIntro = render_.afpDuration("crew_selector", "select_crew", "in");
    const auto drawFocus = [&](std::string_view target, std::string_view clip, double time) {
        render_.captureImage(target, 170, 170, [&] {
            render_.afp("crew_selector", "select_crew", clip, time, false, {0, 0, 170, 170});
        });
    };
    if (!render_.imageSize(idleFocus).x) drawFocus(idleFocus, "in_end", 0);
    if (focusElapsed < focusIntro) drawFocus(focus, "in", focusElapsed);
    render_.afp("crew_selector/background", "bg", "0", now_ - roomStarted_, true, CrewPanel);
    render_.afp("crew_selector", "bg_sub_myroom", "0", 0, false, CrewPanel);
    Bindings bindings{{"portrait", crew.preview}, {"name", ImageBinding{crew.nameImage,{.5f,.5f,279,39}}}};
    for (int slot = 0; slot < 25; ++slot) {
        const auto key = "icon_" + std::to_string(slot + 1);
        const int index = crewOffset_ + slot;
        bindings.emplace(key, index < int(families.size())
            ? ImageBinding{crewInfo(index == current ? crewPreview_ : families[index].styles.front()).icon,
                           {.5f,.5f,125,125}} : ImageBinding{});
        bindings.emplace("focus_" + key, index == current
            ? ImageBinding{focusElapsed < focusIntro ? focus : idleFocus, {0, 170, 170, -170}, {0, 0, 170, 170}}
            : ImageBinding{});
    }
    const auto& styles = families[current].styles;
    const int count = styles.size();
    const bool odd = count % 2 != 0;
    for (const bool oddSlots : {true, false}) {
        const int slots = oddSlots ? 5 : 6;
        for (int slot = 0; slot < slots; ++slot) {
            const int index = slot - (slots - count) / 2;
            const bool visible = oddSlots == odd && index >= 0 && index < count;
            const auto key = std::string(oddSlots ? "style_odd" : "style_even") + std::to_string(slot + 1);
            bindings.emplace(key, visible ? ImageBinding{crewInfo(styles[index]).icon, {.5f,.5f,125,125}}
                                          : ImageBinding{});
            bindings.emplace("focus_" + key, visible && styles[index] == crewPreview_
                ? ImageBinding{idleFocus, {0, 170, 170, -170}, {0, 0, 170, 170}} : ImageBinding{});
        }
    }
    const bool changed = crewPreview_ != selectedCrew_;
    for (int button = 0; button < 2; ++button) {
        const auto name = button == 0 ? "button_cancel" : "button_save";
        const auto bounds = Rect{button == 0 ? 526.f : 786.f,903,270,90};
        const bool enabled = changed && (button == 0 || crew.installed);
        const bool pressed = enabled && finger_ && touchStart_.x >= bounds.x && touchStart_.x < bounds.x + bounds.w
            && touchStart_.y >= bounds.y && touchStart_.y < bounds.y + bounds.h;
        const bool released = crewButton_ == button && crewButtonAt_ >= 0
            && now_ - crewButtonAt_ < render_.afpDuration("crew_selector", name, "release_disabled");
        const auto clip = leaving || elapsed < intro ? "disabled" : pressed ? "press"
            : released ? "release_disabled" : enabled ? "idle" : "disabled";
        const auto target = std::string("runtime/crew-") + name + "-" + clip;
        if (released || !render_.imageSize(target).x)
            render_.captureImage(target, 270, 90, [&] {
                render_.afp("crew_selector", name, clip, released ? now_ - crewButtonAt_ : 0,
                            false, {0, 0, 270, 90});
            });
        bindings.emplace(name, ImageBinding{target, {0, 90, 270, -90}, {0, 0, 270, 90}});
    }
    render_.afp("crew_selector", "myroom_crew", phase, leaving || elapsed < intro ? time : elapsed - intro,
                false, CrewPanel, bindings);
    if (elapsed >= intro && !leaving && crew.nameImage.empty())
        field("crew-name", crew.name);
    drawSubscreenHeader(true);
}

void Cabinet::drawSubscreenHeader(bool room) {
    render_.afp("subscreen", "common_frame", "0", 0, false, CrewPanel,
                {{"tenkey_mini_4b57c137ff", ""}});
    if (document_) useField(*document_->GetElementById("subscreen-back-panel"));
    field("subscreen-back-icon", "‹");
    field("subscreen-back-label", "返回");
    flushLabels();
    if (page_ == Page::Settings && settingsReturn_ == Page::Matchmake) {
        render_.afp("subscreen", "tab_option", "selected", 0, false, {131,23,250,90});
        return;
    }
    if (page_ == Page::Stage && megamix_) {
        render_.afp("megamix/pad", "tab_megamix", "selected", 0, false, {131,23,250,90});
        render_.afp("subscreen", "tab_option", "idle", 0, false, {385,23,250,90});
        return;
    }
    constexpr std::array roomTabs{"tab_home", "tab_crew", "tab_apicard", "tab_apiboard", "tab_achive"};
    constexpr std::array playTabs{"tab_home", "tab_option", "tab_search", "tab_achive"};
    for (int tab = 0; tab < (room ? int(roomTabs.size()) : int(playTabs.size())); ++tab)
        render_.afp("subscreen", room ? roomTabs[tab] : playTabs[tab],
                    tab == (room ? roomTab_ : playTab_) ? "selected" : "idle", 0, false,
                    {131.f + 254 * tab, 23, 250, 90});
    if (std::any_of(achievements_.begin(), achievements_.end(), [&](const auto& a) { return achievementReady(a); }))
        render_.afp("subscreen", "pop_new", "loop", now_ - entered_, true, {room ? 1339.f : 1085.f,7,70,50});
}

void Cabinet::drawAchievements(double elapsed) {
    render_.afp("crew_selector/background", "bg", "0", now_ - roomStarted_, true, CrewPanel);
    const double intro = render_.afpDuration("subscreen", "page_achievement", "in");
    render_.afp("subscreen", "page_achievement", elapsed < intro ? "in" : "in_end", elapsed, false, CrewPanel);
    if (elapsed < intro) return;
    render_.afp("subscreen", "folder_select", "in_end", 0, false, {0,271,560,760});
    std::array<int, 28> totals{}, completed{};
    for (const auto& achievement : achievements_) {
        ++totals[achievement.category];
        if (std::find(claimedAchievements_.begin(),claimedAchievements_.end(),achievement.id) != claimedAchievements_.end()) ++completed[achievement.category];
    }
    const auto percent = [&](int category) { return totals[category] ? completed[category]*100/totals[category] : 0; };
    field("achievement-name", achievementCategories_[achievementCategory_]);
    field("achievement-progress", "達成進捗：" + std::to_string(percent(achievementCategory_)) + "%");
    render_.afp("subscreen", "progress_bar", "min", percent(achievementCategory_)*1000./120, false, {781.4f,265.15f,894,26});
    flushLabels();
    render_.pushClip({0,379,530,650});
    for (int index = achievementCategoryOffset_; index < std::min(achievementCategoryOffset_+9, int(AchievementFolders.size())); ++index) {
        const int category = AchievementFolders[index];
        const float y = 379 + (index-achievementCategoryOffset_)*80.f;
        render_.afp("subscreen", "fuda_folder", "in_end", 0, false, {0,y,510,80});
        if (category == achievementCategory_) render_.afp("subscreen", "cursor_l", "in_end", 0, false, {0,y+8,470,74});
        rowField("achievement-categories", index - achievementCategoryOffset_, 0, achievementCategories_[category]);
        rowField("achievement-categories", index - achievementCategoryOffset_, 1, std::to_string(percent(category)) + "%");
    }
    flushLabels();
    render_.popClip();
    render_.pushClip({580,331,1310,690});
    int index = 0;
    for (const auto& achievement : achievements_) {
        if (achievement.category != achievementCategory_) continue;
        const int line = index++ - achievementOffset_;
        if (line < 0 || line >= 9) continue;
        const float y = 346 + line*80.f;
        render_.afp("subscreen", "fuda_ticket", "in_end", 0, false, {584,y,1500,70});
        rowField("achievement-rows", line, 0, achievement.title);
        if (achievement.rewardType != 1) rowField("achievement-rows", line, 1, std::to_string(achievement.reward));
        const bool claimed = std::find(claimedAchievements_.begin(),claimedAchievements_.end(),achievement.id) != claimedAchievements_.end();
        const bool ready = achievementReady(achievement);
        // The two original AFP wrapper names point at the opposite bitmap.
        render_.afp("subscreen", claimed ? "button_list_notyet" : ready ? "button_list_get" : "button_list_finish",
                    ready ? "release" : "0", 0, false, {1628,y+10,180,50});
    }
    flushLabels();
    render_.popClip();
}

void Cabinet::drawCustomization(double elapsed) {
    render_.afp("crew_selector/background", "bg", "0", now_ - roomStarted_, true, CrewPanel);
    render_.afp("crew_selector", "bg_sub_myroom", "0", 0, false, CrewPanel);
    const auto name = roomPageName();
    const double intro = render_.afpDuration("subscreen", name, "in");
    const bool leaving = crewLeavingAt_ >= 0;
    render_.afp("subscreen", name, leaving ? "out" : elapsed < intro ? "in" : "in_end",
                leaving ? now_ - crewLeavingAt_ : elapsed, false, CrewPanel,
                {{"profile_preview",ImageBinding{"runtime/profile-preview",{0,360,960,-360}}}});
    if (leaving || elapsed < intro) return;
    Bindings items;
    if (roomTab_ == 2) {
        render_.afp("subscreen","button_B_categoly01","0",0,false,{1510,180,180,50});
        render_.afp("subscreen","button_B_favorit",favoriteCardsOnly_?"on":"off",0,false,{1694,180,180,50});
        field("card-random", "ランダム");
        field("card-favorites", "お気に入り");
        flushLabels();
        for (int slot = 0; slot < 25; ++slot) {
            const int index = cardOffset_ + slot;
            ImageBinding thumbnail;
            if (index < int(visibleCards_.size())) {
                const auto& card = appealCards_[visibleCards_[index]];
                thumbnail = {card.thumbnail, card.thumbnailUv, {0,0,150,192}};
            }
            items.emplace("card_" + std::to_string(slot + 1), std::move(thumbnail));
        }
        render_.pushClip({1072,276,850,738});
        render_.afp("subscreen", "window_apica", "in_end", 0, false, {1072,246,850,774}, items);
        const auto current = std::find(visibleCards_.begin(), visibleCards_.end(), draftCard_);
        const int cell = int(current - visibleCards_.begin()) - cardOffset_;
        if (current != visibleCards_.end() && cell >= 0 && cell < 20)
            render_.afp("subscreen", "select_item", "in_end", 0, false,
                {1112.f + (cell%5)*144,269.f + (cell/5)*182,150,200});
        render_.popClip();
        render_.afp("subscreen", "date_apica", "0", 0, false, {86,640,960,250});
        const auto& card = appealCards_[draftCard_];
        field("card-name", card.name);
        field("card-illustrator", card.illustrator);
        for (int message = 0; message < 8; ++message)
            rowField("card-messages", message, 0, card.messages[message]);
    } else {
        constexpr std::array tabs{"button_A_style", "button_A_platebg", "button_A_sticker"};
        for (int tab = 0; tab < 3; ++tab)
            render_.afp("subscreen",tabs[tab],tab == decorationTab_ ? "press" : "release",0,false,
                        {953.f + tab*270,134,270,50});
        render_.pushClip({1072,276,850,738});
        if (decorationTab_ == 1) {
            // The 320x120 thumbnail replaces the texture in the original 960x360 AFP slot.
            constexpr Rect boardSlot{0, 0, 960, 360};
            for (int slot = 0; slot < 3; ++slot) {
                const int index = decorationOffset_ + slot;
                items["board_" + std::to_string(slot + 1)] = index < int(boardBases_.size())
                    ? ImageBinding{boardBases_[index].thumbnail, {}, boardSlot} : ImageBinding{};
            }
            render_.afp("subscreen", "window_board", "in_end", 0, false, {1072,280,850,774}, items);
            const int cell = draftBase_ - decorationOffset_;
            if (cell >= 0 && cell < 3) render_.afp("subscreen", "select_item_board", "in_end", 0, false,
                {1105,303.f+cell*280,740,296});
        } else if (decorationTab_ == 0) {
            for (int style = 0; style < 2; ++style) {
                drawPlayerCard({style ? 1440.f : 1128.f,320,300,300}, style, true);
            }
        } else {
            for (int cell = 0; cell < 25; ++cell) {
                const int index = decorationOffset_ + cell;
                items["sticker_" + std::to_string(cell + 1)] = index < int(boardStickers_.size()) ? boardStickers_[index].thumbnail : "";
            }
            render_.afp("subscreen", "window_item", "in_end", 0, false, StickerWindow, items);
            for (int cell = 0; cell < 20 && decorationOffset_ + cell < int(boardStickers_.size()); ++cell) {
                const int index = decorationOffset_ + cell;
                if (index == stickerFocus_ || std::any_of(draftStickers_.begin(), draftStickers_.end(),
                        [&](const auto& sticker) { return sticker.index == index; })) {
                    render_.afp("subscreen", "select_item", "in_end", 0, false,
                        {1112.f + (cell % 5) * 144, 269.f + (cell / 5) * 182, 150, 200});
                }
            }
        }
        flushLabels();
        render_.popClip();
        if (decorationTab_ == 2 && activeSticker_ >= 0) {
            const auto& sticker = draftStickers_[activeSticker_];
            const auto& art = boardStickers_[sticker.index];
            const float x = StickerCanvas.x + sticker.column * StickerCell;
            const float y = StickerCanvas.y + sticker.row * StickerCell;
            const float w = float(art.columns * StickerCell), h = float(art.rows * StickerCell);
            render_.rect({x, y, w, 2}, White);
            render_.rect({x, y + h - 2, w, 2}, White);
            render_.rect({x, y, 2, h}, White);
            render_.rect({x + w - 2, y, 2, h}, White);
            render_.afp("subscreen", "date_stiker", "0", 0, false, {86,640,960,250});
            field("sticker-name", art.name);
            flushLabels();
        }
    }
    const bool changed = roomTab_ == 2 ? draftCard_ != appealCard_ : draftStyle_ != boardStyle_
        || draftBase_ != boardBase_ || draftStickers_ != placedStickers_;
    for (int button = 0; button < 2; ++button)
        render_.afp("subscreen", button ? "button_save" : "button_cancel", changed ? "idle" : "disabled",0,false,
                    {526.f+260*button,903,270,90});
    if (cardFilterOpen_) {
        flushLabels();
        render_.afp("subscreen","filter_apica","0",0,false,CardFilterPanel);
        for (int index = 0; index < int(CardFilterOptions.size()); ++index) {
            const auto [bit, title] = CardFilterOptions[index];
            const auto bounds = cardFilterOptionBounds(index);
            render_.afp("subscreen","button_categoly",draftCardFilter_ & bit ? "0" : "off",0,false,bounds);
            rowField("card-filter-labels", index, 0, title);
        }
    }
}

void Cabinet::drawProfile(Rect bounds, bool draft) {
    const int style = draft ? draftStyle_ : boardStyle_;
    const auto& base = boardBases_[draft ? draftBase_ : boardBase_];
    const float scale = bounds.w / 960;
    render_.afp("result_profile", "nameplate", "0", 0, false, bounds,
                {{"nameplate_background", base.image}, {"nameplate_frame", ""}, {"stamp_canvas", ""}});
    for (const auto& sticker : draft ? draftStickers_ : placedStickers_) {
        const auto& art = boardStickers_[sticker.index];
        render_.image(art.image, {bounds.x + (330 + sticker.column * StickerCell) * scale,
            bounds.y + (30 + sticker.row * StickerCell) * scale,
            art.columns * StickerCell * scale, art.rows * StickerCell * scale});
    }
    drawPlayerCard({bounds.x+30*scale,bounds.y+30*scale,300*scale,300*scale}, style, draft);
}

void Cabinet::drawPlayerCard(Rect bounds, int style, bool draft) {
    auto card = playerCard(draft);
    card.style = style;
    drawProfileCard(render_, bounds, card);
}

PlayerCard Cabinet::playerCard(bool draft) const {
    const bool before = activeCourse_ && (page_ == Page::Result ||
        (page_ == Page::Summary && skillPanelChanged_ && !skillChangeEndPlayed_));
    // The first name is automatic. Keep it visible between skill_change and the end of the count.
    const int title = activeCourse_ && page_ == Page::Summary && skillPassed() && !skillTitle_
        ? courses_[*activeCourse_].nameId : skillTitle_;
    return {playerName_, appealCards_[draft ? draftCard_ : appealCard_].image, selectedCrew_,
            draft ? draftStyle_ : boardStyle_, page_ == Page::Result
                ? (forceDone_ ? forceAfter_ : forceBefore_) : totalForce(),
            before ? skillLevelBefore_ : skillLevel_, before ? skillTitleBefore_ : title,
            before ? skillFrameBefore_ : skillFrame_};
}

void Cabinet::drawResultProfile(const char* id) {
    if (!document_) return;
    auto& profile = *document_->GetElementById(id);
    auto& layout = *document_->GetElementById("result-profile");
    const auto card = playerCard();
    const auto band = forceBand(card.force);
    char emblem[64], value[24];
    std::snprintf(emblem, sizeof(emblem), "result_force/em6_s%02d_i_eab.png", band / 4 + 1);
    std::snprintf(value, sizeof(value), "%d.%03d", card.force / 1000, card.force % 1000);

    auto& name = *layout.QuerySelector(".profile-name");
    auto& total = *layout.QuerySelector(".profile-force-value");
    auto& icon = *layout.QuerySelector(".profile-force-icon");
    setUiText(name, card.name);
    setUiText(total, value);
    uiImage(icon, emblem);
    document_->GetContext()->Update();

    const auto destination = uiBounds(profile);
    const float scale = destination.w / uiBounds(layout).w;
    const auto project = [&](Rml::Element& element) {
        const auto local = uiBounds(element);
        return Rect{destination.x + local.x * scale, destination.y + local.y * scale, local.w * scale, local.h * scale};
    };

    render_.afp("result_profile", "nameplate", "0", 0, false, destination,
                {{"nameplate_background", boardBases_[boardBase_].image}, {"nameplate_frame", ""}, {"stamp_canvas", ""}});
    const auto stickers = uiBounds(*layout.QuerySelector(".profile-stickers"));
    for (const auto& sticker : placedStickers_) {
        const auto& image = boardStickers_[sticker.index];
        render_.image(image.image, {destination.x + (stickers.x + sticker.column * StickerCell) * scale,
            destination.y + (stickers.y + sticker.row * StickerCell) * scale,
            image.columns * StickerCell * scale, image.rows * StickerCell * scale});
    }
    playProfileCard(render_, project(*layout.QuerySelector(".profile-card")), card);
    drawUiElement(*layout.QuerySelector(".profile-greeting"), destination.x, destination.y, scale);
    drawUiElement(name, destination.x, destination.y, scale);
    render_.afp("result_force", "force_playdate_s", "0", 0, false, project(*layout.QuerySelector(".profile-force")));
    drawUiElement(icon, destination.x, destination.y, scale);
    render_.afp("result_force", std::string(band < 24 ? "star_silver_" : "star_gold_") + std::to_string(band % 4 + 1),
                "0", 0, false, project(*layout.QuerySelector(".profile-force-stars")));
    drawUiElement(total, destination.x, destination.y, scale);
}

void Cabinet::drawSearch(double elapsed) {
    const auto intro = render_.afpDuration("subscreen", "page_music_search", "in");
    const Song* item = searchMatches_.empty() ? nullptr : &songs_[searchMatches_[searchFocus_]];
    const auto kind = blasterFolder() ? FolderKind::BlasterGate : FolderKind::All;
    const auto [begin, end] = item ? chartRange(*item, kind) : std::pair{0, 0};
    const Selection* selected = item ? &item->charts[std::clamp(chartIndex_, begin, end - 1)].track : nullptr;
    const auto jacket = selected ? selected->asset(selected->jacket) : "subscreen/jacket-empty.png";
    Bindings detail{{"jacket", jacket}};
    for (int i = 0; i < 5; ++i) {
        detail["level_" + std::to_string(i + 1)] = i >= begin && i < end
            ? "song_row/level_small_" + lower(item->charts[i].track.label) + ".png" : "";
    }
    render_.afp("subscreen", "page_music_search", elapsed < intro ? "in" : "in_end", elapsed, false, CrewPanel,
                detail);
    if (elapsed < intro) return;
    if (selected) {
        field("search-title", selected->title);
        field("search-artist", selected->artist);
        field("search-charter", selected->charter);
        field("search-illustrator", selected->illustrator);
        for (int i = begin; i < end; ++i)
            level(item->charts[i].track.level, {424.f+(i%4)*119,508.f+(i/4)*32,42,17}, true);
    }
    flushLabels();
    render_.pushClip({879,216,1000,787.5f});
    const int first = searchFocus_ / 5 * 5;
    for (int index = first; index < std::min(first + 5, int(searchMatches_.size())); ++index) {
        const auto& item = songs_[searchMatches_[index]];
        const auto [firstChart, count] = chartRange(item, kind);
        const auto& track = item.charts[std::clamp(chartIndex_, firstChart, count - 1)].track;
        const float y = 216 + (index - first) * 157.5f;
        Bindings row{{"jacket", track.asset(track.jacket)}};
        for (int i = 0; i < 5; ++i) row["level_" + std::to_string(i + 1)] = i >= firstChart && i < count
            ? "song_row/level_small_" + lower(item.charts[i].track.label) + ".png" : "";
        render_.afp("subscreen", "search_box_fuda", index == searchFocus_ ? "touch" : "release", 0, false,
                    {879,y,1080,150}, row);
        for (int i = firstChart; i < count; ++i)
            level(item.charts[i].track.level, {1627.f+(i%2)*142,y+37+(i/2)*33,48,19}, true);
        rowField("search-rows", index - first, 0, track.title);
        rowField("search-rows", index - first, 1, track.artist);
    }
    flushLabels();
    render_.popClip();
    if (searchEditing_ || !searchQuery_.empty()) {
        const float shift=searchEditing_?keyboardBarTop_-588:0;
        render_.afp("subscreen", "keyboard_group", searchEditing_?"disp_loop":"hide_loop", 0, false, {0,shift,1920,1080});
        if (document_) {
            auto* bar = document_->GetElementById("search-bar");
            const float top = searchEditing_ ? std::nearbyint(keyboardBarTop_) : 1008.f;
            const auto* position = bar->GetLocalProperty(Rml::PropertyId::Top);
            if (!position || position->Get<float>() != top) {
                bar->SetProperty(Rml::PropertyId::Top, {top, Rml::Unit::PX});
                uiDirty_ = true;
            }
        }
        field("search-query", searchQuery_ + searchComposition_);
        field("search-count", std::to_string(searchMatches_.size()) + " 件");
    }
}

void Cabinet::drawSettings(double elapsed) {
    render_.afp("crew_selector/background", "bg", "0", now_ - roomStarted_, true, CrewPanel);
    if (playTab_ != 1) {
        if (playTab_ == 0) render_.afp("subscreen", "page_home", "0", 0, false, CrewPanel);
        else if (playTab_ == 2) drawSearch(elapsed);
        else drawAchievements(elapsed);
        drawSubscreenHeader(false);
        return;
    }
    const bool leaving = settingsLeavingAt_ >= 0;
    if (controllerSettings()) {
        drawSubscreenHeader(false);
        render_.afp("settings", "option_top", "release", 0, false, GeneralSettingsTab);
        if (bindingFocus_ == BindingControlCount) render_.image("settings/focus.png", GeneralSettingsTab);
        render_.afp("settings", "option_top", "press", 0, false, ControllerSettingsTab,
                    {{"option_tab_label", ""}});
        field("controller-caption", "控制器");
        const bool joystick = controllerMode_ == ControllerMode::Joystick;
        const bool leftUsesX = joystick ? !controllerLeftUsesY_ : leftUsesX_;
        const auto& keys = joystick ? controllerMap_ : keyMap_;
        const auto& reverse = joystick ? controllerReverse_ : reverse_;
        field("controller-assignments", "ボタン割り当て");
        const auto connection = joystick ? "NEMSYS HID" : controllerMode_ == ControllerMode::KeyboardMouse
            ? "KEYBOARD / MOUSE" : "未接続";
        field("controller-type", connection);
        if (document_) document_->GetElementById("controller-type")->SetClass("binding-prompt", joystick);
        constexpr std::array otherLabels{"VOL-L / VOL-R", "VOL-L", "VOL-R", "初期設定に戻す"};
        for (int control = 0; control < BindingControlCount; ++control) {
            const auto index = std::to_string(control);
            const bool binding = bindTarget_ == control;
            if (document_) {
                useField(*document_->GetElementById("binding-bg-" + index));
                if (binding || bindingFocus_ == control)
                    useField(*document_->GetElementById("binding-focus-" + index));
            }
            const auto name = control < ButtonCount ? Buttons[control] : otherLabels[control - ButtonCount];
            field(("binding-label-" + index).c_str(), name);
            std::string value;
            if (binding) value = "ボタンを押してください";
            else if (control < ButtonCount) {
                if (keys[control] == 0) value = "未割り当て";
                else if (joystick) value = "BUTTON " + std::to_string(keys[control]);
                else value = SDL_GetScancodeName(static_cast<SDL_Scancode>(keys[control]));
            } else if (control == Axes) value = leftUsesX ? "X / Y" : "Y / X";
            else if (control != ResetBindings) {
                const int side = control - ReverseLeft;
                value = reverse[side] ? "反転" : "通常";
                const float dial = 220.f * std::tanh(calibration_[side] / 180.f);
                if (document_ && dial != 0) {
                    auto& meter = *document_->GetElementById("binding-dial-" + index);
                    meter.SetProperty(Rml::PropertyId::Width, {std::abs(dial), Rml::Unit::PX});
                    meter.SetProperty(Rml::PropertyId::MarginLeft, {std::min(0.f, dial), Rml::Unit::PX});
                    useField(meter);
                }
            }
            if (!value.empty())
                field(((binding ? "binding-prompt-" : "binding-value-") + index).c_str(), value);
        }
        return;
    }
    auto movie=[&](std::string_view name,std::string_view clip,Rect bounds,double time=0,bool focused=false) {
        const Bindings bindings=focused?Bindings{{"focus_frame",ImageBinding{"settings/focus.png",{.5f,.5f,197,47}}}}:Bindings{};
        render_.afp("settings",name,clip,time,false,bounds,bindings);
    };
    const double intro=render_.afpDuration("settings","page_option","in");
    const bool premium = settingsReturn_ == Page::Room || sessionType_ == StartType::Premium;
    const bool light = !premium && lightStart();
    constexpr auto tabLabel = "runtime/controller-tab-label";
    if (!controllerTabLabelReady_) {
        render_.captureImage(tabLabel, 198, 30, [&] {
            render_.text("控制器", 99, 23, 23, White, TextAlign::Center, 198, TextFont::MaruGothicW4);
        });
        controllerTabLabelReady_ = true;
    }
    render_.afp("settings",premium?"page_option_premium":light?"page_option_light":"page_option_normal",leaving?"out":elapsed<intro?"in":"in_end",
                leaving?now_-settingsLeavingAt_:elapsed,false,CrewPanel,
                {{"option_lighting", ImageBinding{tabLabel, {0,30,198,-30}, {0,-3,198,30}}}});
    drawSubscreenHeader(false);
    if(elapsed<intro || leaving) return;
    movie("option_top","press",GeneralSettingsTab);
    if (optionFocus_ == ControllerTabFocus) render_.image("settings/focus.png", ControllerSettingsTab);
    for(const auto& slot:OptionSlots) {
        if (!premium && (slot.option == Option::Challenge || slot.option == Option::Average)) continue;
        if (slot.option == Option::AutoPlay) {
            render_.rect({slot.bounds.x-18,slot.bounds.y-75,232,136}, {0,0,0,.72f});
            render_.text("AUTO", slot.bounds.x+slot.bounds.w/2, slot.bounds.y-32, 20,
                         White, TextAlign::Center, slot.bounds.w, TextFont::Display);
        }
        const auto value=optionChoice(slot.option);
        const bool focus=optionFocus_==static_cast<int>(slot.option);
        std::string clip=slot.option==Option::Score ? (value?"score_ex":"score_nomal")
            : optionArtwork(slot.option,value)=="option_off" ? "no_select" : "select";
        if (((light || lockedScoreOptions()) && (slot.option == Option::Score || slot.option == Option::SCritical)) ||
            (light && slot.option == Option::Ars))
            clip += "_disabled";
        movie(optionArtwork(slot.option,value),clip,slot.bounds,0,focus);
    }
    if (optionFocus_ == static_cast<int>(Option::Ars)) render_.image("settings/focus.png", ArsOption);
    render_.image(options_.ars && !light ? "settings/bt_rate_arson.png" : "settings/bt_rate_arsoff.png",
                  ArsOption, light ? Color{.5f,.5f,.5f,1} : White);
    movie("lane_preview", "no_select", LanePreviewOption, 0, optionFocus_ == static_cast<int>(Option::LanePreview));
    movie("fix","no_select",{1601,949,168,46});
    if (document_) {
        useField(*document_->GetElementById("settings-nemsys-bg"));
        if (optionFocus_ == static_cast<int>(Option::Nemsys))
            useField(*document_->GetElementById("settings-nemsys-focus"));
        auto& preview = *document_->GetElementById("settings-nemsys-preview");
        preview.SetAttribute("src", "../" + std::string(nemsysSkin(options_.nemsys).image));
        useField(preview);
        field("settings-nemsys-title", "NEMSYS");
        char skinNumber[8];
        std::snprintf(skinNumber, sizeof(skinNumber), "%04d", options_.nemsys);
        field("settings-nemsys-number", skinNumber);
        field("settings-nemsys-left", "<");
        field("settings-nemsys-right", ">");
        field("settings-volume", std::to_string(volume_));
        for (int column = 0; column < 3; ++column) {
            const auto option = std::array{Option::Judgment, Option::Display, Option::Speed}[column];
            const auto index = std::to_string(column);
            useField(*document_->GetElementById("gauge-track-" + index));
            const auto value = optionValue(option);
            const int limit = column < 2 ? options_.timingLimit(column) : 0;
            const float fraction = option == Option::Speed ? (value - 100) / 900.f : (value + limit) / (2.f * limit);
            auto& thumb = *document_->GetElementById("gauge-thumb-" + index);
            thumb.SetProperty(Rml::PropertyId::MarginTop, {-544 * fraction, Rml::Unit::PX});
            useField(thumb);
            if (optionFocus_ == static_cast<int>(option))
                useField(*document_->GetElementById("gauge-focus-" + index));
            field(((column < 2 && options_.fineTiming[column] ? "gauge-fine-" : "gauge-value-") + index).c_str(),
                  optionLabel(option));
        }
        flushLabels();
    }
    if(optionPopup_>=0) {
        const auto& slot=OptionSlots[optionPopup_];
        const float spacing=optionChoices(slot.option)==5?51.f:67.5f;
        const bool color=slot.option==Option::LeftColor || slot.option==Option::RightColor;
        const Rect popup{color?909.f:slot.bounds.x-18,slot.bounds.y-73,232,slot.option==Option::Rate?286.f:340.f};
        const auto phase=now_-optionPopupAt_;
        const auto popupIn=render_.afpDuration("settings",slot.popup,"hide_to_disp");
        if(!color) movie(slot.popup,phase<popupIn?"hide_to_disp":"disp_loop",popup,phase);
        if(!color && phase<popupIn) return;
        for(int choice=0;choice<optionChoices(slot.option);++choice) {
            const Rect value{slot.bounds.x,slot.bounds.y+spacing*choice,slot.bounds.w,slot.bounds.h};
            movie(optionArtwork(slot.option,choice),choice==optionChoice(slot.option)?"select":"no_select",value);
        }
    }
}

} // namespace sdvx
