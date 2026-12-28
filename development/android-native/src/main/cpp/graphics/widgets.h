#pragma once

#include "game.h"
#include "graphics/render.h"

namespace sdvx {

std::string gradeAsset(std::string_view grade);
std::string outcomeAsset(std::string_view outcome);
std::string bpmString(const Selection& track);
std::string levelString(int tenths);

void drawDifficultyDigits(Render&, int tenths, Rect bounds, bool panel);
void drawLevelBadge(Render&, std::string_view difficulty, int tenths, Rect bounds);
void drawHorizontalLevel(Render&, const Selection&, Rect bounds, float numberScaleY = 1);
void drawSkillPanel(Render&, int level, int name, Rect bounds, int frame = 0);
ImageBinding skillPanelBinding(Render&, int level, int name, int frame);
void playProfileCard(Render&, Rect bounds, const PlayerCard&, bool cpu = false);
void drawProfileCard(Render&, Rect bounds, const PlayerCard&, bool cpu = false);
PlayerCard cpuCard(int seat);
void drawForceWidget(Render&, Rect bounds, int force);

} // namespace sdvx
