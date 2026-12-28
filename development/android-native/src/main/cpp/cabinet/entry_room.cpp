#include "cabinet/cabinet.h"
#include "platform/android.h"
#include "crew/catalog.h"
#include "cabinet/common.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>

namespace sdvx {

using namespace cabinet_detail;

namespace {
constexpr double EntryConfirmHold = 180000. / 120, PaymentNoticeTime = 600000. / 120;
// In the NABLA recording, entry13 starts at 74.052 s and the connect window closes at 74.482 s.
constexpr double EntryLoadingVoiceHold = 430;
constexpr auto NameDecide = "entry_original/audio/s21_name_entry_decide.wav";
constexpr auto NameCancel = "entry_original/audio/s23_name_entry_cancel.wav";
constexpr auto NameEnd = "entry_original/audio/s24_name_entry_end.wav";
} // namespace

std::string_view Cabinet::entryMovie() const {
    switch (entryStep_) {
    case EntryStep::CardRead:
    case EntryStep::Loading: return "win_connect";
    case EntryStep::Registration: return "entry_03";
    case EntryStep::Transfer: return "entry_03_02";
    case EntryStep::Terms: return "entry_04";
    case EntryStep::Pin: return "entry_07";
    case EntryStep::Code: return "entry_06";
    case EntryStep::Name: return "entry_09";
    case EntryStep::Profile: return "entry_02_id";
    case EntryStep::PaymentCheck: return "win_paseli_gray";
    case EntryStep::PaymentNotice: return "win_paseli_yellow";
    case EntryStep::ModeSelect: break;
    }
    return "";
}

std::string_view Cabinet::entryFolder() const {
    switch (entryStep_) {
    case EntryStep::CardRead:
    case EntryStep::Loading: return "entry_wait";
    case EntryStep::Profile: return "entry_profile";
    case EntryStep::PaymentCheck:
    case EntryStep::PaymentNotice: return "entry_checkin";
    default: return "entry_original";
    }
}

void Cabinet::entryStep(EntryStep next) {
    entryStep_ = next;
    entryAt_ = now_;
    entryNext_.reset();
    entryOutAt_ = -1;
    entryFocus_ = 0;
    resetInput();
    if (next == EntryStep::Name) nameIndex_ = 0;
    if (next == EntryStep::Loading) {
        entryProfileReady_ = false;
        entryLoadingVoiceAt_ = -1;
        refreshBlasterPass();
    }
    if (next != EntryStep::PaymentNotice)
        play(next == EntryStep::CardRead || next == EntryStep::Loading ? EntryOpenLow : EntryOpenHigh);
    if (next == EntryStep::CardRead) navigator_.play(NavigatorCue::PinAccepted, selectedCrew_, now_);
    else if (next == EntryStep::Pin && pinPhase_ == PinPhase::Verify) {
        pinCountdown_ = static_cast<int>(PinTime / 1000);
        // 1804deaa0 queues bank index 13 when the PIN window opens.
        navigator_.enqueue(NavigatorCue::PinPrompt, now_);
    }
}

void Cabinet::advanceEntry(EntryStep next) {
    if (entryNext_) return;
    entryNext_ = next;
    entryOutAt_ = now_ + (entryStep_ == EntryStep::Registration ? 420 : 0);
    resetInput();
    play(entryStep_ == EntryStep::CardRead || entryStep_ == EntryStep::Loading ? EntryCloseLow : EntryCloseHigh);
}

void Cabinet::confirmEntry() {
    if (entryStep_ != EntryStep::Pin &&
        (entryNext_ || now_ - entryAt_ < render_.afpDuration(entryFolder(), entryMovie(), "in"))) return;
    switch (entryStep_) {
    case EntryStep::Registration: advanceEntry(entryFocus_ ? EntryStep::Transfer : EntryStep::Terms); break;
    case EntryStep::Transfer: advanceEntry(EntryStep::Registration); break;
    case EntryStep::Terms: advanceEntry(entryFocus_ ? EntryStep::Registration : EntryStep::Pin); break;
    case EntryStep::Pin:
        if (entryAuthenticated_) advanceEntry(entryNeedsName_ ? EntryStep::Code : EntryStep::Loading);
        else enterPinKey(pinFocus_);
        return;
    case EntryStep::Code: advanceEntry(EntryStep::Name); break;
    case EntryStep::Name:
        if (nameIndex_ == int(NameCharacters.size())) {
            eraseNameCharacter();
        } else if (nameIndex_ == int(NameCharacters.size()) + 1) {
            if (draftName_.find_first_not_of(' ') == std::string::npos) return;
            playerName_ = draftName_;
            entryNeedsName_ = false;
            saveProfile();
            play(NameEnd, twoDxGain(83));
            advanceEntry(EntryStep::Loading);
        } else if (draftName_.size() < 8) {
            draftName_ += NameCharacters[nameIndex_];
            if (draftName_.size() == 8) nameIndex_ = int(NameCharacters.size()) + 1;
            audio_.sfx(NameDecide, twoDxGain(88), 1);
        }
        return;
    case EntryStep::CardRead:
    case EntryStep::Loading:
    case EntryStep::PaymentCheck:
    case EntryStep::ModeSelect: return;
    case EntryStep::Profile: advanceEntry(EntryStep::PaymentCheck); break;
    case EntryStep::PaymentNotice: advanceEntry(EntryStep::ModeSelect); return;
    }
    play(Decide);
}

void Cabinet::eraseNameCharacter() {
    if (draftName_.empty()) return;
    draftName_.pop_back();
    audio_.sfx(NameCancel, twoDxGain(58), 1);
}

void Cabinet::enterPinKey(int index) {
    if (entryStep_ != EntryStep::Pin || entryNext_ || pinVerification_ || entryAuthenticated_ || cardId_.empty()
        || now_ - entryAt_ < render_.afpDuration(entryFolder(), entryMovie(), "in")) return;
    pinFocus_ = index;
    pinError_.clear();
    audio_.sfx(PinInput, twoDxGain(78), 1);
    if (index == 11) {
        if (!pin_.empty()) pin_.pop_back();
        return;
    }
    pin_.append(PinKeys[index].substr(0, 4 - pin_.size()));
    if (pin_.size() < 4) return;
    if (pinPhase_ == PinPhase::Create) {
        pendingPin_ = pin_;
        pinPhase_ = PinPhase::Repeat;
    } else if (pinPhase_ == PinPhase::Repeat && pin_ != pendingPin_) {
        pendingPin_.clear();
        pinPhase_ = PinPhase::Create;
        pinError_ = "入力が一致しません。もう一度設定してください";
    } else {
        pinVerificationAt_ = now_;
        if (pinPhase_ == PinPhase::Verify) {
            audio_.startEffectLoop("entry_original/audio/s221_general_waiting_loop_02.wav", twoDxGain(94), 28620);
            navigator_.play(NavigatorCue::PinChecking, selectedCrew_, now_);
        }
        pinVerification_ = submitLocalPin(pin_);
    }
    pin_.clear();
}

void Cabinet::updateEntry(bool modeModelReady) {
    if (pinVerification_) {
        if (pinVerification_->wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        const bool accepted = pinVerification_->get();
        pinVerification_.reset();
        if (pinPhase_ == PinPhase::Verify) {
            audio_.stopEffectLoop();
            const float gainDb = accepted ? -5.3984375f : -6.09765625f;
            play(accepted ? "entry_original/audio/se_01_short003.wav" : "entry_original/audio/se_01_short004.wav",
                 std::pow(10.f, gainDb / 20.f));
        }
        const auto elapsedCheck = now_ - pinVerificationAt_;
        // Verification stays on the settled PIN panel, with its timeout paused.
        entered_ += elapsedCheck;
        entryAt_ += elapsedCheck;
        if (accepted) {
            pinVerificationAt_ = now_;
            pendingPin_.clear();
            entryAuthenticated_ = true;
            saveProfile();
            if (pinPhase_ == PinPhase::Verify) navigator_.play(NavigatorCue::PinAccepted, selectedCrew_, now_);
        } else {
            pinError_ = pinPhase_ == PinPhase::Verify ? "暗証番号が違います" : "暗証番号を保存できませんでした";
            navigator_.play(pinPhase_ == PinPhase::Verify ? NavigatorCue::PinRejected : NavigatorCue::Silent,
                            selectedCrew_, now_);
        }
        return;
    }
    if (entryNext_) {
        const auto out = render_.afpDuration(entryFolder(), entryMovie(), "out");
        if (now_ - entryOutAt_ >= out) {
            const auto next = *entryNext_;
            if (next == EntryStep::ModeSelect) {
                if (modeModelReady) enter(Page::Mode);
                return;
            }
            entryStep(next);
        }
        return;
    }
    const double age = now_ - entryAt_;
    if (entryStep_ == EntryStep::Pin && pinPhase_ == PinPhase::Verify && !entryAuthenticated_) {
        const int remaining = static_cast<int>(std::ceil(std::max(0., PinTime - age) / 1000));
        if (remaining != pinCountdown_) {
            pinCountdown_ = remaining;
            if (remaining <= 10) audio_.sfx("entry_original/audio/s205_timer_countdown.wav", twoDxGain(109), 1);
        }
    }
    if (entryStep_ == EntryStep::CardRead && age >= EntryConfirmHold)
        advanceEntry(pinPhase_ == PinPhase::Create ? EntryStep::Registration : EntryStep::Pin);
    // 1804deaa0 uses the 180-tick confirmation gate in 18030b6a0.
    else if (entryStep_ == EntryStep::Pin && entryAuthenticated_ && now_ - pinVerificationAt_ >= EntryConfirmHold)
        advanceEntry(entryNeedsName_ ? EntryStep::Code : EntryStep::Loading);
    else if (entryStep_ == EntryStep::Loading && entryProfileReady_) {
        if (entryLoadingVoiceAt_ < 0) {
            if (age >= render_.afpDuration(entryFolder(), entryMovie(), "in") && navigator_.readyForVoice()) {
                entryLoadingVoiceAt_ = now_;
                navigator_.play(NavigatorCue::EntryLoading, selectedCrew_, now_);
            }
        } else if (now_ - entryLoadingVoiceAt_ >= EntryLoadingVoiceHold) {
            advanceEntry(EntryStep::Profile);
        }
    }
    else if (entryStep_ == EntryStep::Profile && age >= 10000) confirmEntry();
    // The local balance is already available when the gray check-in window settles.
    else if (entryStep_ == EntryStep::PaymentCheck && age >= render_.afpDuration(entryFolder(), entryMovie(), "in") + 100)
        entryStep(EntryStep::PaymentNotice);
    else if (entryStep_ == EntryStep::PaymentNotice && age >= PaymentNoticeTime)
        advanceEntry(EntryStep::ModeSelect);
    else if (!entryAuthenticated_ && age >= (entryNeedsName_ ? 180000 : PinTime)) go(Page::Title);
}

bool Cabinet::setRoomFocus(int focus) {
    if (roomFocus_ == focus) return false;
    roomFocus_ = focus;
    return true;
}

void Cabinet::chooseCrew(int index) {
    if (crewPreview_ == index) return;
    crewPreview_ = index;
    keepCrewVisible();
    crewChangedAt_ = now_;
    play(Cursor);
}

int Cabinet::crewFamilyIndex() const {
    const auto& families = crewFamilies();
    const int id = crewInfo(crewPreview_).id;
    return int(std::find_if(families.begin(), families.end(),
                            [id](const auto& family) { return family.id == id; }) - families.begin());
}

void Cabinet::keepCrewVisible() {
    const int row = crewFamilyIndex() / 5 * 5;
    const int last = std::max(0, (int(crewFamilies().size()) - 1) / 5 * 5 - 20);
    crewOffset_ = std::clamp(crewOffset_, std::max(0, row - 20), std::min(row, last));
}

void Cabinet::cancelCrew() {
    if (roomTab_ == 2) {
        if (draftCard_ == appealCard_) return;
        draftCard_ = appealCard_;
        play(Decide);
        return;
    }
    if (roomTab_ == 3) {
        if (draftStyle_ == boardStyle_ && draftBase_ == boardBase_ && draftStickers_ == placedStickers_) return;
        draftStyle_ = boardStyle_;
        draftBase_ = boardBase_;
        draftStickers_ = placedStickers_;
        activeSticker_ = -1;
        stickerDragging_ = false;
        play(Decide);
        return;
    }
    if (crewPreview_ == selectedCrew_) return;
    play(Decide);
    crewButton_ = 0;
    crewButtonAt_ = now_;
    crewPreview_ = selectedCrew_;
    keepCrewVisible();
    crewChangedAt_ = now_;
}

void Cabinet::commitCustomization() {
    if (crewInfo(crewPreview_).installed) selectedCrew_ = options_.crew = crewPreview_;
    appealCard_ = draftCard_;
    boardStyle_ = draftStyle_;
    boardBase_ = draftBase_;
    saveProfile();
}

bool Cabinet::stickerFits(const PlacedSticker& sticker, const std::vector<PlacedSticker>& placed, int ignored) const {
    const auto& art = boardStickers_[sticker.index];
    if (sticker.column < 0 || sticker.row < 0 || sticker.column > StickerColumns - art.columns
        || sticker.row > StickerRows - art.rows) return false;
    for (int i = 0; i < int(placed.size()); ++i) {
        const auto& other = placed[i];
        const auto& otherArt = boardStickers_[other.index];
        if (i != ignored && sticker.column < other.column + otherArt.columns && other.column < sticker.column + art.columns
            && sticker.row < other.row + otherArt.rows && other.row < sticker.row + art.rows) return false;
    }
    return true;
}

void Cabinet::placeSticker(int index) {
    stickerFocus_ = index;
    const auto& art = boardStickers_[index];
    for (int row = 0; row <= StickerRows - art.rows; ++row) {
        for (int column = 0; column <= StickerColumns - art.columns; ++column) {
            const PlacedSticker placement{index, column, row};
            if (!stickerFits(placement, draftStickers_)) continue;
            activeSticker_ = int(draftStickers_.size());
            draftStickers_.push_back(placement);
            play(Cursor);
            return;
        }
    }
}

void Cabinet::removeSticker() {
    if (activeSticker_ < 0) return;
    draftStickers_.erase(draftStickers_.begin() + activeSticker_);
    activeSticker_ = int(draftStickers_.size()) - 1;
    stickerDragging_ = false;
    play(Decide);
}

void Cabinet::updateAchievements() {
    constexpr std::array<std::string_view, 10> grades{"s","aaa_plus","aaa","aa_plus","aa","a_plus","a","b","c","d"};
    constexpr std::array achievementLampRank{0, 1, 2, 2, 2, 3, 4, 5};
    // 1805eb9be counts registered chart bits, not distinct song IDs.
    int obtained = 0;
    for (const auto& [id, target] : blasterTargets_) obtained += std::popcount(unsigned(target.obtained));
    for (auto& achievement : achievements_) {
        const auto& metric = achievement.metric;
        int progress = 0;
        if (metric == "plays") progress = playCount_;
        else if (metric == "today") progress = todayPlays_;
        else if (metric == "days") progress = playDays_;
        else if (metric == "day_chain") progress = dayChain_;
        else if (metric == "week_chain") progress = weekChain_;
        else if (metric == "parts") progress = int(boardBases_.size() + boardStickers_.size());
        else if (metric == "blaster") progress = obtained;
        else if (metric == "lamp" || metric == "grade") {
            for (const auto& [key, record] : records_) {
                if (metric == "lamp") progress += achievementLampRank[lampRank(record.outcome)] >= achievement.parameter;
                else progress += std::find(grades.begin(), grades.end(), record.grade) - grades.begin() <= achievement.parameter;
            }
        } else if (metric == "level") {
            for (const auto& song : songs_) for (const auto& chart : song.charts)
                if (chart.track.level / 10 == achievement.parameter && lampRank(record(chart.track).outcome) >= 2) ++progress;
        }
        achievement.progress = std::min(progress, achievement.goal);
    }
}

bool Cabinet::achievementReady(const Achievement& achievement) const {
    return achievement.progress >= achievement.goal
        && std::find(claimedAchievements_.begin(), claimedAchievements_.end(), achievement.id) == claimedAchievements_.end()
        && (!achievement.prerequisite || std::find(claimedAchievements_.begin(), claimedAchievements_.end(), achievement.prerequisite) != claimedAchievements_.end());
}

void Cabinet::claimAchievement(int index) {
    std::vector<int> claimed;
    int packets = 0, blocks = 0, titles = 0;
    for (int row = 0; row < int(achievements_.size()); ++row) {
        auto& achievement = achievements_[row];
        if ((index < 0 ? achievement.category != achievementCategory_ : row != index)
            || !achievementReady(achievement)) continue;
        claimed.push_back(achievement.id);
        if (achievement.rewardType == 0) { blocks_ += achievement.reward; blocks += achievement.reward; }
        else if (achievement.rewardType == 2) { packets_ += achievement.reward; packets += achievement.reward; }
        else if (achievement.rewardType == 1) { earnedTitles_.push_back(achievement.reward); ++titles; }
    }
    if (claimed.empty()) return;
    claimedAchievements_.insert(claimedAchievements_.end(), claimed.begin(), claimed.end());
    saveProfile();
    achievementPopupAt_ = now_;
    achievementRewardText_.clear();
    for(const auto& reward:std::array<std::pair<int,std::string_view>,3>{{{packets,"PACKET"},{blocks,"BLOCK"},{titles,"アピール称号"}}}) {
        if (!reward.first) continue;
        if (!achievementRewardText_.empty()) achievementRewardText_+=" / ";
        achievementRewardText_+=std::to_string(reward.first)+" "+std::string(reward.second);
    }
    achievementRewardText_ += " をGETしました";
    play(index < 0 ? "menu/audio/se_01_short004_achievement_all.wav"
                   : "menu/audio/se_01_short003_achievement.wav");
}

void Cabinet::rebuildCards() {
    visibleCards_.clear();
    const int genres = cardFilter_ & CardGenreMask;
    const int series = cardFilter_ & CardSeriesMask;
    for (int i = 0; i < int(appealCards_.size()); ++i) {
        const auto& card = appealCards_[i];
        if ((genres && !(card.filterMask & genres)) || (series && !(card.filterMask & series))) continue;
        if (favoriteCardsOnly_ && std::find(favoriteCards_.begin(), favoriteCards_.end(), card.id) == favoriteCards_.end()) continue;
        visibleCards_.push_back(i);
    }
    const auto selected = std::find(visibleCards_.begin(), visibleCards_.end(), draftCard_);
    const int lastPage = std::max(0, (int(visibleCards_.size()) - 1) / 5 * 5 - 15);
    cardOffset_ = selected == visibleCards_.end() ? 0 : std::min(int(selected - visibleCards_.begin()) / 20 * 20, lastPage);
}

std::string_view Cabinet::roomPageName() const {
    return std::array{"myroom_home", "myroom_crew", "myroom_apica", "myroom_plate", "page_achievement"}[roomTab_];
}

void Cabinet::switchRoomTab(int tab) {
    if (roomTab_ == tab) return;
    const int previousTab = roomTab_;
    cardFilterOpen_ = false;
    if (selectedCrew_ != crewPreview_ && crewInfo(crewPreview_).installed) {
        selectedCrew_ = options_.crew = crewPreview_;
        saveProfile();
    }
    roomTab_ = tab;
    if (tab == 1) navigator_.play(NavigatorCue::CrewSelect, selectedCrew_, now_);
    else if (tab == 2) navigator_.play(NavigatorCue::AppealCardSelect, selectedCrew_, now_);
    else if (previousTab == 1 || previousTab == 2) navigator_.play(NavigatorCue::Silent, selectedCrew_, now_);
    entered_ = now_;
    resetInput();
    play("menu/audio/cursor/se_04_cursor004_submonitor1.wav");
}

} // namespace sdvx
