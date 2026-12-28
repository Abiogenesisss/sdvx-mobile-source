#include "cabinet/cabinet.h"
#include "cabinet/common.h"

#include <SDL3/SDL_stdinc.h>
#include <algorithm>

namespace sdvx {

using namespace cabinet_detail;

namespace {
constexpr auto CountMove = "result_force/audio/s151_result_score_move.wav";
constexpr auto CountEnd = "result_force/audio/s152_result_score_decide.wav";
constexpr auto SkillRateMove = "skill_effects/audio/achievement-move.wav";
} // namespace

const Cabinet::SkillRecord& Cabinet::skillRecord(const Course& course) const {
    static const SkillRecord unplayed;
    const auto it = skillRecords_.find(course.key());
    return it == skillRecords_.end() ? unplayed : it->second;
}

int Cabinet::skillFrame(int level) const {
    if (level == 0) return 0;
    // CRecordDatabase::0x1803519d0 uses the server's season_new_flg per level.
    const int threshold = level <= 9 ? 13000 : level == 10 ? 15000 : level == 11 ? 16000 : 17000;
    bool currentClear = false, allCleared = true, allQualified = true;
    for (const auto& course : courses_) {
        if (course.level != level) continue;
        const auto& best = skillRecord(course);
        currentClear |= course.isNew && best.lamp >= 2;
        allCleared &= best.lamp >= 2;
        allQualified &= best.achievement >= threshold;
    }
    return !currentClear ? 0 : allQualified ? 3 : allCleared ? 2 : 1;
}

void Cabinet::finishSkillCourse() {
    const auto& course = courses_[*activeCourse_];
    const int count = static_cast<int>(course.tracks.size());
    // 1805f58e0/1805f5fd0 use the weakest result and the full course maximum.
    SkillRecord run;
    run.lamp = 4;
    int cleared = 0;
    for (const auto& [selection, result] : sessionResults_) {
        run.score += result.score;
        if (stageOptions_.exScore) run.exScore += result.exScore;
        constexpr std::array lamps{0, 1, 2, 2, 2, 3, 4, 4};
        const int lamp = lamps[lampRank(result.outcome)];
        run.lamp = std::min(run.lamp, lamp);
        cleared += lamp >= 2;
    }
    const int average = run.score / count;
    run.grade = scoreGrade(average);
    // 1805f59e0 stores hundredths of a percent. Failure uses the song clock,
    // not the PERMISSIVE gauge, which has already reached zero.
    if (cleared == count) {
        const float excess = std::clamp((average - 9000000) * .000001f, 0.f, 1.f);
        run.achievement = int((1.f + excess) * 10000.f);
    } else {
        run.lamp = 1;
        run.achievement = std::min(9999, int((cleared + float(result_.progress)) * 10000.f / count));
    }
    skillResult_ = run;
    if (result_.cancelled || result_.autoPlay) return;
    auto& best = skillRecords_[course.key()];
    best.score = std::max(best.score, run.score);
    best.exScore = std::max(best.exScore, run.exScore);
    best.grade = std::max(best.grade, run.grade);
    best.lamp = std::max(best.lamp, run.lamp);
    best.achievement = std::max(best.achievement, run.achievement);
    if (!skillPassed()) return;
    skillLevel_ = std::max(skillLevel_, course.level);
    skillFrame_ = skillFrame(skillLevel_);
    skillPanelChanged_ = skillLevel_ != skillLevelBefore_ || skillFrame_ != skillFrameBefore_;
}

std::string_view Cabinet::skillResultIntro() const {
    return skillPassed() ? "in_success" : "in_fail";
}

int Cabinet::skillBonusRemaining(int amount) const {
    if (amount <= 0) return 0;
    // 1802fbdb0/1802fb6c0: integer increments with a 60-update target.
    const int interval = std::max(1, 60 / amount);
    const int step = std::max(1, amount / 60);
    const int updates = static_cast<int>((now_ - skillBonusAt_) * .12);
    return std::max(0, amount - (updates / interval) * step);
}

void Cabinet::finishSummaryCount() {
    summaryCountDone_ = true;
    if (summaryCountPlaying_) {
        summaryCountPlaying_ = false;
        audio_.stopEffectLoop();
        play(CountEnd, twoDxGain(43));
    }
    if (!activeCourse_) play("result_force/audio/total_info.wav");
}

void Cabinet::prepareSkillSelection() {
    // 1802b101f: access to a type-1 course depends on the player's current skill level.
    skillGroups_.clear();
    skillGroup_ = 0;
    for (int index = 0; index < int(courses_.size()); ++index) {
        const auto& course = courses_[index];
        if (course.type == 1 && skillLevel_ < course.level - 1) continue;
        // 18034c423 / 1802b1061 / 1802b1212: each group initially focuses its last course.
        int key = 14;
        if (course.type == 0 || course.type == 1) {
            if (course.level >= 1 && course.level <= 12) key = course.level;
        } else if (course.type == 3) key = 13;
        else if (course.seasonId == 7 || course.seasonId == 8) key = 15;
        auto group = std::ranges::lower_bound(skillGroups_, key, {}, &SkillGroup::key);
        if (group == skillGroups_.end() || group->key != key)
            group = skillGroups_.insert(group, SkillGroup{key, {}});
        group->focus = int(group->courses.size());
        group->courses.push_back(index);
    }
}

void Cabinet::startResultForce() {
    forceAt_ = now_;
    play(forceEffect_ == 3 ? "result_force/audio/class.wav" : "result_force/audio/plus.wav");
    navigator_.play(forceEffect_ == 3 ? NavigatorCue::ForceClassUp
        : forceEffect_ == 2 ? NavigatorCue::ForceLevelUp : NavigatorCue::ForceIncrease, selectedCrew_, now_);
}

bool Cabinet::updateResults(double elapsed) {
    if (page_ == Page::Result && !forceDone_) {
        if (forceAt_ < 0 && !resultVoicePending()) startResultForce();
        if (forceAt_ >= 0) {
            if (forceEffect_ == 2 && !forceLevelSound_ && now_ - forceAt_ >= 1250) {
                forceLevelSound_ = true;
                play("result_force/audio/level.wav");
            }
            const double duration = forceEffect_ == 3 ? 652000./120 : forceEffect_ == 2 ? 2000 : 146000./120;
            if (now_ - forceAt_ >= duration) forceDone_ = true;
        }
    }
    if (page_ == Page::Result && forceDone_ && !resultVoicePending() && resultRewardsAt_ < 0 &&
        elapsed >= render_.afpDuration("result_original", "result_all_default", "in"))
        resultRewardsAt_ = now_;
    if (page_ == Page::Result && blasterUnlock_ && resultRewardsAt_ >= 0) {
        auto& window = *blasterUnlock_;
        if (window.opened < 0) {
            if (!navigator_.readyForVoice()) return true;
            window.opened = now_;
            play(EntryOpenLow);
            // 18025d5d5 uses 13_system slot 5 for INF/XCD and 3 or 4 for regular charts.
            const auto cue = (window.mask & (1 << 3)) ? NavigatorCue::EffectUnlocked
                : SDL_rand(2) ? NavigatorCue::MusicUnlockedAlt : NavigatorCue::MusicUnlocked;
            navigator_.play(cue, selectedCrew_, now_);
        } else if (window.closing >= 0) {
            if (now_ - window.closing >= render_.afpDuration("blaster", "win_music_unlock", "out"))
                blasterUnlock_.reset();
        } else if (now_ - window.opened >= render_.afpDuration("blaster", "win_music_unlock", "in") + 4000) {
            confirm();
        }
        return true;
    }
    if (page_ == Page::Summary && arena_) {
        if (arena_->announceAt >= 0 && elapsed >= arena_->announceAt) {
            navigator_.play(arenaResultCue(4, arena_->series.board.ranks[0], false), selectedCrew_, now_);
            arena_->announceAt = -1;
        }
    } else if (page_ == Page::Summary) {
        const double resultAge = elapsed - skillResultIntroMs_;
        if (activeCourse_ && !skillPassed() && !skillFailureSpoken_ && resultAge >= 0) {
            skillFailureSpoken_ = true;
            navigator_.enqueue(NavigatorCue::SkillFailed, now_);
        }
        if (skillPanelChanged_ && !skillChangePlayed_ && resultAge >= skillChangeAt_) {
            skillChangePlayed_ = true;
            if (skillLevel_ > skillLevelBefore_) navigator_.enqueue(NavigatorCue::SkillLevelUp, now_);
            play("skill_effects/audio/skill-change.wav", 1.122018f);
        }
        if (skillPanelChanged_ && !skillChangeEndPlayed_ && resultAge >= skillChangeEnd_) {
            skillChangeEndPlayed_ = true;
            play("skill_effects/audio/skill-change-end.wav");
        }
        // 1802fecf0–2fef32: on either side of the count the original waits 333 ms.
        const double countAge = resultAge - skillChangeEnd_ - 333;
        if (activeCourse_ && skillRateDoneAt_ < 0 && countAge >= 0) {
            const int target = skillResult_.achievement / 100;
            const int step = target >= 100 ? 3 : 2;
            if (skillRateShown_ < 0 && target) {
                if (skillPassed()) audio_.startEffectLoop(CountMove, twoDxGain(48));
                else play(SkillRateMove, twoDxGain(50));
            }
            skillRateShown_ = std::min(target, (1 + int(countAge * .12)) * step);
            if (skillRateShown_ == target) {
                if (target) {
                    if (skillPassed()) audio_.stopEffectLoop();
                    else audio_.stopSample(SkillRateMove);
                }
                play(CountEnd, twoDxGain(43));
                skillRateDoneAt_ = now_;
            }
        }
        if (!summaryCountDone_) {
            if (resultAge >= 2200) {
                finishSummaryCount();
            } else if (!summaryCountPlaying_ && (sessionPackets_ || sessionBlocks_) &&
                       resultAge >= render_.afpDuration("total_result", "total_all", "in")) {
                audio_.startEffectLoop(CountMove, twoDxGain(48));
                summaryCountPlaying_ = true;
            }
        }
        if (activeCourse_ && (skillRateDoneAt_ < 0 || now_ - skillRateDoneAt_ < 333)) return true;
        if (activeCourse_ && skillPassed() && !skillTitleHandled_ && summaryCountDone_) {
            skillTitleHandled_ = true;
            const auto& course = courses_[*activeCourse_];
            if (skillTitle_ == 0) {
                skillTitle_ = course.nameId;
                saveProfile();
            } else if (skillTitle_ != course.nameId || skillLevelBefore_ != skillLevel_) {
                skillTitleAt_ = now_;
                skillTitleFocus_ = -1;
            }
        }
        if (skillTitleAt_ >= 0) {
            if (skillTitleDecidedAt_ < 0) {
                const double windowIntro = render_.afpDuration("skill_effects/windows", "win_skill_change", "in");
                if (now_ - skillTitleAt_ >= windowIntro + SkillTitleTime) confirm();
            } else if (
                now_ - skillTitleDecidedAt_ >= render_.afpDuration("session_dialog", "yes_no", "decide_yes")
                    + render_.afpDuration("skill_effects/windows", "win_skill_change", "out")) {
                skillTitleAt_ = -1;
            }
            if (skillTitleAt_ >= 0) return true;
        }
        if (activeCourse_ && skillPassed() && skillTitleHandled_ && skillBonusPhase_ == SkillBonusPhase::Pending) {
            const auto& course = courses_[*activeCourse_];
            const auto key = std::pair{course.seasonId, course.id};
            if (std::find(clearedSkillCourses_.begin(), clearedSkillCourses_.end(), key) != clearedSkillCourses_.end()) {
                skillBonusPhase_ = SkillBonusPhase::Done;
            } else {
                // 1805b0040/1805b0570: the default award is indexed by previously
                // cleared courses in this season, and requires a new clear.
                const auto cleared = std::count_if(clearedSkillCourses_.begin(), clearedSkillCourses_.end(),
                    [&](const auto& record) { return record.first == course.seasonId; });
                skillBonus_ = std::array{512, 256, 128}[std::min<decltype(cleared)>(cleared, 2)];
                skillBonusPhase_ = SkillBonusPhase::Waiting;
                skillBonusAt_ = now_;
                play("skill_effects/audio/bonus-in.wav", .707946f);
            }
        }
        const double bonusAge = now_ - skillBonusAt_;
        switch (skillBonusPhase_) {
        case SkillBonusPhase::Waiting:
            if (bonusAge >= render_.afpDuration("skill_effects/windows", "win_skill_bonus", "in") + SkillBonusWait) confirm();
            return true;
        case SkillBonusPhase::Counting:
            if (!skillBonusRemaining(skillBonus_) && !skillBonusRemaining(skillBonusPackets_) &&
                !skillBonusRemaining(skillBonusBlocks_)) {
                audio_.stopEffectLoop();
                play(CountEnd, twoDxGain(43));
                skillBonusPhase_ = SkillBonusPhase::Ready;
                skillBonusAt_ = now_;
            }
            return true;
        case SkillBonusPhase::Ready:
            if (bonusAge >= SkillBonusResultWait) confirm();
            return true;
        case SkillBonusPhase::Closing:
            if (bonusAge >= render_.afpDuration("skill_effects/windows", "win_skill_bonus", "out")) {
                skillBonusPhase_ = SkillBonusPhase::Done;
                confirm();
            }
            return true;
        default: break;
        }
    }
    if (page_ == Page::Result && resultRetryAt_ >= 0 && !practiceExpired()
        && now_ - resultRetryAt_ >= PremiumRetryHoldMs) {
        resultRetryAt_ = -1;
        go(Page::Matching);
        return true;
    }
    return false;
}

void Cabinet::confirmResult() {
    if (blasterUnlock_ && blasterUnlock_->opened >= 0) {
        if (blasterUnlock_->closing < 0 &&
            now_ - blasterUnlock_->opened >= render_.afpDuration("blaster", "win_music_unlock", "in")) {
            blasterUnlock_->closing = now_;
            play(EntryCloseLow);
        }
        return;
    }
    if (resultVoicePending()) {
        if (navigator_.celebratingResult()) {
            if (!forceDone_) startResultForce();
            else navigator_.play(NavigatorCue::Silent, selectedCrew_, now_);
        }
        return;
    }
    if (!forceDone_) {
        if (forceAt_ < 0) {
            startResultForce();
            return;
        }
        forceDone_ = true;
        navigator_.play(NavigatorCue::Silent, selectedCrew_, now_);
        return;
    }
    if (blasterUnlock_) return;
    if (arena_) {
        go(Page::Summary);
    } else if (activeCourse_) {
        if (lower(result_.outcome) == "crash" || track_ == static_cast<int>(courses_[*activeCourse_].tracks.size())) {
            go(Page::Summary);
        } else {
            ++track_;
            go(Page::Matching);
        }
    // 180354e46 grants BLASTER its EX TRACK before checking the last lamp.
    } else if (track_ == 3 && (sessionType_ == StartType::Blaster ||
               (sessionType_ == StartType::Standard && !result_.autoPlay && lampRank(result_.outcome) >= lampRank("comp")))) {
        ++track_;
        go(Page::Songs, true);
    } else if (practiceExpired() || (sessionType_ != StartType::Premium && track_ >= 3)
        || (sessionType_ == StartType::Light && lower(result_.outcome) == "crash")) go(Page::Summary);
    else {
        ++track_;
        go(Page::Songs, true);
    }
}

void Cabinet::confirmSummary() {
    if (arena_ && now_ - entered_ < arena_->boardDelay) {
        arena_->boardDelay = now_ - entered_;
        arena_->announceAt = -1;
        return;
    }
    if (skillTitleAt_ >= 0) {
        if (skillTitleDecidedAt_ >= 0 ||
            now_ - skillTitleAt_ < render_.afpDuration("skill_effects/windows", "win_skill_change", "in")) return;
        skillTitleDecidedAt_ = now_;
        if (skillTitleFocus_ == 0) {
            skillTitle_ = courses_[*activeCourse_].nameId;
            saveProfile();
        }
        play("skill_effects/audio/title-decide.wav");
        return;
    }
    if (activeCourse_) {
        if (skillRateDoneAt_ < 0 || now_ - skillRateDoneAt_ < 333) return;
        if (skillPassed()) {
            if (skillBonusPhase_ == SkillBonusPhase::Waiting) {
                if (now_ - skillBonusAt_ < render_.afpDuration("skill_effects/windows", "win_skill_bonus", "in")) return;
                const auto& course = courses_[*activeCourse_];
                clearedSkillCourses_.emplace_back(course.seasonId, course.id);
                skillBonusPackets_ = std::min(skillBonus_, 99999999 - packets_);
                skillBonusBlocks_ = std::min(skillBonus_, 99999999 - blocks_);
                packets_ += skillBonusPackets_;
                blocks_ += skillBonusBlocks_;
                sessionPackets_ += skillBonusPackets_;
                sessionBlocks_ += skillBonusBlocks_;
                saveProfile();
                audio_.startEffectLoop(CountMove, twoDxGain(48));
                skillBonusPhase_ = SkillBonusPhase::Counting;
                skillBonusAt_ = now_;
                return;
            }
            if (skillBonusPhase_ == SkillBonusPhase::Ready) {
                skillBonusPhase_ = SkillBonusPhase::Closing;
                skillBonusAt_ = now_;
                play("skill_effects/audio/bonus-out.wav");
                return;
            }
            if (skillBonusPhase_ != SkillBonusPhase::Done) return;
        }
    }
    if (!summaryCountDone_) {
        finishSummaryCount();
        return;
    }
    if (arena_ && track_ < 4) {
        ++track_;
        beginArenaRound();
        return;
    }
    practiceUntil_ = 0;
    continuing_ = true;
    exitFocus_ = 1;
    go(Page::Exit);
}

} // namespace sdvx
