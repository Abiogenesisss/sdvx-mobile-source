#include "cabinet/cabinet.h"
#include "graphics/widgets.h"
#include "cabinet/views/layout.h"
#include "cabinet/common.h"

#include <RmlUi/Core.h>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace sdvx {

using namespace view_detail;

using cabinet_detail::wrap;

namespace {
constexpr float RowX = 522, RowTop = 873, RowHeight = 174;
} // namespace

void Cabinet::radar(const Chart& selected, Vec2 center, float radius, bool labels) {
    constexpr std::array<Color, 6> colors{
        Color{.50f, 1, .81f, 1}, Color{1, .40f, .45f, 1}, Color{.95f, .40f, .81f, 1},
        Color{1, .88f, .32f, 1}, Color{.50f, .52f, 1, 1}, Color{.47f, 1, .64f, 1}
    };
    std::array<Vec2, 6> points{};
    const float scale = radius / 70;
    art(labels ? "radar_track_bg" : "radar_player_bg", {center.x - 121 * scale, center.y - 121 * scale, 242 * scale, 242 * scale});
    for (size_t i = 0; i < points.size(); ++i) {
        const float angle = (static_cast<float>(i) / 3 - .5f) * std::numbers::pi_v<float>;
        const float x = std::cos(angle) * radius, y = std::sin(angle) * radius;
        const float axis = std::clamp(selected.radar[i] / 200.f, 0.f, 1.f);
        points[i] = {center.x + x * axis, center.y + y * axis};
    }
    for (size_t i = 0; i < points.size(); ++i) {
        const size_t next = (i + 1) % points.size();
        const auto a = colors[i];
        const auto b = colors[next];
        const std::array<Vec2, 3> sector{center, points[i], points[next]};
        render_.polygon(sector, {(a.r + b.r) * .5f, (a.g + b.g) * .5f, (a.b + b.b) * .5f, .68f});
    }
    const float diameter = (labels ? 202.f : 242.f) * scale;
    art(labels ? "radar_track_top" : "radar_player_top_line",
        {center.x - diameter / 2, center.y - diameter / 2, diameter, diameter});
}

void Cabinet::level(int tenths, Rect bounds, bool selected) {
    const auto value = levelString(tenths);
    const float digitWidth = bounds.h * .52f;
    const float width = digitWidth * (tenths % 10 ? 2.74f : 2.f);
    float x = bounds.x + (bounds.w - width) / 2;
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '.') {
            render_.rect({x, bounds.y + bounds.h * .85f, digitWidth * .23f, bounds.h * .13f}, White);
            x += digitWidth * .28f;
        } else {
            const bool small = i > 0 && value[i - 1] == '.';
            render_.image("menu/art/num_level_" + std::string(1, value[i]) + ".png",
                          {x, bounds.y + (small ? bounds.h * .27f : 0), digitWidth * (small ? .72f : 1),
                           bounds.h * (small ? .73f : 1)}, selected ? White : Color{1, 1, 1, .86f});
            x += digitWidth;
        }
    }
}

