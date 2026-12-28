#include "cabinet/cabinet.h"
#include "platform/android.h"
#include "cabinet/rewards.h"
#include "cabinet/common.h"

#include <SDL3/SDL_log.h>
#include <algorithm>

namespace sdvx {

using namespace cabinet_detail;

void Cabinet::credit() {
    if (credits_ < 99) {
        ++credits_;
        play("flow/coin.wav", 1);
    }
}

std::span<const Cabinet::PaymentOffer> Cabinet::modePayments(int mode) {
    // 180252610 lists the rows and 180254bd0 resolves the price event.
    // The local cabinet uses the recorded rates and keeps network-only modes as previews.
    static constexpr std::array normal{
        PaymentOffer{"6_pay_text_01a", 206, true, StartType::Light},
        PaymentOffer{"6_pay_text_01b", 267, true, StartType::Standard},
        PaymentOffer{"6_pay_text_01a", 2, false, StartType::Light}
    };
    static constexpr std::array skill{
        PaymentOffer{"6_pay_text_01a", 206, true, StartType::Skill},
        PaymentOffer{"6_pay_text_01b", 267, true, StartType::Skill},
        PaymentOffer{"6_pay_text_01a", 2, false, StartType::Skill}
    };
    static constexpr std::array premium{PaymentOffer{"6_pay_text_01e", 411, true, StartType::Premium}};
    static constexpr std::array blaster{PaymentOffer{"6_pay_text_01d", 411, true, StartType::Blaster}};
    static constexpr std::array megamix{
        PaymentOffer{"6_pay_text_01f", 206, true, StartType::Megamix},
        PaymentOffer{"6_pay_text_01f", 2, false, StartType::Megamix}
    };
    static constexpr std::array arena{
        PaymentOffer{"6_pay_text_01h", 206, true, StartType::ArenaLight},
        PaymentOffer{"6_pay_text_01h", 267, true, StartType::ArenaStandard},
        PaymentOffer{"6_pay_text_01h", 2, false, StartType::ArenaLight}
    };
    static constexpr std::array single{
        PaymentOffer{"6_pay_text_01h", 206, true, std::nullopt},
        PaymentOffer{"6_pay_text_01h", 267, true, std::nullopt},
        PaymentOffer{"6_pay_text_01h", 2, false, std::nullopt}
    };
    switch (mode) {
    case BlasterMode: return blaster;
    case SkillMode: return skill;
    case PremiumMode: return premium;
    case NormalMode: return normal;
    case MegamixMode: return megamix;
    case ArenaMode: return arena;
    case 7: return single;
    default: return {};
    }
}

void Cabinet::startSession(const PaymentOffer& offer) {
    if (!offer.session) {
        notice("このモードは現在利用できません");
        return;
    }
    int& balance = offer.paseli ? paseli_ : credits_;
    if (balance < offer.price) {
        notice(offer.paseli ? "PASELI が不足しています" : "CREDIT が不足しています");
        return;
    }
    megamix_.reset();
    if (*offer.session == StartType::Megamix && !prepareMegamix()) return;
    balance -= offer.price;
    ++playCount_;
    const auto day = localDay(), week = (day + 3) / 7;
    if (day != lastPlayDay_) {
        dayChain_ = day == lastPlayDay_ + 1 ? dayChain_ + 1 : 1;
        ++playDays_;
        todayPlays_ = 0;
        lastPlayDay_ = day;
    }
    if (week != lastPlayWeek_) {
        weekChain_ = week == lastPlayWeek_ + 1 ? weekChain_ + 1 : 1;
        lastPlayWeek_ = week;
    }
    ++todayPlays_;
    updateAchievements();
    saveProfile();
    sessionType_ = *offer.session;
    arena_.reset();
    battleMatch_ = {};
    if (battleMode()) {
        render_.queueAfp("megamix/match", "paseli_credit", "page_change");
        render_.queueAfp("megamix/match", "page_arena", "in");
        render_.queueAfp("megamix/match", "cursor_02", "in");
    }
    sessionPaidWithPaseli_ = offer.paseli;
    paymentReceiptPrice_ = offer.paseli ? offer.price : 0;
    track_ = megamix_ ? 3 : 1;
    activeCourse_.reset();
    skillLevelBefore_ = skillLevel_;
    skillTitleBefore_ = skillTitle_;
    skillFrameBefore_ = skillFrame_;
    skillPanelChanged_ = false;
    skillResult_ = {};
    practiceUntil_ = 0;
    sessionResults_.clear();
    sessionPackets_ = sessionBlocks_ = 0;
    if (sessionType_ == StartType::Blaster && continuing_ && !exChallengeFolder()) {
        // Continuing from an EX TRACK keeps the previous list and its focus.
        songFoldersDirty_ = true;
    } else {
        wheel_ = Wheel::Songs;
        rebuildFolders();
        activeFolder_ = 0;
        rebuildSongs();
        if (sessionType_ == StartType::Blaster) {
            wheel_ = Wheel::Folder;
            activeFolder_ = -1;
            wheelIndex_ = 0;
        }
    }
    play(Decide);
    SDL_Log("SDVX session started type=%d credits=%d", static_cast<int>(sessionType_), credits_);
    paymentAcceptedAt_ = now_;
    play(EntryCloseLow);
    resetInput();
}

double Cabinet::paymentMenuEnd() const {
    // 18025aa56 leaves the arena payment step after 20 ticks. The payment
    // frame stays on screen for the following page of the same component.
    return paymentAcceptedAt_ + (battleMode() && !paymentCanceled_ ? 20 * 1000. / 120
        : render_.afpDuration("payment", "paseli_credit", "out"));
}

double Cabinet::paymentModeOutAt() const {
    if (paymentAcceptedAt_ < 0 || paymentCanceled_) return -1;
    if (paymentReceiptPrice_ == 0) return paymentMenuEnd();
    if (paymentReceiptOutAt_ < 0) return -1;
    return paymentReceiptOutAt_ + render_.afpDuration("entry_checkin", "win_paseli_green", "out");
}

bool Cabinet::canEndPremium() const {
    return page_ == Page::Songs && sessionType_ == StartType::Premium && practiceUntil_ > now_
        && !transition_ && !sortOpen_ && !songConfirm_;
}

bool Cabinet::premiumExit() const {
    return page_ == Page::Exit && !continuing_ && exitReturn_ == Page::Songs && sessionType_ == StartType::Premium;
}

void Cabinet::requestPremiumExit() {
    continuing_ = false;
    exitReturn_ = Page::Songs;
    exitElapsed_ = now_ - entered_;
    exitFocus_ = 1;
    enter(Page::Exit);
    play(EntryOpenLow);
}

void Cabinet::updatePayment() {
    if (now_ < paymentMenuEnd()) return;
    if (paymentCanceled_) {
        enter(Page::Mode);
        return;
    }
    if (paymentReceiptPrice_ > 0) {
        if (paymentReceiptAt_ < 0) {
            paymentReceiptAt_ = now_;
            play("payment/audio/paseli-ok.wav");
        } else if (paymentReceiptOutAt_ < 0 && now_ - paymentReceiptAt_ >= PaymentReceiptTime) {
            paymentReceiptOutAt_ = now_;
            play(EntryCloseLow);
        }
    }
    const double modeOutAt = paymentModeOutAt();
    if (battleMode() && modeOutAt >= 0 && now_ >= modeOutAt && !battleMatch_.modeOut) {
        battleMatch_.modeOut = true;
        play("megamix/match/sound/mode-out.wav", .7079458f);
    }
    if (modeOutAt >= 0 && now_ - modeOutAt >= render_.afpDuration("mode_flow", "mode_current", "out"))
        enter(battleMode() ? Page::BattleFormat : Page::Room);
}

std::optional<Selection> Cabinet::takeSelection() {
    auto next = std::move(pendingSelection_);
    pendingSelection_.reset();
    return next;
}

const Selection* Cabinet::stagePreparation() {
    const bool matching = page_ == Page::Matching
        || (page_ == Page::Settings && settingsReturn_ == Page::Matching);
    if (transition_ ? transition_->kind != TransitionKind::NextArea : !matching) return nullptr;

    // Matching can change the chart options. Keep the roll chosen at NEXT AREA.
    const auto seed = stageOptions_.randomSeed;
    stageOptions_ = options_;
    stageOptions_.randomSeed = seed;
    stageOptions_.trackNumber = track_;
    stageOptions_.practiceUntil = practiceUntil_;
    stageOptions_.autoRetry &= sessionType_ == StartType::Premium;
    if (activeCourse_) {
        stageOptions_.courseTracks = static_cast<int>(courses_[*activeCourse_].tracks.size());
        // 1805f65f0 supplies the previous result's unrounded rate to 1804b3750.
        stageOptions_.permissiveRate = track_ == 1 ? 1 : sessionResults_.back().result.gauge;
        stageOptions_.excessive = stageOptions_.ultra = stageOptions_.ars =
            stageOptions_.sCritical = stageOptions_.autoPlay = false;
    }
    if (lightStart()) {
        stageOptions_.ultra = stageOptions_.ars = stageOptions_.sCritical = stageOptions_.exScore = false;
    }
    if (megamix_) {
        stageOptions_.excessive = stageOptions_.ultra = stageOptions_.ars = false;
        stageOptions_.sCritical = stageOptions_.exScore = false;
    }
    if (arenaUltimate()) stageOptions_.sCritical = stageOptions_.exScore = true;
    return &stageTrack();
}

bool Cabinet::stageTransition() const {
    return transition_ && transition_->next == Page::Stage;
}

bool Cabinet::stageDepartureComplete(double nowMs) const {
    return !matchingDeparture() || nowMs - transition_->started >= transition_->inMs;
}

bool Cabinet::stageClosing(double nowMs) const {
    return page_ == Page::Stage && transition_ && transition_->phase == TransitionPhase::Covering
        && nowMs < transition_->started + transition_->inMs + transition_->holdMs;
}

void Cabinet::stageLoaded(double nowMs) {
    if (!stageTransition() || transition_->phase != TransitionPhase::WaitingForStage) return;
    auto& shutter = *transition_;
    shutter.phase = TransitionPhase::Opening;
    if (shutter.kind == TransitionKind::MatchingOut) {
        shutter.holdMs = nowMs - shutter.started;
        play("flow/se_08_big02_matching_ready2.wav");
        return;
    }
    shutter.started = nowMs - shutter.inMs - shutter.holdMs;
    if (shutter.kind == TransitionKind::NextArea) {
        enter(Page::Stage);
        return;
    }
    play(ShutterOut);
}

void Cabinet::applyStageOptions(const PlayOptions& options) {
    const bool retryChanged = sessionType_ == StartType::Premium && options_.autoRetry != options.autoRetry;
    const bool buttonsChanged = megamix_ && options_.megamixButtons != options.megamixButtons;
    if (options_.speed == options.speed && options_.displayOffset == options.displayOffset
        && options_.judgmentOffset == options.judgmentOffset && options_.fineTiming == options.fineTiming &&
        !retryChanged && !buttonsChanged) return;
    if (buttonsChanged) options_.megamixButtons = stageOptions_.megamixButtons = options.megamixButtons;
    options_.speed = stageOptions_.speed = options.speed;
    options_.displayOffset = stageOptions_.displayOffset = options.displayOffset;
    options_.judgmentOffset = stageOptions_.judgmentOffset = options.judgmentOffset;
    options_.fineTiming = stageOptions_.fineTiming = options.fineTiming;
    if (sessionType_ == StartType::Premium) options_.autoRetry = stageOptions_.autoRetry = options.autoRetry;
    saveProfile();
}

void Cabinet::stageFinished(const Result& result, double nowMs) {
    // A stage hands its result over once, before the closing shutter starts.
    if (page_ != Page::Stage || transition_) return;
    now_ = nowMs;
    if (result.cancelled) {
        if (arena_) {
            // The committed round owns the same song and opponents after a cancellation.
            go(arena_->series.chooseLevel(track_) ? Page::ArenaLevel : Page::Matching);
            return;
        }
        if (activeCourse_) {
            result_ = result;
            finishSkillCourse();
            go(Page::Summary);
        } else go(practiceExpired() ? (sessionResults_.empty() ? Page::Saved : Page::Summary) : Page::Songs);
        return;
    }
    result_ = result;
    if (megamix_) {
        // The twelve excerpts have no individual clear lamps, best scores or VOLFORCE.
        if (!result.autoPlay) {
            // 1805f8d64, mode 7, reward 0x1c. Pay once for the match.
            sessionBlocks_ = 400;
            blocks_ += sessionBlocks_;
            updateAchievements();
        }
        megamix_->labelsReady = false;
        saveProfile();
        go(Page::Summary);
        return;
    }
    resultBlasterBefore_ = blasterEnergy_;
    const auto& track = chart().track;
    const auto previous = record(track);
    previousBest_ = previous.score;
    forceBefore_ = totalForce();
    forceAt_ = -1;
    forceLevelSound_ = false;
    resultShine_ = {};
    resultGradeSound_ = {};
    // 1803ad6d0 compares the stored grade against the threshold of the new grade.
    constexpr std::array<std::string_view, 3> grades{"s", "aaa_plus", "aaa"};
    constexpr std::array<std::string_view, 3> shines{"shining_s", "shining_aaa_plus", "shining_aaa"};
    constexpr std::array<std::string_view, 3> sounds{
        "result_original/audio/se_06_rank001_s.wav",
        "result_original/audio/se_06_rank002_aaa_plus.wav",
        "result_original/audio/se_06_rank003_aaa.wav",
    };
    const auto rank = std::find(grades.begin(), grades.end(), result.grade);
    if (rank < std::find(grades.begin(), grades.end(), previous.grade)) {
        const auto index = rank - grades.begin();
        resultShine_ = shines[index];
        resultGradeSound_ = sounds[index];
        render_.queueAfp("result_grade", resultShine_, resultShineClip());
    }
    if (result.autoPlay) {
        resultChangedLamp_ = false;
        resultBlocks_ = {};
    } else {
        auto& best = records_[keyFor(track)];
        const std::string_view lamp = result.outcome != "comp" ? std::string_view(result.outcome)
            : result.ultra ? "comp_ultra" : result.excessive ? "comp_ex" : "comp";
        resultChangedLamp_ = lampRank(lamp) > lampRank(best.outcome);
        if (result.score >= previousBest_) {
            best.score = result.score;
            best.grade = result.grade;
        }
        if (lampRank(lamp) >= lampRank(best.outcome)) best.outcome = lamp;
        best.force = std::max(best.force, chartForce(track.level, result));
        const auto radar = playerRadar(chart(), result.score, result.exScore, result.maxExScore);
        for (int axis = 0; axis < int(radar.size()); ++axis)
            best.radar[axis] = std::max(best.radar[axis], radar[axis]);
        resultBlocks_ = stageBlocks(track.level, result, sessionPaidWithPaseli_, 99999999 - blocks_);
        blocks_ += resultBlocks_.total();
        sessionBlocks_ += resultBlocks_.total();
        // 1805f8810: four seats pay 400 BLOCK once, after a fully manual series.
        if (arena_ && track_ == 4 && std::ranges::none_of(sessionResults_, [](const auto& row) { return row.result.autoPlay; })) {
            const int bonus = std::clamp(99999999 - blocks_, 0, 400);
            blocks_ += bonus;
            sessionBlocks_ += bonus;
        }
        if (blasterFolder()) {
            // Commit a reserved STANDARD charge with the manual result. Backing
            // out of MATCHING, cancelling a stage and AUTO never spend a charge.
            if (sessionType_ == StartType::Standard) resultBlasterBefore_ = blasterEnergy_ = 0;
            auto& target = blasterTargets_.at(track.id);
            // 1805f4420 and 1805eb5a0. Count attempts across difficulties and
            // keep these optional challenges independent of the open song library.
            ++target.plays;
            int award = 0;
            if (target.plays >= target.limit) award = target.mask;
            else if (lampRank(result.outcome) >= lampRank("comp") || (blasterPassActive() && !result.grade.empty()))
                award = target.mask & ((2 << chart().musicType) - 1);
            if (const int added = award & ~target.obtained) {
                target.obtained |= added;
                blasterUnlock_.emplace(BlasterUnlock{added});
                render_.queueAfp("blaster", "win_music_unlock", "in");
            }
        }
        if (showsBlasterEnergy())
            blasterEnergy_ = std::min(MaxBlasterEnergy, blasterEnergy_ + 867 * (blasterPassActive() ? 2 : 1));
        if (exTrack() && exChallengeFolder() && lampRank(result.outcome) >= lampRank("comp"))
            exChallengeUnlocks_[song().challenge] = chartIndex_ + 1;
        songFoldersDirty_ = true;
        updateAchievements();
    }
    forceAfter_ = result.autoPlay ? forceBefore_ : totalForce();
    forceEffect_ = forceEffect(forceBefore_, forceAfter_);
    forceDone_ = forceEffect_ == 0;
    if (arena_) {
        arena_->series.finish(result.arenaScores, result.arenaExScores);
        render_.queueAfp("arena/result", "result_all_arena", "in");
        if (track_ == 4) render_.queueAfp("arena/result", arena_->finale(), "in");
    }
    sessionResults_.push_back({track, result});
    if (!result.autoPlay) {
        if (activeCourse_ && (result.outcome == "crash" || sessionResults_.size() == courses_[*activeCourse_].tracks.size()))
            finishSkillCourse();
        saveProfile();
    }
    go(Page::Result);
}

} // namespace sdvx
