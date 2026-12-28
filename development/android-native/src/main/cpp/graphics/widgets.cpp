#include "graphics/widgets.h"
#include "cabinet/rewards.h"
#include "crew/catalog.h"
#include "platform/application_clock.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace sdvx {

std::string gradeAsset(std::string_view grade) {
    std::string name = lower(grade);
    if (name.empty()) return "no";
    if (name.back() == '+') name.replace(name.size() - 1, 1, "_plus");
    return name;
}

std::string outcomeAsset(std::string_view outcome) {
    std::string name = lower(outcome);
    if (name.empty()) return "no";
    return name == "spuc" ? "puc" : name;
}

std::string bpmString(const Selection& track) {
    if (track.megamix) return "???";
    char result[32];
    if (track.bpmMin != track.bpmMax)
        std::snprintf(result, sizeof(result), "%g–%g", track.bpmMin / 100., track.bpmMax / 100.);
    else std::snprintf(result, sizeof(result), "%g", track.bpmMin / 100.);
    return result;
}

std::string levelString(int tenths) {
    char result[16];
    if (tenths >= 180 || tenths % 10) std::snprintf(result, sizeof(result), "%.1f", tenths / 10.);
    else std::snprintf(result, sizeof(result), "%02d", tenths / 10);
    return result;
}

static std::string skillPanel(int level, int name = 0) {
    if (level == 0 && name == 0) return "menu/art/skill_back_panel_none.png";
    char path[64];
    std::snprintf(path,sizeof(path),"skill_selector/skill_back_panel_%02d.png",level);
    return path;
}

void drawSkillPanel(Render& render, int level, int name, Rect bounds, int frame) {
    // 1801374c0: the earned level selects the finish even when retaining a previous name.
    ImageBinding title;
    if (name) {
        const int column = level == 0 ? 0 : level <= 10 ? 1 : level == 11 ? 2 : 3;
        title = {"skill_selector/skill_names.png", {1 + column * 162.f, 1 + (name - 1) * 44.f, 160, 42}};
    }
    render.afp("skill_selector", "skill_panel", "0", 0, false, bounds,
               {{"back",skillPanel(level, name)}, {"name",title}});
    if (frame) {
        constexpr std::array frames{"frame_normal_none","frame_normal_silver","frame_normal_gold","frame_normal_sp"};
        // psd_skill's normal frame animation jumps back to "loop" at frame 270.
        render.afp("skill_selector", frames[frame], "0", std::fmod(applicationTime(), 270000. / 120), true, bounds);
    }
}

ImageBinding skillPanelBinding(Render& render, int level, int name, int frame) {
    const auto target = "runtime/skill-" + std::to_string(level) + "-" + std::to_string(name) + "-" + std::to_string(frame);
    if (frame || !render.imageSize(target).x) {
        render.captureImage(target, 300, 170, [&] {
            drawSkillPanel(render, level, name, {0,0,300,170}, frame);
        });
    }
    return {target, {0,170,300,-170}, {0,0,300,170}};
}

void playProfileCard(Render& render, Rect bounds, const PlayerCard& card, bool cpu) {
    render.afp("result_profile", card.style ? "profile_card_02_gachi" : "profile_card_01_enjoy", "0", 0, false,
        bounds,
        {{"player_name",""},{"player_title",""},{"player_location",""},{"player_force",""},
         {"player_skill",""},
         {"appeal_card",ImageBinding{card.appealImage,{}, {40,40,150,192}}},
         {"crew_portrait",cpu ? "megamix/psd_crew_cpu.png" : crewInfo(card.crew).preview}});
    const float scale = bounds.w / 300;
    const float panel = card.style ? .4f : .42f;
    drawSkillPanel(render, card.skillLevel, card.skillTitle,
        {bounds.x + (235 - 150 * panel) * scale, bounds.y + (258 - 85 * panel) * scale,
         300 * panel * scale, 170 * panel * scale}, card.skillFrame);
}

void drawProfileCard(Render& render, Rect bounds, const PlayerCard& card, bool cpu) {
    const float scale = bounds.w / 300;
    playProfileCard(render, bounds, card, cpu);
    render.text(cpu ? "NEM-SYS AI TYPE" : "よろしくお願いします", bounds.x+10*scale, bounds.y+19*scale, 19*scale,
                White, TextAlign::Left, 280*scale, TextFont::MaruGothicW4);
    render.text(card.name,bounds.x+150*scale,bounds.y+53*scale,30*scale,White,TextAlign::Center,254*scale,TextFont::Display);
    drawForceWidget(render, {bounds.x+2*scale,bounds.y+206*scale,166*scale,70*scale}, card.force);
}

void drawForceWidget(Render& render, Rect widget, int force) {
    const float scale = widget.w / 166;
    const int band = forceBand(force);
    char emblem[64], value[24];
    std::snprintf(emblem,sizeof(emblem),"result_force/em6_s%02d_i_eab.png",band/4+1);
    render.afp("result_force","force_playdate_s","0",0,false,widget);
    // force_icon_usr's child is a runtime-only empty AFP slot.
    render.image(emblem,{widget.x+2.98f*scale,widget.y+2.57f*scale,62.04f*scale,52.64f*scale});
    render.afp("result_force",std::string(band < 24 ? "star_silver_" : "star_gold_")+std::to_string(band%4+1),"0",0,false,
        {widget.x+3*scale,widget.y+51.5f*scale,62*scale,18.8f*scale});
    std::snprintf(value,sizeof(value),"%d.%03d",force/1000,force%1000);
    render.text(value,widget.x+116*scale,widget.y+58*scale,20*scale,White,TextAlign::Center,94*scale,TextFont::Display);
}

void drawDifficultyDigits(Render& render, int tenths, Rect bounds, bool panel) {
    const auto digit=[](int n){return "next_area/num_level_"+std::to_string(n)+".png";};
    const bool decimal=tenths>=180 || tenths%10!=0;
    const Bindings digits=decimal ? Bindings{{"num_100_usr",digit(tenths/100)},
        {"num_010_usr",digit(tenths/10%10)},{"num_001_usr",digit(tenths%10)}}
        : Bindings{{"num_10_usr",digit(tenths/100)},{"num_01_usr",digit(tenths/10%10)}};
    render.afp("song_row",panel ? decimal?"panel_num_3":"panel_num_2" : decimal?"sel_num_3":"sel_num_2",
               "0",0,false,bounds,digits);
}

void drawLevelBadge(Render& render, std::string_view difficulty, int tenths, Rect bounds) {
    render.image("song_row/level_sel_"+lower(difficulty)+".png",bounds);
    drawDifficultyDigits(render, tenths, bounds, false);
}

void drawHorizontalLevel(Render& render, const Selection& track, Rect bounds, float numberScaleY) {
    const float scale = bounds.w / 200;
    const float baseline = bounds.y + 34 * scale;
    render.image("song_row/level_small_" + lower(track.label) + ".png", bounds);
    render.pushTransform({1, 0, 0, 0, numberScaleY, baseline * (1 - numberScaleY)});
    render.text(levelString(track.level), bounds.x+129*scale, baseline, 24*scale,
                White, TextAlign::Center, 96*scale, TextFont::Display);
    render.popTransform();
}

} // namespace sdvx