void Cabinet::drawBlasterGauge(int energy, double elapsed, bool result) {
    if (!document_) return;
    auto& slot = *document_->GetElementById(result ? "result-blaster-slot" : "songs-blaster-slot");
    auto& gauge = *document_->GetElementById("blaster-gauge");
    auto& fill = *gauge.QuerySelector(".blaster-fill");
    auto& gloss = *gauge.QuerySelector(".blaster-gloss");
    auto& caption = *gauge.QuerySelector(".blaster-caption");
    auto& shadow = *gauge.QuerySelector(".blaster-caption-shadow");
    const float amount = fill.GetAttribute<float>("data-fill-width", 300) * energy / 10000;
    uiPixels(fill, Rml::PropertyId::Width, amount);
    uiPixels(gloss, Rml::PropertyId::Width, amount);
    const int percent = energy / 10;
    const std::string value = percent == 1000 ? "100%" :
        std::to_string(percent / 10) + "." + std::to_string(percent % 10) + "%";
    const float captionTravel = percent == 1000 ? 0.f : std::min(amount, 241.f);
    uiPixels(caption, Rml::PropertyId::MarginLeft, captionTravel);
    uiPixels(shadow, Rml::PropertyId::MarginLeft, captionTravel);
    setUiText(caption, value);
    setUiText(shadow, value);
    document_->GetContext()->Update();

    const auto bounds = uiBounds(slot);
    const float scale = bounds.w / uiBounds(gauge).w;
    const bool pass = blasterPassActive();
    render_.afp("ex_track", "gauge_blaster", "0", 0, false, bounds);
    render_.pushTransform({scale, 0, bounds.x, 0, scale, bounds.y});
    drawUiElement(*gauge.QuerySelector(".blaster-rim"));
    drawUiElement(*gauge.QuerySelector(".blaster-interior"));
    if (amount > 0) {
        const auto clip = uiBounds(fill);
        render_.pushClip({bounds.x + clip.x * scale, bounds.y + clip.y * scale, clip.w * scale, clip.h * scale});
        for (int i = 0; i < fill.GetNumChildren(); ++i) drawUiElement(*fill.GetChild(i));
        render_.popClip();
    }
    if (pass) drawUiElement(*gauge.QuerySelector(result ? ".blaster-result-icon" : ".blaster-song-icon"));
    drawUiElement(shadow);
    drawUiElement(caption);
    render_.popTransform();
    if (pass) {
        const auto effect = uiBounds(*gauge.QuerySelector(".blaster-effect"));
        render_.afp(result ? "result_details" : "ex_track", "bpass_r_ef", "loop", elapsed, true,
                    {bounds.x + effect.x * scale, bounds.y + effect.y * scale, effect.w * scale, effect.h * scale});
    }
}

