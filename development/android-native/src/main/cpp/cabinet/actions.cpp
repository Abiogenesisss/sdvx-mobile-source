#include "cabinet/cabinet.h"
#include "crew/catalog.h"
#include "cabinet/common.h"

#include <SDL3/SDL_stdinc.h>
#include <algorithm>

namespace sdvx {

using namespace cabinet_detail;

namespace {
constexpr auto NameCursor = "entry_original/audio/s22_name_entry_cursor.wav";
constexpr auto SkillTitleCursor = "skill_effects/audio/title-cursor.wav";
constexpr int GeneratorBatchLimit = 5;
} // namespace

void Cabinet::confirm() {
    if (page_==Page::Songs && (sortOpen_ || songConfirm_)) {
        if (now_-songOverlayAt_>=render_.afpDuration("selection_ui",sortOpen_?"sort":"window_select","in")) closeSongOverlay(true);
        return;
    }
    if (page_ == Page::Credit) {
        if (paymentAcceptedAt_ >= 0) {
            // 180253a80 accepts START after 1000 ms in the receipt state.
            if (paymentReceiptAt_ >= 0 && paymentReceiptOutAt_ < 0
                && now_ - paymentReceiptAt_ >= PaymentReceiptSkipTime) {
                paymentReceiptOutAt_ = now_;
                play(EntryCloseLow);
            }
            return;
        }
        if (now_ - entered_ < render_.afpDuration("payment", "paseli_credit", "in")) return;
    }
    if (page_ == Page::Mode && now_ - modeStarted_ < render_.afpDuration("mode_flow", "mode_select", "in")) return;
    if (page_ == Page::Mode && modeIndex_ == SkillMode) {
        prepareSkillSelection();
        if (skillGroups_.empty()) {
            if (!skillCoursesListed_) notice("コースデータがありません");
            else if (courses_.empty()) notice("コースの楽曲データがインストールされていません");
            else notice("プレー可能なコースがありません");
            return;
        }
    }
    if (page_ == Page::Skill && now_ - entered_ < skillReadyMs_) return;
    if (premiumExit() && now_ - entered_ < render_.afpDuration("session_dialog", "win_yes_no", "in")) return;
    if (page_ == Page::Caution && now_ - entered_ < render_.afpDuration("caution_original","caution","0")) return;
    if (page_ == Page::Stage || transition_ || roomDepartureAt_ >= 0) return;
    if (cardFilterOpen_) {
        cardFilter_ = draftCardFilter_;
        rebuildCards();
        cardFilterOpen_ = false;
        play(Decide);
        return;
    }
    if (page_ == Page::Crew && roomTab_ == 1
        && (crewPreview_ == selectedCrew_ || !crewInfo(crewPreview_).installed)) return;
    if (page_ == Page::Crew && roomTab_ == 2 && draftCard_ == appealCard_) return;
    if (page_ == Page::Crew && roomTab_ == 3 && draftStyle_ == boardStyle_ && draftBase_ == boardBase_ && draftStickers_ == placedStickers_) return;
    if (page_ != Page::Pin && page_ != Page::Credit && page_ != Page::Matching && page_ != Page::Caution
        && page_ != Page::BattleFormat && page_ != Page::Matchmake
        && page_ != Page::Saved && page_ != Page::GameEnd
        && page_ != Page::Songs && !(page_ == Page::Summary && activeCourse_))
        play(page_ == Page::Room && RoomPages[roomFocus_] == Page::Caution ? "room_flow/se_05_decide003_high.wav" : Decide);
    switch (page_) {
    case Page::Title: go(Page::Pin); break;
    case Page::BattleFormat: case Page::Matchmake: confirmBattleMatch(); break;
    case Page::ArenaLevel:
        if (now_ - entered_ >= render_.afpDuration("selection_ui", "window_select", "in")) {
            play(DifficultyClose);
            go(Page::Matching);
        }
        break;
    case Page::Pin: confirmEntry(); break;
    case Page::Room:
        if (RoomPages[roomFocus_] == Page::Caution) {
            roomDepartureAt_ = now_;
            navigator_.play(NavigatorCue::Depart, selectedCrew_, now_);
        } else if (RoomPages[roomFocus_] == Page::Crew) enter(Page::Crew);
        else go(RoomPages[roomFocus_]);
        break;
    case Page::Generator:
        if (generatorPhase_ >= 2) break;
        if (generatorPhase_ == 0) {
            if (packets_ < GeneratorPrice * generatorCount_) { notice("PACKET が不足しています"); break; }
            generatorPhase_ = 1;
            generatorFocus_ = 1;
            generatorAt_ = now_;
        } else if (generatorFocus_ == 1) generatorPhase_ = 0;
        else {
            // APIGENE7 volume 1: 26 bases + 136 stickers, 100 PACKET.
            // Missing source artwork is a failed request, never a charged blank reward.
            generatorPhase_ = 0;
            std::vector<int> drawn;
            generatorRewards_.clear();
            for (int i = 0; i < generatorCount_; ++i) {
                const int item = SDL_rand(162);
                const bool base = item < 26;
                const int id = base ? item + 1 : item - 25;
                const auto& catalog = base ? boardBases_ : boardStickers_;
                const auto found = std::find_if(catalog.begin(), catalog.end(), [=](const auto& row) { return row.id == id; });
                if (found == catalog.end()) break;
                generatorRewards_.emplace_back(base, found->image);
                drawn.push_back((base ? 23 : 24) * 10000 + id);
            }
            if (int(drawn.size()) != generatorCount_) {
                notice("アイテムの画像データがありません");
                break;
            }
            packets_ -= GeneratorPrice * generatorCount_;
            for (const int key : drawn)
                if (std::find(generatedParts_.begin(), generatedParts_.end(), key) == generatedParts_.end())
                    generatedParts_.push_back(key);
            generatorRewardIndex_ = 0;
            generatorPhase_ = 2;
            generatorAt_ = now_;
            saveProfile();
            play("generator_vii/roll.wav");
        }
        break;
    case Page::Valkyrie: notice("チケットがありません"); break;
    case Page::Crew:
        if (roomTab_ == 0) { startAfterSubscreen_ = true; back(); break; }
        if (roomTab_ == 2) {
            appealCard_ = draftCard_;
            saveProfile();
            navigator_.play(NavigatorCue::AppealCardSaved, selectedCrew_, now_);
            break;
        }
        if (roomTab_ == 3) {
            boardStyle_ = draftStyle_;
            boardBase_ = draftBase_;
            placedStickers_ = draftStickers_;
            saveProfile();
            break;
        }
        if (roomTab_ != 1) break;
        crewButton_ = 1;
        crewButtonAt_ = now_;
        selectedCrew_ = options_.crew = crewPreview_;
        saveProfile();
        break;
    case Page::Caution:
        startTrackSelection();
        break;
    case Page::Mode:
        if (!modePayments(modeIndex_).empty()) enter(Page::Credit);
        else notice("このモードは現在利用できません");
        break;
    case Page::Credit: {
        const auto offers = modePayments(modeIndex_);
        if (creditFocus_ == static_cast<int>(offers.size())) { paymentCanceled_ = true; paymentAcceptedAt_ = now_; play(EntryCloseLow); play(Decide); }
        else startSession(offers[creditFocus_]);
        break;
    }
    case Page::Skill: {
        const auto& group = skillGroups_[skillGroup_];
        activeCourse_ = group.courses[group.focus];
        go(Page::Matching);
        break;
    }
    case Page::Songs: confirmSong(); break;
    case Page::Matching:
        if (practiceExpired()) {
            go(sessionResults_.empty() ? Page::Saved : Page::Summary);
        } else if (!matchingGo_) {
            matchingGo_ = true;
            play("flow/se_01_short002_matching_ok.wav", .9f);
            go(Page::Stage);
        }
        break;
    case Page::Result: confirmResult(); break;
    case Page::Summary: confirmSummary(); break;
    case Page::Exit:
        exitDecidedAt_ = now_;
        if (continuing_) navigator_.play(exitFocus_ == 0 ? NavigatorCue::ContinueYes : NavigatorCue::ContinueNo,
                                         selectedCrew_, now_);
        else if (premiumExit()) play(EntryCloseLow);
        break;
    case Page::Saved:
        if (now_ - entered_ >= 4200) go(Page::GameEnd);
        break;
    case Page::GameEnd:
        if (now_ - entered_ >= 6500) go(Page::Title);
        break;
    case Page::Settings: confirmSettings(); break;
    case Page::Stage: break;
    }
}

void Cabinet::back() {
    if (page_ == Page::Songs) songPromptPending_ = false;
    if (page_==Page::Songs && (sortOpen_ || songConfirm_)) { closeSongOverlay(false); return; }
    if (page_ == Page::Songs && megamixLevels()) { backMegamix(); return; }
    if (cardFilterOpen_) { cardFilterOpen_ = false; return; }
    switch (page_) {
    case Page::Title: case Page::Stage: case Page::Saved: case Page::GameEnd: case Page::BattleFormat:
    case Page::ArenaLevel: return;
    case Page::Matchmake:
        if (battleMatch_.pad) toggleMatchPad();
        return;
    case Page::Pin:
        if (entryNext_) break;
        if (pinVerification_) {
            pinVerification_.reset();
            if (pinPhase_ == PinPhase::Verify) audio_.stopEffectLoop();
            go(Page::Title);
            break;
        }
        if (entryStep_ == EntryStep::Transfer || entryStep_ == EntryStep::Terms) advanceEntry(EntryStep::Registration);
        else if (entryStep_ == EntryStep::Name) eraseNameCharacter();
        else if (!entryAuthenticated_) go(Page::Title);
        break;
    case Page::Crew:
        commitCustomization();
        crewSwitchPending_ = selectedCrew_ != crewOnMain_;
        if (crewSwitchPending_) navigator_.play(NavigatorCue::Hidden, selectedCrew_, now_);
        else if (roomTab_ == 1 || roomTab_ == 2) navigator_.play(NavigatorCue::Silent, selectedCrew_, now_);
        crewLeavingAt_ = now_;
        break;
    case Page::Generator:
        if (generatorPhase_ >= 2) break;
        if (generatorPhase_ == 1) generatorPhase_ = 0;
        else go(Page::Room);
        break;
    case Page::Valkyrie: case Page::Skill: go(Page::Room); break;
    case Page::Caution: go(Page::Room); break;
    case Page::Mode: go(Page::Title); break;
    case Page::Credit:
        if (paymentAcceptedAt_ < 0) {
            paymentCanceled_ = true;
            paymentAcceptedAt_ = now_;
            play(EntryCloseLow);
        }
        break;
    case Page::Room: case Page::Songs:
        if (page_==Page::Songs && activeFolder_ >= 0) {
            wheel_=Wheel::Folder; wheelIndex_=std::max(0,activeFolder_); activeFolder_=-1;
            audio_.stopPreview(true); previewAt_=-1;
        } else if (page_==Page::Songs && folderGroup_!=FolderKind::All) {
            wheelIndex_ = folderIndex(folderGroup_, folderGroupValue_);
            activeFolder_ = -1;
            rebuildFolders();
        }
        else {
            continuing_ = false;
            exitReturn_ = page_;
            exitElapsed_ = now_ - entered_;
            exitFocus_ = 1;
            enter(Page::Exit);
        }
        break;
    case Page::Matching:
        if (arena_) {
            if (arena_->series.chooseLevel(track_)) go(Page::ArenaLevel);
        } else if (!activeCourse_) go(Page::Songs);
        else if (track_ == 1) go(Page::Skill);
        break;
    case Page::Result: confirm(); break;
    case Page::Summary:
        if (skillTitleAt_ < 0 && (skillBonusPhase_ == SkillBonusPhase::Pending ||
                                  skillBonusPhase_ == SkillBonusPhase::Done)) confirm();
        break;
    case Page::Exit: exitFocus_ = 1; confirm(); break;
    case Page::Settings:
        if (bindTarget_ >= 0) { bindTarget_ = -1; break; }
        if (optionPopup_ >= 0) { optionPopup_ = -1; break; }
        saveProfile();
        settingsLeavingAt_ = now_;
        play(Decide);
        resetInput();
        break;
    }
}

void Cabinet::rotate(int side, int steps) {
    if (!steps) return;
    if (page_ == Page::Songs) songPromptPending_ = false;
    if (page_==Page::Songs && songOverlayOutAt_>=0) return;
    if (page_ == Page::Songs && megamix_ && !sortOpen_ &&
        (megamixLevels() || (side == 1 && held_[FXL] && !megamix_->own.empty()))) {
        moveMegamix(side, steps);
        return;
    }
    if (page_==Page::Songs && sortOpen_) {
        if (side != 1) return;
        const int next=std::clamp(sortFocus_+steps,0,int(SongSorts.size())-1);
        if (next!=sortFocus_) { sortFocus_=next; play("menu/audio/cursor/se_04_cursor002_musicselect.wav"); }
        return;
    }
    if (page_==Page::Songs && songConfirm_) {
        const auto [begin, end] = chartRange(song(), activeFolderKind());
        const int next=std::clamp(chartIndex_+steps,begin,end-1);
        if (next!=chartIndex_) { chartIndex_=next; play("menu/audio/cursor/se_04_cursor003_difficulty.wav"); }
        return;
    }
    if (cardFilterOpen_) return;
    if ((page_ == Page::Crew && roomTab_ == 4) || (page_ == Page::Settings && playTab_ == 3)) {
        if (side == 0) {
            const int current = int(std::find(AchievementFolders.begin(), AchievementFolders.end(), achievementCategory_) - AchievementFolders.begin());
            const int index = wrap(current + steps, int(AchievementFolders.size()));
            achievementCategory_ = AchievementFolders[index];
            achievementCategoryOffset_ = std::clamp(index-3,0,int(AchievementFolders.size())-8);
            achievementOffset_ = 0;
        } else {
            const int count = int(std::count_if(achievements_.begin(), achievements_.end(), [&](const auto& a) { return a.category == achievementCategory_; }));
            achievementOffset_ = std::clamp(achievementOffset_ + steps, 0, std::max(0,count-8));
        }
        play(Cursor);
        return;
    }
    switch (page_) {
    case Page::Pin:
        if (entryNext_ || pinVerification_) return;
        if (entryStep_ == EntryStep::Name) {
            const int next = wrap(nameIndex_ + steps, int(NameCharacters.size()) + 2);
            if (next != nameIndex_) {
                nameIndex_ = next;
                audio_.sfx(NameCursor, twoDxGain(55), 1);
            }
            return;
        }
        else if (entryStep_ == EntryStep::Registration || entryStep_ == EntryStep::Terms) entryFocus_ = wrap(entryFocus_ + steps, 2);
        else if (entryStep_ == EntryStep::Pin) pinFocus_ = wrap(pinFocus_ + steps * (side == 0 ? 1 : 3), PinKeys.size());
        else return;
        break;
    case Page::Exit: exitFocus_ = wrap(exitFocus_ + steps, 2); break;
    case Page::Summary:
        if (skillTitleAt_ >= 0 && skillTitleDecidedAt_ < 0 &&
            now_ - skillTitleAt_ >= render_.afpDuration("skill_effects/windows", "win_skill_change", "in")) {
            const int focus = steps < 0 ? 0 : 1;
            if (focus != skillTitleFocus_) {
                skillTitleFocusAt_ = skillTitleFocus_ < 0 ? -1 : now_;
                skillTitleFocus_ = focus;
                play(SkillTitleCursor);
            }
        }
        return;
    case Page::Generator:
        if (generatorPhase_ == 0 && side == 0) {
            const int limit = std::clamp(packets_ / GeneratorPrice, 1, GeneratorBatchLimit);
            const int next = std::clamp(generatorCount_ + steps, 1, limit);
            if (next == generatorCount_) return;
            generatorCount_ = next;
        }
        else if (generatorPhase_ == 1 && side == 1) generatorFocus_ = wrap(generatorFocus_ + steps, 2);
        else return;
        break;
    case Page::Valkyrie: valkyrieVolume_ = wrap(valkyrieVolume_ - 1 + steps, 22) + 1; break;
    case Page::Room:
        if (!setRoomFocus(wrap(roomFocus_ + steps, static_cast<int>(RoomPages.size())))) return;
        break;
    case Page::Crew:
        if (roomTab_ == 1) {
            const auto& families = crewFamilies();
            const int family = crewFamilyIndex();
            if (side == 0 && families[family].styles.size() > 1) {
                const auto& styles = families[family].styles;
                const int current = int(std::find(styles.begin(), styles.end(), crewPreview_) - styles.begin());
                chooseCrew(styles[wrap(current + steps, int(styles.size()))]);
            } else {
                chooseCrew(families[wrap(family + steps, int(families.size()))].styles.front());
            }
        }
        else if (roomTab_ == 2 && !visibleCards_.empty()) {
            const auto current = std::find(visibleCards_.begin(), visibleCards_.end(), draftCard_);
            const int start = current != visibleCards_.end() ? int(current - visibleCards_.begin()) : steps > 0 ? -1 : 0;
            const int index = wrap(start + steps, int(visibleCards_.size()));
            draftCard_ = visibleCards_[index];
            cardOffset_ = index / 20 * 20;
            play(Cursor);
        } else if (roomTab_ == 3) {
            if (decorationTab_ == 0) draftStyle_ = wrap(draftStyle_ + steps, 2);
            else if (decorationTab_ == 1) {
                draftBase_ = wrap(draftBase_ + steps, int(boardBases_.size()));
                decorationOffset_ = draftBase_ / 2 * 2;
            } else {
                stickerFocus_ = wrap(stickerFocus_ + steps, int(boardStickers_.size()));
                decorationOffset_ = std::min(stickerFocus_ / 20 * 20, (int(boardStickers_.size()) - 1) / 5 * 5 - 15);
            }
            play(Cursor);
        }
        return;
    case Page::Mode: modeIndex_ = wrap(modeIndex_ + steps, ModeCount); break;
    case Page::Matchmake: voteArena(steps > 0); return;
    case Page::ArenaLevel: selectArenaLevel(arena_->chart + steps); return;
    case Page::BattleFormat: chooseBattleFormat(steps > 0, true); return;
    case Page::Skill: {
        if (now_ - entered_ < skillReadyMs_) return;
        // 180551d69 / 180551eaf: course and level both stop at their respective ends.
        auto& group = skillGroups_[skillGroup_];
        auto& focus = side == 0 ? skillGroup_ : group.focus;
        const int count = int(side == 0 ? skillGroups_.size() : group.courses.size());
        const int next = std::clamp(focus + steps, 0, count - 1);
        if (next == focus) return;
        skillPreviousGroup_ = skillGroup_;
        skillPreviousRow_ = group.focus;
        skillMovedAt_ = now_;
        focus = next;
        if (side == 0)
            audio_.sfx("skill_effects/audio/s103_music_select_level_cursor.wav", twoDxGain(78), 1);
        else
            play(Cursor);
        return;
    }
    case Page::Credit:
        if (paymentAcceptedAt_ >= 0) return;
        creditFocus_ = std::clamp(creditFocus_ + steps, 0, static_cast<int>(modePayments(modeIndex_).size()));
        break;
    case Page::Songs:
        if (side==0 && wheel_==Wheel::Songs) {
            if (visibleCharts_[songIndex_] < 0) {
                const auto [begin, end] = chartRange(song(), activeFolderKind());
                chartIndex_ = std::clamp(chartIndex_ + steps, begin, end - 1);
                if (!exChallengeFolder()) {
                    preferredChart_ = chartIndex_;
                    if (sort_ == 3 || sort_ == 5 || sort_ == 6) rebuildSongs();
                }
            }
        } else {
            if (held_[FXL] || held_[FXR]) { steps=steps>0?3:-3; fxCombined_=true; }
            moveSongList(steps);
        }
        break;
    case Page::Matching:
        if (held_[Start]) {
            startUsed_ = true;
            adjust(Option::Speed, steps);
        }
        break;
    case Page::Settings:
        if (playTab_ == 2) {
            if (!searchMatches_.empty()) searchFocus_ = std::clamp(searchFocus_ + steps, 0, int(searchMatches_.size()) - 1);
            play("menu/audio/cursor/se_04_cursor005_submonitor2.wav");
            return;
        }
        if (playTab_ != 1) return;
        if (settingsTab_ == SettingsTab::Controller) {
            if (side == 0 && bindTarget_ < 0)
                bindingFocus_ = wrap(bindingFocus_ + steps, BindingControlCount + 1);
            else return;
            break;
        }
        if (side == 0) {
            optionFocus_ = wrap(optionFocus_ + steps, ControllerTabFocus + 1);
            optionPopup_ = -1;
        } else if (optionFocus_ != ControllerTabFocus) adjust(static_cast<Option>(optionFocus_), steps);
        else return;
        break;
    default: return;
    }
    play(page_ == Page::Mode || page_ == Page::Credit ? "menu/audio/cursor/se_04_cursor001_modeselect.wav"
        : page_ == Page::Songs ? (side == 0 && wheel_ == Wheel::Songs
            ? "menu/audio/cursor/se_04_cursor003_difficulty.wav" : "menu/audio/cursor/se_04_cursor002_musicselect.wav")
        : page_ == Page::Settings ? "menu/audio/cursor/se_04_cursor005_submonitor2.wav" : Cursor);
}

} // namespace sdvx
