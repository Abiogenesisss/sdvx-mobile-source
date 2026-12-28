#include "cabinet/cabinet.h"
#include "cabinet/rewards.h"
#include "graphics/widgets.h"
#include "cabinet/views/layout.h"

#include <RmlUi/Core.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <numeric>
#include <tuple>

namespace sdvx {

using namespace view_detail;

void Cabinet::drawSkill(double elapsed) {
    render_.afp("skill_selector", "bg_skill", "normal", elapsed, true);
    if (elapsed < skillIntroMs_) {
        render_.afp("skill_effects", "in_skill_sel", "in", elapsed);
        return;
    }
    const double age = elapsed - skillIntroMs_;
    // 1802b52d2–5454 moves toward the target by the current speed, then subtracts 0.5 each tick.
    const auto move = [](int from, int to, float speed, int& ticks) {
        while (ticks > 0 && from != to) {
            --ticks;
            const int distance = std::abs(to - from);
            from = int(from + (to > from ? speed : -speed));
            speed -= .5f;
            if (distance < speed) return to;
        }
        return from;
    };
    int groupIndex = skillGroup_, shift = 0;
    const double entranceDuration = render_.afpDuration("skill_selector", "big_frame", "in");
    double entrance = -1;
    const double moveAge = now_ - skillMovedAt_;
    // The longer 1770-pixel exit takes 12 ticks at the group speed, a vertical step at most four.
    const bool changingLevel = skillPreviousGroup_ != skillGroup_;
    const bool movingRow = skillMovedAt_ >= 0 && !changingLevel && moveAge < 4000. / 120;
    if (skillMovedAt_ >= 0 && changingLevel && moveAge < 12000. / 120 + entranceDuration) {
        // 1802b37c4 / 1802b33e5: outgoing and incoming cards use opposite edges.
        int ticks = int(moveAge * .12);
        const bool higher = skillGroup_ > skillPreviousGroup_;
        const int edge = higher ? -1230 : 1770;
        const int outgoing = move(540, edge, 160, ticks);
        if (outgoing != edge) {
            groupIndex = skillPreviousGroup_;
            shift = outgoing - 540;
            entrance = -1;
        } else {
            entrance = ticks * (1000. / 120);
            shift = move(higher ? 1770 : -1230, 540, 160, ticks) - 540;
        }
    } else if (skillMovedAt_ < 0 && skillIntroMs_ > 0 && age < entranceDuration) {
        entrance = age;
        int ticks = int(entrance * .12);
        shift = move(1770, 540, 80, ticks) - 540;
    }
    const auto& group = skillGroups_[groupIndex];
    const auto& selected = courses_[group.courses[group.focus]];
    field("course-set", selected.set);
    // 1802b2490 / 1802b2695: only the five slots around the focus in this level can be visible.
    constexpr std::array centers{446, 668, 960, 1255, 1477};
    constexpr std::array grades{"no", "d", "c", "b", "a", "a_plus", "aa", "aa_plus", "aaa", "aaa_plus"};
    constexpr std::array marks{"mark_no", "mark_crash", "mark_comp"};
    const int frame = skillFrame(selected.level);
    for (int slot = 0; slot < 5; ++slot) {
        const int index = group.focus + slot - 2;
        if (index < 0 || index >= int(group.courses.size())) continue;
        const auto& course = courses_[group.courses[index]];
        const auto& best = skillRecord(course);
        const bool current = slot == 2;
        int center = centers[slot];
        if (movingRow) {
            const int previous = slot + (group.focus > skillPreviousRow_ ? 1 : -1);
            int ticks = int(moveAge * .12);
            if (previous >= 0 && previous < 5) center = move(centers[previous], center, 80, ticks);
        }
        const float x = (current ? 30.f : 85.f) + shift, y = center - (current ? 185.f : 120.f);
        const auto& first = songs_[course.tracks.front().first].charts[course.tracks.front().second].track;
        // 1802b4a0c / 1802b671f: mask_usr covers the jacket and tracks of a locked course.
        Bindings bindings{{"jacket", first.asset(first.jacket)}, {"mask_usr", ""}};
        for (int i = 0; i < 4; ++i) bindings["level_" + std::to_string(i + 1)] = i < int(course.tracks.size())
            ? "song_row/level_small_" + lower(songs_[course.tracks[i].first].charts[course.tracks[i].second].track.label) + ".png" : "";
        bindings["grade"] = best.lamp < 3 ? std::string("skill_selector/") + marks[best.lamp] + ".png" : "";
        bindings["past_grade"] = best.grade == 10 ? "" : best.grade == 0 ? "skill_selector/grade_no.png"
            : std::string("result_original/grade_") + grades[best.grade] + ".png";
        bindings["past_status"] = best.lamp == 0 ? "skill_selector/usr_no_b.png"
            : best.lamp == 1 ? "skill_selector/usr_failed_b.png" : "";
        if (!options_.exScore) bindings["total_ex_usr"] = "";
        int score = best.score, ex = best.exScore, rate = best.achievement / 100;
        for (int i = 0; i < 8; ++i) {
            auto& digit = bindings["score_" + std::to_string(i)];
            digit.path = "total_result/num_score_" + std::to_string(score % 10) + ".png";
            digit.tint.a = best.lamp ? 1.f : .15f;
            score /= 10;
            if (i < 5 && options_.exScore) {
                auto& extra = bindings["ex_" + std::to_string(i)];
                extra.path = "result_original/num_score_small_" + std::to_string(ex % 10) + ".png";
                extra.tint.a = digit.tint.a;
                ex /= 10;
            }
            if (i < 3) {
                bindings["rate_" + std::to_string(2 - i)] = i && rate == 0 ? ""
                    : "total_result/num_score_" + std::to_string(rate % 10) + ".png";
                rate /= 10;
            }
        }
        const auto movie = current ? "big_frame" : "small_frame";
        const bool entering = entrance >= 0 && entrance < entranceDuration;
        render_.afp("skill_selector", movie, entering ? "in" : "in_end", entering ? entrance : 0, false,
                    {x, y, current ? 1020.f : 910.f, current ? 370.f : 240.f}, bindings);
        if (entering) continue;
        const float scale = current ? .7f : .46f;
        drawSkillPanel(render_, course.level, course.nameId, {x + (current ? 137.f : 122.f) - 150 * scale,
            y + (current ? 72.f : 44.f) - 85 * scale, 300 * scale, 170 * scale}, frame);
        const auto lamp = [&](const char* name, float cx, float cy, float size) {
            render_.afp("skill_selector", name, "loop", age, true, {x+cx-size/2, y+cy-size/2, size, size});
        };
        if (best.lamp >= 2)
            lamp("usr_clear_b", current ? 136 : 122, current ? 219 : 143, scale * 300);
        if (best.lamp >= 3)
            lamp(best.lamp == 3 ? "usr_uc" : "usr_p", current ? 900 : 831, current ? 279 : 200, current ? 90 : 60);
        if (best.grade == 10)
            lamp("usr_sps", current ? 967 : 871, current ? 279 : 200, current ? 90 : 60);
        if (current) {
            // 1802b66e3–66ff: the gauge consumes whole percent and caps at 100.
            const int fill = int(std::min(best.achievement / 100, 100) * .01f * 280 + .5f);
            render_.afp("skill_effects", "gauge_achievement", "0_per", fill * (1000. / 120), false,
                        {x + 296, y + 306, 280, 10});
        }
        if (document_) {
            auto& row = *document_->GetElementById("course-labels")->GetChild(slot);
            if (uiBounds(row).y != y || uiBounds(row).x != x) {
                uiPixels(row, Rml::PropertyId::Left, x);
                uiPixels(row, Rml::PropertyId::Top, y);
                uiDirty_ = true;
            }
        }
        rowField("course-labels", slot, 0, course.name);
        for (int track = 0; track < int(course.tracks.size()); ++track) {
            const auto& data = songs_[course.tracks[track].first].charts[course.tracks[track].second].track;
            rowField("course-labels", slot, track + 1, data.title);
            level(data.level, {x + (current ? 361.f : 292.f), y + (current ? 91.f : 58.f) + track * (current ? 37 : 30), 55, 22}, true);
        }
    }
    footer();
    ap("menu", "cmn_title", "in_end", 0, 0, 0);
    const bool titleIn = skillIntroMs_ > 0 && age < render_.afpDuration("skill_selector", "titletext_skill_analyzer", "in");
    ap("skill_selector", "titletext_skill_analyzer", titleIn ? "in" : "in_end", 0, HeaderTextY, titleIn ? age : 0);
    ap("skill_selector", "operation_skill_analyzer", "operation_01", 0, 1785, 0);
    if (elapsed < skillReadyMs_) {
        flushLabels();
        render_.afp("skill_effects", "in_skill_sel", "tail", age);
    }
}

void Cabinet::drawSkillBonus() {
    const double age = now_ - skillBonusAt_;
    const double intro = render_.afpDuration("skill_effects/windows", "win_skill_bonus", "in");
    const bool opening = skillBonusPhase_ == SkillBonusPhase::Waiting && age < intro;
    const bool closing = skillBonusPhase_ == SkillBonusPhase::Closing;
    int amount = skillBonusPhase_ == SkillBonusPhase::Waiting ? skillBonus_ :
        skillBonusPhase_ == SkillBonusPhase::Counting ? skillBonusRemaining(skillBonus_) : 0;
    Bindings digits;
    for (int digit = 1; digit <= 5; ++digit) {
        auto& binding = digits["bonus_" + std::to_string(digit)];
        binding.path = "skill_effects/windows/num_stamp_bonus_" + std::to_string(amount % 10) + ".png";
        if (digit > 1 && amount == 0) binding.tint = ScoreLeadingZero;
        amount /= 10;
    }
    render_.afp("skill_effects/windows", "win_skill_bonus", opening ? "in" : closing ? "out" : "in_end", age, false,
                Screen, digits);
}

void Cabinet::drawSkillTitleChange() {
    const double age = now_ - skillTitleAt_;
    const double intro = render_.afpDuration("skill_effects/windows", "win_skill_change", "in");
    const double decision = now_ - skillTitleDecidedAt_;
    const bool deciding = skillTitleDecidedAt_ >= 0;
    const double decisionLength = render_.afpDuration("session_dialog", "yes_no", "decide_yes");
    const bool closing = deciding && decision >= decisionLength;
    const int proposed = courses_[*activeCourse_].nameId;
    constexpr auto question = "runtime/skill-question";
    constexpr auto choice = "runtime/skill-choice";
    if (!render_.imageSize(question).x) {
        render_.captureImage(question, 1080, 50, [&] {
            render_.text("このスキルネームに変更しますか？", 540, 32, 22, White, TextAlign::Center, 1080, TextFont::MaruGothicW4);
        });
    }
    render_.captureImage(choice, 1080, 68, [&] {
        const auto focusClip = skillTitleFocus_ == 0 ? "no_yes" : "yes_no";
        const double focusAge = now_ - skillTitleFocusAt_;
        if (deciding)
            ap("session_dialog", "yes_no", skillTitleFocus_ == 0 ? "decide_yes" : "decide_no", 0, 0, decision);
        else if (skillTitleFocus_ < 0)
            ap("skill_effects/windows", "yes_no", "notselect_loop", 0, 0, age, true);
        else if (skillTitleFocusAt_ >= 0 && focusAge < render_.afpDuration("skill_effects/windows", "yes_no", focusClip))
            ap("skill_effects/windows", "yes_no", focusClip, 0, 0, focusAge);
        else
            ap("session_dialog", "yes_no", skillTitleFocus_ == 0 ? "yes_loop" : "no_loop", 0, 0, age - intro, true);
    });
    // 1802ffbb0 / 1802ffc22 look up the frame before and after this run at the retained level.
    const int previousFrame = skillLevelBefore_ == skillLevel_ ? skillFrameBefore_ : 0;
    render_.afp("skill_effects/windows", "win_skill_change", closing ? "out" : age < intro ? "in" : "in_end",
                closing ? decision - decisionLength : age, false, Screen,
                {{"before",skillPanelBinding(render_, skillLevel_, skillTitleBefore_, previousFrame)},
                 {"after",skillPanelBinding(render_, skillLevel_, proposed, skillFrame_)},
                 {"question",ImageBinding{question,{0,50,1080,-50},{0,0,1080,50}}},
                 {"choice",ImageBinding{choice,{0,68,1080,-68},{-238,0,1080,68}}}});
}

void Cabinet::drawBlasterUnlock() {
    flushLabels();
    auto& window = *blasterUnlock_;
    const auto& track = sessionResults_.back().selection;
    constexpr auto atlas = "runtime/blaster-unlock";
    constexpr int height = 320;
    if (!window.artReady) {
        render_.captureImage(atlas, 500, height, [&] {
            const auto label = [&](std::string_view text, float y) {
                render_.text(text, 2, y + 2, 22, {0,0,0,1}, TextAlign::Left, 496, TextFont::MaruGothicW4);
                render_.text(text, 0, y, 22, White, TextAlign::Left, 496, TextFont::MaruGothicW4);
            };
            label(track.title, 23);
            label("新しい楽曲がインプットされました", 83);
            float top = 120;
            for (const auto& entry : song().charts) {
                if (!(window.mask & (1 << entry.musicType))) continue;
                drawHorizontalLevel(render_, entry.track, {0, top, 200, 50}, .75f);
                top += 50;
            }
        });
        window.artReady = true;
    }
    Bindings fields{{"jacket", track.asset(track.jacket)},
                    {"title", ImageBinding{atlas, {0,height,500,-30}}},
                    {"message", ImageBinding{atlas, {0,height-30,500,-90}}}};
    int slot = 0;
    for (const auto& entry : song().charts) {
        if (!(window.mask & (1 << entry.musicType))) continue;
        const float bottom = height - 120.f - 50 * slot;
        fields["diff_" + std::to_string(++slot)] = ImageBinding{atlas, {0,bottom,200,-50}};
    }
    while (slot < 4) fields["diff_" + std::to_string(++slot)] = "";
    const bool leaving = window.closing >= 0;
    const auto age = now_ - (leaving ? window.closing : window.opened);
    const auto clip = leaving ? "out" : age < render_.afpDuration("blaster", "win_music_unlock", "in") ? "in" : "in_end";
    render_.afp("blaster", "win_music_unlock", clip, age, false, Screen, fields);
}

void Cabinet::drawResult(double elapsed) {
    const auto& track = sessionResults_.back().selection;
    uiLayer("result-background");
    uiLayer("result-grid");
    drawUiLayers();
    navigator_.draw(CrewScene::Result);
    if(page_ == Page::Result && (characterView_ || (held_[FXL] && held_[FXR])) && (forceAt_ < 0 || forceDone_)) { footer(true); return; }
    Bindings data{{"rate_title",activeCourse_ ? "result_original/txt_permissive_rate.png" :
        result_.ultra ? "result_original/txt_ultra_rate.png" :
        result_.excessive ? "result_original/txt_excessive_rate.png" : "result_original/txt_effective_rate.png"},
        {"notes_option",options_.mirror?"result_original/txt_mirror.png":""},
        {"song_title",""},{"song_artist",""},{"level",""},{"jacket",track.asset(track.jacket)},
        {"grade","result_original/grade_"+gradeAsset(result_.grade)+".png"},{"grade_effect",""}};
    const std::array<std::pair<const char*,int>,13> counters{{
        {"crit_chip",result_.objectCounts[0][0]},{"near_chip",result_.objectCounts[0][1]},
        {"error_chip",result_.objectCounts[0][2]},{"crit_long",result_.objectCounts[1][0]},
        {"crit_vol",result_.objectCounts[2][0]},{"error_long",result_.objectCounts[1][2]},
        {"error_vol",result_.objectCounts[2][2]},{"maximum",result_.maxChain},
        {"early_error",result_.timingCounts[0]},{"early_near",result_.timingCounts[1]},
        {"crit",result_.timingCounts[2]},{"late_near",result_.timingCounts[3]},{"late_error",result_.timingCounts[4]}
    }};
    for(const auto& [name,count]:counters) {
        int value=count;
        for(int digit=0;digit<4;++digit) {
            data.emplace(std::string(name)+"_"+std::to_string(digit),digit>0 && value==0 ? ""
                : "result_original/num_score_small_"+std::to_string(value%10)+".png");
            value/=10;
        }
    }
    const auto intro=render_.afpDuration("result_original","result_all_default","in");
    render_.afp("result_original","result_all_default",elapsed<intro?"in":"loop",elapsed,false,Screen,data);
    if(elapsed<ResultGradeAt) { footer(true); return; }
    const bool newBest = !result_.autoPlay && result_.score > previousBest_;
    Bindings scores{{"best_sign",""},{"diff_sign",result_.score<previousBest_?"result_original/num_score_minus.png":"result_original/num_score_plus.png"}};
    for(const auto& [name,number]:std::array<std::pair<const char*,int>,3>{{{"score",result_.score},{"best",previousBest_},{"diff",std::abs(result_.score-previousBest_)}}}) {
        int value=number;
        for(int digit=0;digit<8;++digit) {
            auto& binding = scores[std::string(name)+"_"+std::to_string(digit)];
            binding.path = "result_original/num_score_" +
                std::string(std::string_view(name)=="score"?"":"small_")+std::to_string(value%10)+".png";
            if (digit > 0 && value == 0) binding.tint = ScoreLeadingZero;
            value/=10;
        }
    }
    // Preserve original depth order. normal_score_list includes the ring and
    // large backing plate, so it must precede grade and music_info.
    ap("result_score","normal_score_list","0",281,749,0,false,scores);
    if (newBest) uiLayer("result-record-flag");
    if (result_.autoPlay)
        field("result-auto", "AUTO");
    flushLabels();
    ap("result_score","clear_type_"+outcomeAsset(result_.outcome),"0",-1,839,elapsed-ResultGradeAt);
    ap("result_original","grade","loop",807,798,0,false,data);
    if (newBest && !cardId_.empty()) {
        // The reference local server derives both rankings from the same record set.
        constexpr auto atlas = "runtime/result-record";
        if (!resultRecordArtReady_) {
            char score[16];
            std::snprintf(score,sizeof(score),"%08d",previousBest_);
            render_.captureImage(atlas,532,28,[&] {
                uiLayer("result-record-banner");
                field("result-record-name", previousBest_ ? playerName_ : "SDVX");
                field("result-record-score", score);
                drawUiLayers();
            });
            resultRecordArtReady_ = true;
        }
        const ImageBinding text{atlas,{0,28,532,-28}};
        ap("result_details","score_update","in",539,718,elapsed-ResultGradeAt,false,
            {{"update_frame","result_details/box_update_world.png"},{"update_text",text}});
        ap("result_details","score_update","in",539,791,elapsed-ResultGradeAt,false,
            {{"update_frame","result_details/box_update_store.png"},{"update_text",text}});
    }
    if (sessionType_ == StartType::Premium) {
        const std::array targetIcons{"best","best","s","aaa_plus","aaa"};
        const auto challenge = stageOptions_.challenge == 1 ? targetIcons[stageOptions_.target]
            : stageOptions_.challenge == 2 ? "puc" : stageOptions_.challenge == 3 ? "uc" : "none";
        uiLayer("result-premium-panel");
        uiLayer("result-challenge", "result_details/pt_result_icon_" + std::string(challenge) + ".png");
        field("result-retries", std::to_string(std::min(quickRetries_,99)));
        flushLabels();
    }
    render_.afp("result_original","music_info",elapsed<intro?"in":"in_end",elapsed,false,Screen,data);
    if(elapsed>=intro) {
        uiLayer("result-difficulty-panel", "song_row/level_small_" + lower(track.label) + ".png");
        field("result-difficulty", levelString(track.level));
        drawUiLayers();
        field("result-title", track.title);
        field("result-artist", track.artist);
    }
    const float gauge = std::clamp(result_.gauge,0.f,1.f) * 100;
    ap("result_original","option","0",741,1033,0,false,data);
    render_.afp("result_gauge",activeCourse_ ? "gauge_permissive_result" :
        result_.ultra ? "gauge_ultra_result" : result_.excessive ? "gauge_excessive_result" : "gauge_effective_result",
        "0_per", std::lround(gauge * 5) * (1000. / 120), false, {741,1033,320,304});
    char gaugeText[16];
    std::snprintf(gaugeText,sizeof(gaugeText),"%.1f",gauge);
    field("result-gauge", gaugeText);
    flushLabels();
    // Awakening reference: 1165 CRITICAL out of 1590 judgments covers about 73% of the bar.
    const int judged = std::max(1, std::accumulate(result_.timingCounts.begin(),result_.timingCounts.end(),0));
    if (document_) {
        for (size_t i = 0; i < result_.timingCounts.size(); ++i) {
            if (result_.timingCounts[i] == 0) continue;
            auto& bar = *document_->GetElementById("result-timing-" + std::to_string(i));
            uiPixels(bar, Rml::PropertyId::Width, 194.11f * result_.timingCounts[i] / judged);
            useField(bar);
        }
        drawUiLayers();
    }
    // 1803ae0e0 advances the saved gauge by 40 hundredths per 120 Hz tick.
    const int addedEnergy = resultRewardsAt_ < 0 ? 0 : int((now_-resultRewardsAt_)*120/1000)*40;
    const int resultEnergy = std::min(blasterEnergy_,resultBlasterBefore_+addedEnergy);
    if (showsBlasterEnergy())
        drawBlasterGauge(resultEnergy, elapsed, true);
    flushLabels();
    drawResultProfile("result-profile-slot");
    if (elapsed >= intro) {
        // player_usr/blc_usr is a 96x22 slot at (788,1682), formatted with [f:12][sz:18].
        field("result-balance", std::to_string(blocks_-resultBlocks_.total()));
        flushLabels();
        if (document_ && resultRewardsAt_ >= 0 && resultEnergy >= blasterEnergy_) {
            auto& bonus = *document_->GetElementById("result-bonus-rows");
            int rows = 0;
            for (const auto& [name, value, paseli] : {std::tuple{"ステージボーナス", resultBlocks_.stage, false},
                    std::tuple{"PASELIボーナス", resultBlocks_.paseli, true},
                    std::tuple{"クリアボーナス", resultBlocks_.clear, false}}) {
                if (value == 0) continue;
                auto& item = *bonus.GetChild(rows++);
                auto& label = *item.QuerySelector(".result-bonus-name");
                label.SetAttribute("data-color", paseli ? "0.31 0.78 0.57 1" : "1 1 1 1");
                setUiText(label, name);
                setUiText(*item.QuerySelector(".result-bonus-value"), std::to_string(value));
            }
            document_->GetContext()->Update();
            for (int row = 0; row < rows; ++row) {
                auto& item = *bonus.GetChild(row);
                const auto bounds = uiBounds(item);
                ap("result_details", "bonus_fuda", "0", bounds.x, bounds.y, 0);
                drawUiElement(item);
            }
        }
    }
    footer(true);
    if (forceAt_ >= 0 && !forceDone_) {
        flushLabels();
        const double time = now_ - forceAt_;
        if (forceEffect_ == 3) {
            char before[64], after[64];
            std::snprintf(before,sizeof(before),"result_force/em6_%02d_i_eab.png",forceBand(forceBefore_)/4+1);
            std::snprintf(after,sizeof(after),"result_force/em6_%02d_i_eab.png",forceBand(forceAfter_)/4+1);
            render_.afp("result_force","class_up",time < 544000./120 ? "in" : "out",
                time < 544000./120 ? time : time-544000./120,false,Screen,
                {{"emblem_before",before},{"emblem_after",after}});
            if (time >= 500 && time < 544000./120) {
                const int value=forceBefore_+int((forceAfter_-forceBefore_)*std::min(time/1500.,1.));
                char number[24];std::snprintf(number,sizeof(number),"%d.%03d",value/1000,value%1000);
                // crass_up_scouter_usr/scouter_usr: (81,65), origin (75,15), scale 1.5.
                field("result-force-total", number);
                drawUiLayers();
            }
        } else {
            const std::string name=forceEffect_==2 ? "force_level_up" : "force_plus";
            render_.afp("result_force",name+"bg","in",time,false,Screen);
            // force_playdate_s/force_icon_usr on the result's 0.9-scale player card.
            constexpr float scale=.9f, x=101.4f-600.5f*scale, y=1598.9f-662*scale;
            render_.afp("result_force",name,"in",time,false,{x,y,1300*scale,1300*scale});
            if (time >= 200 && time < 1100) {
                char delta[24]; const int gain=forceAfter_-forceBefore_;
                std::snprintf(delta,sizeof(delta),"%d.%03d",gain/1000,gain%1000);
                field("result-force-delta", delta);
                drawUiLayers();
            }
        }
    }
}

void Cabinet::drawSummary(double elapsed) {
    uiLayer("result-background");
    drawUiLayers();
    if (activeCourse_) {
        if (elapsed < skillResultIntroMs_) {
            render_.afp("skill_effects", skillResultIntro(), "in", elapsed);
            return;
        }
        elapsed -= skillResultIntroMs_;
    }
    const auto intro = render_.afpDuration("total_result", "total_all", "in");
    const double fraction=summaryCountDone_ ? 1 : std::clamp((elapsed-intro)/1200.,0.,1.);
    Bindings currency;
    for (const auto& [kind,total,gain,bonus] : {std::tuple{"packet",packets_,sessionPackets_,skillBonusPackets_},
                                             std::tuple{"block",blocks_,sessionBlocks_,skillBonusBlocks_}}) {
        int added = int(gain * fraction);
        if (skillBonusPhase_ == SkillBonusPhase::Counting) added -= skillBonusRemaining(bonus);
        int count = total - gain + added;
        for (int i=0;i<8;++i) {
            auto& large=currency[std::string(kind)+"_total_"+std::to_string(i)];
            large="total_result/num_score_"+std::to_string(count%10)+".png";
            if (i>0 && count==0) large.tint={.25f,.25f,.25f,1};
            auto& small=currency[std::string(kind)+"_gain_"+std::to_string(i)];
            small="total_result/num_bonus_"+std::to_string(added%10)+".png";
            if (i>0 && added==0) small.tint={.25f,.25f,.25f,1};
            count/=10; added/=10;
        }
    }
    render_.afp("total_result", "total_all", elapsed < intro ? "in" : "loop",
                elapsed < intro ? elapsed : elapsed - intro, elapsed >= intro,Screen,currency);
    if (elapsed >= intro) {
        if (blasterPassActive()) {
            // total_all/play_data_usr scales big_1_wallet to .9 at (54,149).
            // The badge is the blaster_usr slot (68,34) inside that wallet.
            uiLayer("summary-pass-badge");
            const auto limit = static_cast<std::time_t>(blasterPassUntil_ / 1000);
            if (const auto* date = std::localtime(&limit)) {
                char text[64];
                std::strftime(text,sizeof(text),"%Y/%m/%d %H : %Mまで有効",date);
                field("summary-pass-expiry", text);
            }
            drawUiLayers();
        }
        drawResultProfile("summary-profile-slot");
    }
    header("titletext_title_total_result");
    const auto first = sessionResults_.size() > 5 ? sessionResults_.size() - 5 : 0;
    for (size_t i = first; i < sessionResults_.size(); ++i) {
        const auto& [selection, result] = sessionResults_[i];
        // total_all/fuda01..05_usr: (540,864+172*n), origin (540,80).
        const float y = 784 + (i - first) * 172.f;
        Bindings digits;
        int score = result.score;
        for (int digit = 0; digit < 8; ++digit) {
            digits.emplace("score_" + std::to_string(digit), "total_result/num_score_" + std::to_string(score % 10) + ".png");
            score /= 10;
        }
        const auto rowIn = render_.afpDuration("total_result", "result_data", "in");
        ap("total_result", "result_data", elapsed < rowIn ? "in" : "in_end", 0, y, elapsed, false, digits);
        if (elapsed < rowIn) continue;
        // result_data's authored runtime slots; fixed lettering remains AFP.
        const auto trackLabel = i == 0 ? "1st" : i == 1 ? "2nd" :
            activeCourse_ ? (i + 1 == courses_[*activeCourse_].tracks.size() ? "final" : "3rd") :
            i == 2 ? "final" : i == 3 && exTrack() ? "ex" : "over";
        ap("total_result", std::string("track_num_") + trackLabel, "0", 7, y + 3, 0);
        rowField("summary-rows", int(i - first), result.autoPlay ? 1 : 0, selection.title);
        if (result.autoPlay) rowField("summary-rows", int(i - first), 2, "AUTO");
        if (document_) {
            auto& item = *document_->GetElementById("summary-rows")->GetChild(int(i - first));
            auto& difficulty = *item.QuerySelector(".summary-difficulty-panel");
            uiImage(difficulty, "menu/art/level_small_" + lower(selection.label) + ".png");
            useField(difficulty);
            auto& grade = *item.QuerySelector(".summary-grade");
            uiImage(grade, "menu/art/grade_" + gradeAsset(result.grade) + ".png");
            auto& lamp = *item.QuerySelector(".summary-lamp");
            uiImage(lamp, "menu/art/mark_" + outcomeAsset(result.outcome) + ".png");
            drawUiLayers();

            // Keep the original bitmap glyphs and decimal dot. The row owns
            // the slot, including its dimensions, for both difficulty forms.
            level(selection.level, uiBounds(*item.QuerySelector(".summary-difficulty-digits")), true);
            drawUiElement(grade);
            drawUiElement(lamp);
        }
    }
    footer();
    ap("total_result", "operation_total_result", "operation_01", 0, 1785, 0);
    if (activeCourse_) {
        flushLabels();
        const auto& course = courses_[*activeCourse_];
        Bindings skillInfo{{"skill",""}};
        int rate = std::max(0, skillRateShown_);
        const int fill = int(rate * .01f * 280 + .5f);
        for (int digit = 2; digit >= 0; --digit) {
            skillInfo.emplace("rate_" + std::to_string(digit), digit < 2 && rate == 0 ? ""
                : "total_result/num_score_" + std::to_string(rate % 10) + ".png");
            rate /= 10;
        }
        render_.afp("skill_effects", "skill_total_info", "0", elapsed, false, Screen, skillInfo);
        render_.afp("skill_effects", "gauge_achievement", "0_per", fill * (1000. / 120), false, {739,1582,280,10});
        render_.afp("skill_effects", skillPassed() ? "hantei_success" : "hantei_fail", "loop", elapsed,
                    true, {62,1523,644,84});
        drawSkillPanel(render_, course.level, course.nameId, {97.5f,1511.3f,186,105.4f});
        if (elapsed < render_.afpDuration("skill_effects", skillResultIntro(), "tail"))
            render_.afp("skill_effects", skillResultIntro(), "tail", elapsed);
        const auto change = elapsed - skillChangeAt_;
        if (skillPanelChanged_ && change >= 0 && elapsed < skillChangeEnd_)
            render_.afp("skill_effects", "skill_change", "in", change, false, Screen,
                        {{"before",skillPanelBinding(render_, skillLevelBefore_, skillTitleBefore_, skillFrameBefore_)},
                         {"after",skillPanelBinding(render_, skillLevel_, course.nameId, skillFrame_)}});
        if (skillTitleAt_ >= 0) drawSkillTitleChange();
        if (skillBonusPhase_ != SkillBonusPhase::Pending && skillBonusPhase_ != SkillBonusPhase::Done)
            drawSkillBonus();
    }
}

} // namespace sdvx