void Cabinet::drawSongs(double elapsed) {
    const bool songFocused=wheel_==Wheel::Songs;
    const auto& selected = chart();
    const auto& track = selected.track;
    render_.afp("menu", "bg_room", "60", elapsed, true);
    const auto best = record(track);
    Bindings digits{{"cursor_level_4c75cdfe4e", ""}};
    if (!songFocused || megamix_ || song().charts.size() <= 4) digits["tex_arrow_ultlevel_238f6acdae"] = "";
    if (!options_.exScore) {
        for (const auto* slot : {"box_score_max_ms_0e94613ae2", "box_score_ex_ms_f14192046d",
                                "text_maxper_dot_de17a059d3", "text_maxper_1b04e1179b"}) digits[slot] = "";
    }
    int score = best.score;
    for (int i = 0; i < 8; ++i) {
        auto& digit = digits["best_" + std::to_string(i)];
        digit.path = "hud/num_score_" + std::to_string(score % 10) + ".png";
        if (i > 0 && score == 0) digit.tint = ScoreLeadingZero;
        score /= 10;
    }
    if (songFocused) {
    render_.pushClip({0, 145, 541, 648});
    render_.image(track.asset(track.jacket), {-98, 72, 742, 742}, {.71f, .80f, .73f, .77f});
    render_.popClip();
    }
    if (!songFocused) for (int i=0;i<8;++i) digits["best_"+std::to_string(i)]="";
    render_.afp("menu", "ms_sel", "in_end", 0, false, Screen, digits);
    // ms_sel/gauge_blaster_usr is centered at (187,1589) in its 340x80 frame.
    if (showsBlasterEnergy()) drawBlasterGauge(blasterEnergy_, elapsed, false);
    if (sessionType_ == StartType::Premium)
        render_.image("ex_track/pt_playend.png", {0,1627,502,108});
    if (songFocused) {
    render_.image(track.asset(track.jacket), {95, 243, 350, 350});
    radar(selected, {431, 704}, 62);
    art("mark_" + outcomeAsset(best.outcome), {347, 822, 56, 56});
    art("grade_" + gradeAsset(best.grade), {410, 822, 56, 56});
    field("songs-title", track.title);
    field("songs-artist", track.artist);
    field("songs-bpm", bpmString(track));
    field("songs-charter", track.charter);
    field("songs-illustrator", track.illustrator);
    flushLabels();
    const auto [begin, end] = chartRange(song(), activeFolderKind());
    for (int i = 0; i < int(song().charts.size()); ++i) {
        if ((megamix_ || blasterFolder()) && (i < begin || i >= end)) continue;
        const auto& row = song().charts[i].track;
        const float x = 43 + 114.5f * i;
        const bool focused = i == chartIndex_;
        if (focused) render_.image("selection_ui/tex/cursor_level.png", {x - 16, 1046, 144, 122});
        const Rect badge{x, 1058, 110, 110};
        render_.image("song_row/level_panel_" + lower(row.label) + ".png", badge);
        drawDifficultyDigits(render_, row.level, badge, true);
        if (i < begin || i >= end) render_.rect({x+10,1058,90,96}, {0,0,0,.54f});
    }
    } else render_.image("selection_ui/sel_dmjk.png",{95,243,350,350});
    const int songs=activeFolder_<0?0:int(visibleSongs_.size());
    const auto [position, count] = songListPosition();
    constexpr auto gateMessage = "runtime/blaster-mask";
    const auto restriction = blasterRestriction();
    if (!blasterTargets_.empty() && !restriction.empty() && restriction != blasterMaskText_) {
        render_.captureImage(gateMessage, 490, 60, [&] {
            const auto split = restriction.find('\n');
            render_.text(restriction.substr(0, split), 245, split == restriction.npos ? 38 : 25,
                         22, White, TextAlign::Center, 490, TextFont::MaruGothicW4);
            if (split != restriction.npos)
                render_.text(restriction.substr(split + 1), 245, 51, 22, White, TextAlign::Center, 490, TextFont::MaruGothicW4);
        });
        blasterMaskText_ = restriction;
    }
    constexpr Rect wheelClip{504,147,Width-504,1575};
    render_.pushClip(wheelClip);
    for (int offset=std::max(-6,-(count-1)/2);offset<=std::min(6,count/2);++offset) {
        const float y=RowTop+RowHeight*offset;
        if (y + RowHeight <= wheelClip.y || y >= wheelClip.y + wheelClip.h) continue;
        const int index=wrap(position+offset,count);
        if (activeFolder_>=0 && index>activeFolder_ && index<=activeFolder_+songs) {
            const int rowIndex=index-activeFolder_-1;
            const auto& item=songs_[visibleSongs_[rowIndex]];
            const auto& row=item.charts[visibleCharts_[rowIndex]<0?displayChart(item):visibleCharts_[rowIndex]].track;
            const auto entry=record(row);
            ap("song_row","panel_music","60",RowX,y,0,false,{{"jacket",row.asset(row.jacket)}});
            art("mark_"+outcomeAsset(entry.outcome),{RowX+264,y+20,114,114});
            art("grade_"+gradeAsset(entry.grade),{RowX+385,y+20,114,114});
            if (exChallengeFolder()) {
                render_.rect({RowX+10,y+5,523,164}, {1.f,.49f,.11f,.25f});
                render_.rect({RowX+186,y+7,336,19}, {.17f,.075f,.025f,.88f});
                render_.text("EXTRACK CHALLENGE対象楽曲",RowX+354,y+22,13,
                    {1.f,.48f,.16f,1},TextAlign::Center,326,TextFont::MaruGothicW4);
            }
            drawLevelBadge(render_,row.label,row.level,{RowX,y+75,99,99});
            if (megamix_ && std::ranges::find(megamix_->own, visibleSongs_[rowIndex], &MegamixCandidate::song)
                    != megamix_->own.end())
                ap("megamix/select", "selected", "loop", RowX, y, elapsed, true);
            rowField("wheel-labels", offset + 6, 0, row.title);
            if (std::find(favoriteSongs_.begin(),favoriteSongs_.end(),row.id)!=favoriteSongs_.end())
                render_.image("selection_ui/icon_favorite.png",{RowX+485,y+8,42,42});
        } else {
            const int folderIndex=index-(activeFolder_>=0 && index>activeFolder_?songs:0);
            const auto& folder=songFolders_[folderIndex];
            if (folder.kind == FolderKind::BlasterGate) {
                const Rect panel{RowX, y, 540, 174};
                if (restriction.empty())
                    render_.afp("blaster", "panel_blaster", "0", 0, false, panel);
                else
                    render_.afp("blaster", "panel_blaster_mask", "0", 0, false, panel,
                                {{"message", ImageBinding{gateMessage, {0,60,490,-60}, {0,-17,490,60}}}});
                if (blasterPassActive()) render_.afp("blaster", "bpass_foldar", "loop", elapsed, true, panel);
                continue;
            }
            Bindings color;
            if (folder.kind == FolderKind::ExChallenge) {
                auto& panel = color["panel_mainfolder_71a29b0776"];
                panel.path = "selection_ui/panel_mainfolder_71a29b0776.png";
                panel.sourceRect = {1,1,540,174};
                panel.tint = {1,.25f,.44f,1};
            }
            render_.afp("selection_ui",folder.child?"panel_folder_sub":"panel_folder","in_end",0,false,{RowX,y,540,174},color);
            render_.image("selection_ui/panel_folder_hole.png",{RowX,y,540,174},
                folder.kind == FolderKind::ExChallenge ? Color{1,.28f,.32f,.5f} : Color{1,1,1,.5f});
            constexpr std::array marks{"", "crash", "comp", "comp_ex", "comp_ultra", "uc", "puc", "puc"};
            constexpr std::array grades{"", "d", "c", "b", "a", "a_plus", "aa", "aa_plus", "aaa", "aaa_plus", "s"};
            const auto [lamp, grade] = folder.badges[preferredChart_];
            // mark_usr and grade_usr are centered at (71,127) and (147,127) with .28 scale.
            if (lamp > 0) art(std::string("mark_") + marks[lamp], {RowX+29,y+85,84,84});
            if (grade > 0) art(std::string("grade_") + grades[grade], {RowX+105,y+85,84,84});
            rowField("wheel-labels", offset + 6, 1, folder.name);
            rowField("wheel-labels", offset + 6, 2, std::to_string(folder.count));
        }
    }
    flushLabels();
    render_.afp("menu","cursor","60",0);
    render_.popClip();
    if (document_) {
        const float frame = std::floor(songScrollFrame_ < 0.f ? 1000.f * position / count : songScrollFrame_);
        auto& rail = *document_->GetElementById("song-scroll-rail");
        auto& lamp = *document_->GetElementById("song-scroll-lamp");
        // ms_sel/bar advances 1044 px over 1000 authored frames.
        uiPixels(lamp, Rml::PropertyId::MarginTop, frame * 1.044f);
        useField(rail);
        if (const auto hint = songScrollLabel(); !hint.empty()) {
            auto& caption = *document_->GetElementById("song-scroll-caption");
            auto& text = *caption.QuerySelector(".scroll-caption-text");
            const auto size = text.GetComputedValues().font_size();
            const auto maxWidth = text.GetBox().GetSize().x;
            const float width = std::min(maxWidth, render_.textWidth(hint, size, TextFont::MaruGothicW4)) + 4.f;
            // 1802892d5 offsets captions whose padded width is at least 46 px.
            const float offset = width >= 46.f ? 18.f : 0.f;
            uiPixels(caption, Rml::PropertyId::Width, width);
            uiPixels(caption, Rml::PropertyId::MarginTop, frame - offset);
            uiPixels(caption, Rml::PropertyId::MarginRight, -offset);
            setUiText(text, hint);
            useField(caption);
        }
        flushLabels();
    }
    header(sessionType_ == StartType::Premium ? "titletext_track_premium"
           : exTrack() ? "titletext_track_ex"
           : track_ == 1 ? "titletext_track_1st" : track_ == 2 ? "titletext_track_2nd" : "titletext_track_final");
    art("box_category_sort", {9, 100, 338, 112});
    art("panel_main", {10, 99, 304, 50});
    art("panel_sort", {767, 99, 304, 50});
    art("text_sort", {836, 141, 218, 34});
    const auto& folder = songFolders_[songFocused ? activeFolder_ : wheelIndex_];
    const std::string_view mainFolder = folder.child
        ? songFolders_[folderIndex(folderGroup_, folderGroupValue_)].name : folder.name;
    const std::string_view subFolder = folder.child ? std::string_view(folder.name) : std::string_view{};
    field("songs-parent-folder", mainFolder);
    if (!subFolder.empty()) {
        art("panel_sub", {44, 143, 304, 50});
        field("songs-child-folder", subFolder);
    }
    field("songs-sort", SongSorts[sort_]);
    render_.image("entry_checkin/box_pc.png", {18,1745,190,40});
    render_.image("entry_checkin/box_bloc.png", {223,1745,190,40});
    field("songs-packets", std::to_string(packets_));
    field("songs-blocks", std::to_string(blocks_));
    if (!lanePreview_) footer();
    if (!megamix_) ap("menu", "operation_ms_sel", "operation_01", 0, 1794, 0);
    if (megamix_) { flushLabels(); drawMegamixSelection(); }
    if (sortOpen_ || songConfirm_) { flushLabels(); drawSongOverlay(); }
}

void Cabinet::drawSongOverlay() {
    const auto movie=sortOpen_?"sort":"window_select";
    const double elapsed=now_-songOverlayAt_;
    const double intro=render_.afpDuration("selection_ui",movie,"in");
    const bool leaving=songOverlayOutAt_>=0;
    Bindings overlay;
    if (!sortOpen_) overlay.emplace("jacket", chart().track.asset(chart().track.jacket));
    if (arena_) overlay.emplace("txt_op_back", "");
    render_.afp("selection_ui",movie,leaving?"out":elapsed<intro?"in":"in_end",
        leaving?now_-songOverlayOutAt_:elapsed,false,Screen,overlay);
    if (leaving || elapsed<intro) return;
    if (sortOpen_) {
        if (document_) {
            auto* list = document_->GetElementById("sort-options");
            uiLayers_.push_back(list->GetChild(sortFocus_)->GetChild(1));
            flushLabels();
        }
        for (int row = 0; row < int(SongSorts.size()); ++row)
            rowField("sort-options", row, 0, SongSorts[row]);
        return;
    }
    const auto& track=chart().track;
    field("confirm-title", track.title);
    field("confirm-artist", track.artist);
    const bool light = lightStart();
    const auto rate = options_.ultra && !light ? (options_.ars ? "panel_ultra_ars" : "panel_ultra")
        : options_.excessive ? (options_.ars && !light ? "panel_excessive_ars" : "panel_excessive") : "panel_effective";
    flushLabels();
    render_.image(std::string("selection_ui/")+rate+".png",{461,819,254,36});
    const auto& selected = arena_ ? songs_[arenaRound().pick.song] : song();
    const auto [begin, end] = chartRange(selected, arena_ ? FolderKind::All : activeFolderKind());
    for (int i=begin;i<end;++i) {
        const auto& item=selected.charts[i].track;
        const Rect box{470+125.f*i,888,110,110};
        if (i==(arena_ ? arena_->chart : chartIndex_)) render_.image("selection_ui/tex/cursor_level.png",{box.x-16,box.y-6,144,122});
        drawLevelBadge(render_,item.label,item.level,box);
    }
}

void Cabinet::drawNextArea(double elapsed, bool leaving) {
    const auto& track = stageTrack();
    const auto bpm = bpmString(track);
    constexpr int atlasWidth = 660, atlasHeight = 292;
    constexpr auto atlas = "runtime/next-area";
    constexpr Rect difficulty{0, 182, 110, 110};
    struct Field {
        const char* slot;
        std::string_view text;
        Rect region;
        float baseline, size;
        TextFont font = TextFont::MaruGothicW4;
        float offsetY = 0;
    };
    const std::array fields{
        Field{"title", track.title, {0, 0, 660, 44}, 36, 36},
        Field{"artist", track.artist, {0, 46, 660, 36}, 28, 22},
        Field{"effect", track.charter, {0, 84, 520, 32}, 23, 16},
        Field{"illust", track.illustrator, {0, 118, 520, 32}, 23, 16},
        Field{"bpm", bpm, {0, 152, 80, 28}, 26, 22, TextFont::Display, -7}
    };
    if (!nextAreaLabelsReady_) {
        render_.captureImage(atlas, atlasWidth, atlasHeight, [&] {
            for (const auto& field : fields) {
                const auto& r = field.region;
                render_.text(field.text, r.w / 2, r.y + field.baseline, field.size,
                             White, TextAlign::Center, r.w, field.font);
            }
            if (!track.megamix) drawLevelBadge(render_, track.label, track.level, difficulty);
        });
        nextAreaLabelsReady_ = true;
    }
    const bool finalTrack = activeCourse_ ? track_ == int(courses_[*activeCourse_].tracks.size()) : track_ >= (arena_ ? 4 : 3);
    Bindings art{{"jacket_usr", track.asset(track.jacket)},
        {"track", sessionType_ == StartType::Premium ? "next_area/track_premium_i_eeb.png"
            : exTrack() ? "next_area/track_ex_i_eeb.png"
            : finalTrack ? "next_area/track_final_i_eeb.png"
            : "next_area/track_0" + std::to_string(track_) + "_i_eeb.png"}};
    // The original loading timeline animates the bound fields along with their panels.
    for (const auto& field : fields) {
        const auto& r = field.region;
        art[std::string(field.slot) + "_usr"] = ImageBinding{atlas, {r.x, atlasHeight - r.y, r.w, -r.h},
                                       {0, field.offsetY, r.w, r.h}};
    }
    art["difficulty_usr"] = ImageBinding{atlas, {0, atlasHeight - difficulty.y, difficulty.w, -difficulty.h}};
    if (!leaving) render_.image("menu/art/bg_iseki.png", Screen);
    const double intro = render_.afpDuration("next_area", "loading", "loading_in");
    const bool holding = !leaving && elapsed >= intro;
    render_.afp("next_area", "loading", leaving ? "loading_out" : holding ? "loading_loop" : "loading_in",
                holding ? elapsed - intro : elapsed, holding, Screen, art);
}

void Cabinet::drawMatching(double elapsed) {
    render_.afp("menu", "bg_room", "60", elapsed, true);
    render_.afp("matching", "ready", "matching_in", elapsed, true);
    const bool departing = matchingDeparture();
    render_.pushClip({0, 0, Width, characterView_ || departing ? Height : 1320.f});
    navigator_.draw(CrewScene::Matching);
    render_.popClip();
    if (departing) {
        const auto age = now_ - transition_->started;
        if (age < transition_->inMs) drawMatchingPanel(age, true);
        if (age < render_.afpDuration("matching", "hispeed", "hispeed_out"))
            render_.afp("matching", "hispeed", "hispeed_out", age);
        return;
    }
    if (characterView_) {
        ap("matching", "skip", "skip_loop", 440, 1309, elapsed, true);
        return;
    }
    drawMatchingPanel(elapsed, false);
    const auto speedIntro = render_.afpDuration("matching", "hispeed", "hispeed_in");
    render_.afp("matching", "hispeed", elapsed < speedIntro ? "hispeed_in" : "hispeed_loop",
                elapsed < speedIntro ? elapsed : elapsed - speedIntro, elapsed >= speedIntro);
    field("matching-bpm", bpmString(stageTrack()));
    field("matching-speed", optionLabel(Option::Speed));
    field("matching-credit", "CREDIT: " + std::to_string(credits_));
}

void Cabinet::drawMatchingPanel(double elapsed, bool departing) {
    const auto& track = stageTrack();
    const bool finalTrack = activeCourse_ ? track_ == int(courses_[*activeCourse_].tracks.size()) : track_ >= (arena_ ? 4 : 3);
    const std::string trackArt = exTrack() ? "hud/hud_track_05.png"
        : track_ == 3 && !finalTrack ? "hud/hud_track_03.png"
        : "menu/art/hud_track_0" + std::to_string(finalTrack ? 4 : track_) + ".png";
    const auto atlas = arena_ ? "runtime/arena-matching-card" : "runtime/matching-card";
    const int atlasHeight = arena_ ? 570 + 3 * 360 : 570;
    constexpr Rect difficulty{0, 362, 200, 50};
    constexpr Rect cpuLevel{212, 362, 200, 50};
    struct SongField {
        const char* slot;
        std::string_view value;
        Rect region;
        float baseline;
    };
    const std::array fields{
        SongField{"song_title", track.title, {0, 414, 470, 32}, 26},
        SongField{"song_artist", track.artist, {0, 448, 470, 30}, 24},
        SongField{"song_effector", track.charter, {0, 480, 264, 24}, 22},
        SongField{"song_illustrator", track.illustrator, {0, 506, 264, 24}, 21}
    };
    constexpr Rect bpm{0, 532, 120, 28};
    if (!matchingCardReady_) {
        render_.captureImage(atlas, 960, atlasHeight, [&] {
            drawProfile({0, 0, 960, 360}, false);
            if (!track.megamix) drawHorizontalLevel(render_, track, difficulty, .75f);
            if (arena_) {
                drawHorizontalLevel(render_, track.arena->opponents, cpuLevel, .75f);
                for (int i = 1; i < 4; ++i) drawBattleProfile(i, 570.f + 360 * (i - 1));
            }
            // 1803660e0 uses Maru Gothic W4 at 22 for the four song fields.
            for (const auto& field : fields)
                render_.text(field.value, 0, field.region.y + field.baseline, 22,
                             White, TextAlign::Left, 0, TextFont::MaruGothicW4);
            constexpr float baseline = bpm.y + 24;
            render_.pushTransform({1, 0, 0, 0, .8f, baseline * .2f});
            render_.text(bpmString(track), bpm.w / 2, baseline, 22,
                         White, TextAlign::Center, bpm.w, TextFont::Display);
            render_.popTransform();
        });
        matchingCardReady_ = true;
    }
    const auto binding = [&](Rect region) {
        return captured(atlas, atlasHeight, region);
    };
    Bindings panel{{"song_jacket", track.asset(track.jacket)}, {"level_yoko", binding(difficulty)},
        {"song_bpm", binding(bpm)},
        {"track_label", sessionType_ == StartType::Premium ? "menu/art/track_premium_i_eeb.png" : trackArt}};
    for (const auto& field : fields) panel.emplace(field.slot, binding(field.region));
    if (departing) {
        // The song background includes SKIP. mat_comp fades the panel before mat_out.
        render_.afp("matching", "maching_ue", "mat_comp", elapsed, false, Screen, panel);
        return;
    }
    const auto matchingIn = render_.afpDuration("matching", "maching_ue", "mat_in");
    const bool matchingIntro = elapsed < matchingIn;
    render_.afp("matching", "maching_ue", matchingIntro ? "mat_in" : "mat_loop",
                matchingIntro ? elapsed : elapsed - matchingIn, !matchingIntro, Screen, panel);
    if (!matchingIntro) {
        const double intro = render_.afpDuration("matching", "big_2_ready", "in");
        // maching_ue places moni_00 through moni_03 at 299 px intervals.
        if (arena_) for (int i = 3; i > 0; --i)
            render_.afp("matching", "big_2_ready", elapsed < intro ? "in" : "in_end", elapsed, false,
                {0, 901.f - i * 299, 1080, 500},
                {{"nameplate", binding({0, 570.f + 360 * (i - 1), 960, 360})}, {"level", binding(cpuLevel)}});
        render_.afp("matching", "big_2_ready", elapsed < intro ? "in" : "in_end", elapsed, false, {0, 901, 1080, 500},
            {{"nameplate", binding({0, 0, 960, 360})}, {"level", binding(difficulty)}});
    }
}

} // namespace sdvx
