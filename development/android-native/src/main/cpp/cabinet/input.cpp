#include "cabinet/cabinet.h"
#include "cabinet/common.h"
#include "crew/catalog.h"

#include <RmlUi/Core.h>
#include <SDL3/SDL_scancode.h>
#include <algorithm>
#include <cmath>

namespace sdvx {

const std::array<int, ButtonCount> cabinet_detail::DefaultKeys{
    SDL_SCANCODE_D, SDL_SCANCODE_F, SDL_SCANCODE_J, SDL_SCANCODE_K,
    SDL_SCANCODE_C, SDL_SCANCODE_M, SDL_SCANCODE_RETURN, SDL_SCANCODE_ESCAPE, SDL_SCANCODE_F1
};

int Cabinet::mappedButton(int key) const {
    if (key == SDL_SCANCODE_UNKNOWN) return -1;
    const auto it = std::find(keyMap_.begin(), keyMap_.end(), key);
    return it == keyMap_.end() ? -1 : static_cast<int>(it - keyMap_.begin());
}

int Cabinet::mappedControllerButton(int key) const {
    if (key <= 0) return -1;
    const auto it = std::find(controllerMap_.begin(), controllerMap_.end(), key);
    return it == controllerMap_.end() ? -1 : static_cast<int>(it - controllerMap_.begin());
}

float Cabinet::rotaryDelta(int side, float dx, float dy) const {
    if (controllerMode_ == ControllerMode::Joystick) {
        const bool useY = side == 0 ? controllerLeftUsesY_ : !controllerLeftUsesY_;
        return (useY ? dy : dx) * (controllerReverse_[side] ? -1.f : 1.f);
    }
    const bool useX = side == 0 ? leftUsesX_ : !leftUsesX_;
    return (useX ? dx : dy) * (reverse_[side] ? -1.f : 1.f);
}

void Cabinet::resetInput() {
    held_.fill(false);
    knobRemainder_.fill(0);
    fxCombined_ = false;
    startUsed_ = false;
    resultRetryAt_ = -1;
    finger_.reset();
    gaugeDrag_ = nullptr;
    dragged_ = false;
    stickerDragging_ = false;
}

void Cabinet::input(const GameInput& input) {
    if (startup_) return;
    using Type = GameInput::Type;
    if (input.type == Type::FocusLost) {
        bindTarget_ = -1;
        resetInput();
        return;
    }
    if (input.type == Type::TouchCancel) {
        if (finger_ == input.finger) resetInput();
        return;
    }
    if (!displayReady_ || (page_==Page::Songs && songOverlayOutAt_>=0) || (page_ == Page::Pin && entryNext_)
        || (page_ == Page::Songs && megamixLevels() && megamix_->leaving >= 0)
        || (page_ == Page::Credit && paymentAcceptedAt_ >= 0 && (paymentReceiptAt_ < 0 || paymentReceiptOutAt_ >= 0))
        || transition_ || roomDepartureAt_ >= 0 || page_ == Page::Stage || (page_ == Page::Exit && exitDecidedAt_ > 0)
        || (page_ == Page::Settings && (settingsLeavingAt_ >= 0 || now_ - entered_ < settingsDuration("in")))
        || (page_ == Page::Crew && crewLeavingAt_ >= 0)
        || (page_ == Page::Generator && generatorPhase_ >= 2)) return;
    if (lanePreview_) return inputLanePreview(input);
    if (messageUntil_ > now_) {
        if (input.type == Type::Back || input.type == Type::TouchUp || (input.type == Type::KeyDown && !input.repeat)) {
            messageUntil_ = 0;
            resetInput();
        }
        return;
    }
    if (achievementPopupAt_ >= 0) {
        if (input.type == Type::Back || input.type == Type::TouchUp || (input.type == Type::KeyDown && !input.repeat)) {
            achievementPopupAt_ = -1;
            resetInput();
        }
        return;
    }
    if (wantsTextInput()) {
        if (input.type == Type::Composition) { searchComposition_ = input.text; return; }
        if (input.type == Type::Text) {
            searchQuery_ += input.text;
            searchComposition_.clear();
            searchSongs();
            return;
        }
        if (input.type == Type::KeyDown) {
            if (input.key == SDL_SCANCODE_BACKSPACE && !searchQuery_.empty()) {
                size_t end = searchQuery_.size() - 1;
                while (end && (static_cast<unsigned char>(searchQuery_[end]) & 0xc0) == 0x80) --end;
                searchQuery_.erase(end);
                searchSongs();
            } else if (input.key == SDL_SCANCODE_RETURN || input.key == SDL_SCANCODE_KP_ENTER) {
                searchEditing_ = false;
                searchComposition_.clear();
            }
            // Typing controller-bound letters must never trigger game actions.
            return;
        }
        if (input.type == Type::KeyUp) return;
        if (input.type == Type::Back) { searchEditing_ = false; searchComposition_.clear(); return; }
    }
    if (input.type == Type::Back) {
        back();
        return;
    }
    if (input.type == Type::Rotary || input.type == Type::Scroll) {
        const std::array movement{input.left, input.right};
        if (page_ == Page::Matching) {
            if (!held_[Start]) return;
            startUsed_ |= movement[0] != 0 || movement[1] != 0;
        }
        if (controllerSettings()) {
            for (int side = 0; side < 2; ++side)
                calibration_[side] = std::clamp(calibration_[side] + movement[side], -360.f, 360.f);
        }
        int formatStep = 0;
        for (int side = 0; side < 2; ++side) {
            knobRemainder_[side] += movement[side];
            int steps = static_cast<int>(knobRemainder_[side] / 20);
            knobRemainder_[side] -= steps * 20.f;
            if (page_ == Page::BattleFormat || page_ == Page::Matchmake) {
                formatStep += (steps > 0) - (steps < 0);
                continue;
            }
            if (page_ == Page::Songs && megamixLevels()) {
                // 18027e6ee / 18027e82d. Physical reports accelerate row
                // travel, while one report changes at most one difficulty.
                if (side == 0) steps = (steps > 0) - (steps < 0);
                else if (std::abs(steps) >= 4) steps *= 2;
                else if (std::abs(steps) >= 2) steps = steps * 3 / 2;
            }
            rotate(side, steps);
        }
        if (formatStep) rotate(1, formatStep);
        return;
    }
    if (input.type == Type::TouchDown || input.type == Type::TouchMove || input.type == Type::TouchUp)
        return inputTouch(input);
    inputKey(input);
}

void Cabinet::inputKey(const GameInput& input) {
    using Type = GameInput::Type;
    const bool down = input.type == Type::KeyDown;
    const int key = input.key;
    if (controllerSettings() && bindTarget_ >= 0) {
        if (!down || input.repeat) return;
        const bool joystick = controllerMode_ == ControllerMode::Joystick;
        if (key == SDL_SCANCODE_ESCAPE && (joystick || bindTarget_ != Back)) {
            bindTarget_ = -1;
        } else if (const int binding = joystick ? input.controllerKey : key; binding > 0) {
            auto& keys = joystick ? controllerMap_ : keyMap_;
            const auto previous = std::find(keys.begin(), keys.end(), binding);
            if (previous != keys.end()) *previous = keys[bindTarget_];
            keys[bindTarget_] = binding;
            play(Decide);
            bindTarget_ = -1;
            resetInput();
            saveProfile();
        }
        return;
    }
    if (down && !input.repeat) {
        if (input.button < 0 && ((page_ == Page::Pin && entryStep_ == EntryStep::Pin)
            || (page_ == Page::Matchmake && battleMatch_.phase == BattleMatch::Phase::RoomCode))) {
            int digit = -1;
            if (key >= SDL_SCANCODE_1 && key <= SDL_SCANCODE_9) digit = key - SDL_SCANCODE_1 + 1;
            else if (key >= SDL_SCANCODE_KP_1 && key <= SDL_SCANCODE_KP_9) digit = key - SDL_SCANCODE_KP_1 + 1;
            else if (key == SDL_SCANCODE_0 || key == SDL_SCANCODE_KP_0) digit = 0;
            if (digit >= 0 || key == SDL_SCANCODE_BACKSPACE) {
                if (page_ == Page::Matchmake) { matchDigit(digit); return; }
                constexpr std::array digitKeys{9, 6, 7, 8, 3, 4, 5, 0, 1, 2};
                enterPinKey(digit < 0 ? 11 : digitKeys[digit]);
                return;
            }
        }
        if (input.button < 0 && (key == SDL_SCANCODE_F2 || key == SDL_SCANCODE_KP_PLUS)) {
            credit();
            return;
        }
        if (input.button < 0 && (key == SDL_SCANCODE_KP_00 || key == SDL_SCANCODE_KP_0) && sessionType_ == StartType::Premium
            && !practiceExpired() && (page_ == Page::Matching || page_ == Page::Result)) {
            options_.autoRetry = !options_.autoRetry;
            saveProfile();
            play(Cursor);
            return;
        }
        if (input.button < 0 && key == SDL_SCANCODE_KP_0 && (page_ == Page::Matching || page_ == Page::Result)) {
            characterView_ = !characterView_;
            return;
        }
        if (input.button < 0 && (key == SDL_SCANCODE_ESCAPE || key == SDL_SCANCODE_AC_BACK)) {
            back();
            return;
        }
    }
    if (input.button >= 0) {
        const int button = input.button;
        const bool wasHeld = held_[button];
        held_[button] = down;
        if (button == Subscreen) {
            if (down && !wasHeld && !input.repeat) {
                if (page_ == Page::Room || page_ == Page::Matching ||
                    (page_ == Page::Songs && !megamixLevels() && !songConfirm_ && !sortOpen_)) openSettings();
                else if (page_ == Page::Matchmake) toggleMatchPad();
                else if (page_ == Page::Settings) back();
            }
            return;
        }
        if (button <= BTD && down && !wasHeld && !input.repeat && canEndPremium()
            && held_[BTA] && held_[BTB] && held_[BTC] && held_[BTD]) {
            requestPremiumExit();
            return;
        }
        if (button == Back && down && !input.repeat) {
            back();
            return;
        }
        if (button == FXL || button == FXR) {
            if (down && !wasHeld && held_[FXL] && held_[FXR]) {
                fxCombined_ = true;
                if (page_ == Page::Songs && megamixLevels()) {
                    if (megamix_->canReturnToSongs()) backMegamix();
                }
                else if (page_==Page::Songs && songConfirm_) closeSongOverlay(false);
                else if (page_ == Page::Songs && !sortOpen_) openSettings();
                else if (page_ == Page::Matching) openSettings();
                else if (page_ == Page::Summary && arena_) switchArenaResult();
                else if (page_ == Page::Room) enter(Page::Crew);
                else if (page_ == Page::Settings) back();
                else if (page_ == Page::Generator || page_ == Page::Valkyrie) go(Page::Room);
                return;
            }
            if (!down && wasHeld && !held_[FXL] && !held_[FXR]) {
                if (!fxCombined_) {
                    if (page_ == Page::Songs) {
                        if (!megamixLevels() && !songConfirm_ && (!sortOpen_ || button == FXR))
                            toggleWheel(button == FXL ? Wheel::Folder : Wheel::Sort);
                    }
                    else if (page_ == Page::Settings) rotate(0, button == FXL ? -1 : 1);
                    else if (page_ == Page::Crew && button == FXL) cancelCrew();
                    else if (button == FXL && page_ != Page::Pin && page_ != Page::Generator
                             && page_ != Page::Valkyrie && page_ != Page::Result) back();
                }
                fxCombined_ = false;
            }
            return;
        }
        if (button == Start) {
            if (page_ == Page::Matching) {
                if (down && !wasHeld) {
                    startUsed_ = false;
                    knobRemainder_.fill(0);
                }
                if (!down && wasHeld) {
                    if (startUsed_) saveProfile();
                    else confirm();
                }
            } else if (page_ == Page::Result && sessionType_ == StartType::Premium) {
                if (down && !wasHeld && !input.repeat) {
                    if (practiceExpired() || resultVoicePending() || !forceDone_) confirm();
                    else resultRetryAt_ = std::min(input.time, now_);
                } else if (!down && wasHeld && resultRetryAt_ >= 0) {
                    const double duration = std::min(input.time, now_) - resultRetryAt_;
                    resultRetryAt_ = -1;
                    if (!practiceExpired() && duration >= PremiumRetryHoldMs) go(Page::Matching);
                    else confirm();
                }
            } else if (down && !input.repeat) confirm();
            return;
        }
        if (button < FXL && down && page_ == Page::Settings) {
            rotate(button < BTC ? 0 : 1, (button == BTA || button == BTC) ? -1 : 1);
            return;
        }
        if ((button == BTA || button == BTB) && down && !input.repeat && page_ == Page::Crew
            && roomTab_ == 3 && decorationTab_ == 2 && !stickerDragging_) {
            if (button == BTA) placeSticker(std::max(0, stickerFocus_));
            else removeSticker();
            return;
        }
        if ((button == BTC || button == BTD) && down && !input.repeat && page_ == Page::Crew) {
            rotate(1, button == BTC ? -1 : 1);
            return;
        }
    }
    if (!down || input.button >= 0) return;
    if (!input.repeat && (key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_KP_ENTER)) {
        confirm();
        return;
    }
    if (page_ == Page::Settings && playTab_ == 1 && settingsTab_ == SettingsTab::General) {
        switch (key) {
        case SDL_SCANCODE_KP_2: adjust(Option::Judgment, -1); return;
        case SDL_SCANCODE_KP_8: adjust(Option::Judgment, 1); return;
        case SDL_SCANCODE_KP_3: adjust(Option::Display, -1); return;
        case SDL_SCANCODE_KP_9: adjust(Option::Display, 1); return;
        default: break;
        }
    }
    switch (key) {
    case SDL_SCANCODE_LEFT: rotate(sortOpen_ ? 1 : 0, -1); break;
    case SDL_SCANCODE_RIGHT: rotate(sortOpen_ ? 1 : 0, 1); break;
    case SDL_SCANCODE_UP: rotate(1, page_ == Page::Settings || page_ == Page::Matching ? 1 : -1); break;
    case SDL_SCANCODE_DOWN: rotate(1, page_ == Page::Settings || page_ == Page::Matching ? -1 : 1); break;
    default: break;
    }
}

void Cabinet::inputTouch(const GameInput& input) {
    using Type = GameInput::Type;
    if (input.type == Type::TouchDown) {
        if (!finger_) {
            finger_ = input.finger;
            dragAnchor_ = touchStart_ = {input.x, input.y};
            touchDownAt_ = now_;
            dragged_ = false;
            if (page_ == Page::Matchmake && landscape()) {
                auto* target = menuTarget(input.x, input.y);
                battleMatch_.pressedDigit = target && target->GetAttribute<std::string>("data-action", "") == "battle-digit"
                    ? target->GetAttribute<int>("data-value", -2) : -2;
            }
            if (page_ == Page::Settings) {
                auto* target = menuTarget(input.x, input.y);
                if (target && target->GetAttribute<std::string>("data-action", "") == "gauge")
                    gaugeDrag_ = target;
            }
            if (page_ == Page::Crew && roomTab_ == 3 && decorationTab_ == 2
                && input.x >= StickerCanvas.x && input.x < StickerCanvas.x + StickerCanvas.w
                && input.y >= StickerCanvas.y && input.y < StickerCanvas.y + StickerCanvas.h) {
                const int column = int((input.x - StickerCanvas.x) / StickerCell);
                const int row = int((input.y - StickerCanvas.y) / StickerCell);
                activeSticker_ = -1;
                for (int i = 0; i < int(draftStickers_.size()); ++i) {
                    const auto& sticker = draftStickers_[i];
                    const auto& art = boardStickers_[sticker.index];
                    if (column < sticker.column || column >= sticker.column + art.columns
                        || row < sticker.row || row >= sticker.row + art.rows) continue;
                    activeSticker_ = i;
                    stickerDragOrigin_ = {sticker.column, sticker.row};
                    stickerDragging_ = true;
                    break;
                }
            }
        }
        return;
    }
    if (finger_ != input.finger) return;
    if (input.type == Type::TouchMove) {
        if (stickerDragging_) {
            auto& sticker = draftStickers_[activeSticker_];
            const auto& art = boardStickers_[sticker.index];
            PlacedSticker moved{sticker.index,
                std::clamp(stickerDragOrigin_[0] + int((input.x - touchStart_.x) / StickerCell), 0, StickerColumns - art.columns),
                std::clamp(stickerDragOrigin_[1] + int((input.y - touchStart_.y) / StickerCell), 0, StickerRows - art.rows)};
            for (int i = 0; i < int(draftStickers_.size()); ++i) {
                if (i == activeSticker_) continue;
                const auto& other = draftStickers_[i];
                const auto& otherArt = boardStickers_[other.index];
                if (moved.column < other.column + otherArt.columns && other.column < moved.column + art.columns
                    && moved.row < other.row + otherArt.rows && other.row < moved.row + art.rows) {
                    moved.column = moved.column < other.column + otherArt.columns / 2
                        ? other.column - art.columns : other.column + otherArt.columns;
                }
            }
            if (stickerFits(moved, draftStickers_, activeSticker_)) sticker = moved;
            return;
        }
        if (page_ == Page::Songs && megamixLevels()) {
            const float dx = input.x - dragAnchor_.x, dy = input.y - dragAnchor_.y;
            // Drag an owned jacket to exchange two picks.
            if (!megamix_->choosingRival() && touchStart_.y >= 632 && touchStart_.y < 856) {
                const auto column = [](float x) { return std::clamp(int((x-19) / 208), 0, 4); };
                const int from = column(dragAnchor_.x), to = column(input.x);
                if (from != to) {
                    megamix_->focus = from;
                    moveMegamix(1, to-from, true);
                    dragAnchor_ = {input.x, input.y};
                    dragged_ = true;
                }
                return;
            }
            const bool row = std::abs(dy) > std::abs(dx);
            const int steps = int(row ? dy / 63 : dx / 100);
            if (steps) {
                rotate(row ? 1 : 0, steps);
                dragAnchor_ = {input.x, input.y};
                dragged_ = true;
            }
            return;
        }
        if (page_==Page::Songs) {
            const float dx=input.x-touchStart_.x, dy=input.y-touchStart_.y;
            if (!songConfirm_ && !dragged_ && std::abs(dx)>80 && std::abs(dx)>std::abs(dy)*1.5f
                && ((sortOpen_ && dx>0) || (!sortOpen_ && touchStart_.x>=980 && dx<0))) {
                toggleWheel(Wheel::Sort); dragged_=true; return;
            }
            if (sortOpen_ || songConfirm_) {
                const float delta=sortOpen_?dragAnchor_.y-input.y:input.x-dragAnchor_.x;
                const float unit=sortOpen_?57.f:105.f;
                const int steps=int(delta/unit);
                if (steps) {
                    if (sortOpen_) dragAnchor_.y-=steps*unit; else dragAnchor_.x+=steps*unit;
                    rotate(sortOpen_ ? 1 : 0,steps); dragged_=true;
                }
                return;
            }
        }
        if (cardFilterOpen_) return;
        if (page_ == Page::Crew && roomTab_ == 1 && touchStart_.x >= CrewGrid.x && touchStart_.y >= CrewGrid.y) {
            const int rows = int((dragAnchor_.y - input.y) / 140);
            if (rows) {
                dragAnchor_.y -= rows * 140;
                const int last = std::max(0, (int(crewFamilies().size()) - 1) / 5 * 5 - 20);
                crewOffset_ = std::clamp(crewOffset_ + rows * 5, 0, last);
                dragged_ = true;
            }
            return;
        }
        if ((page_ == Page::Crew && roomTab_ == 4) || (page_ == Page::Settings && playTab_ == 3)) {
            const int steps = int((dragAnchor_.y - input.y) / 80);
            if (steps && touchStart_.y >= 331) {
                dragAnchor_.y -= steps*80;
                if (touchStart_.x < 560) achievementCategoryOffset_ = std::clamp(achievementCategoryOffset_+steps,0,int(AchievementFolders.size())-8);
                else rotate(1,steps);
                dragged_ = true;
            }
            return;
        }
        const bool roomList = page_ == Page::Crew && (roomTab_ == 2 || roomTab_ == 3)
            && touchStart_.x >= 1072 && touchStart_.y >= 276;
        const bool searchList = page_ == Page::Settings && playTab_ == 2 && touchStart_.x >= 879 && touchStart_.y >= 216;
        if (roomList || searchList) {
            const float stepSize = roomList && roomTab_ == 3 && decorationTab_ == 1 ? 140.f : 91.f;
            const int steps = int((dragAnchor_.y - input.y) / stepSize);
            if (steps) {
                dragAnchor_.y -= steps * stepSize;
                if (searchList) rotate(1, steps * 5);
                else if (roomTab_ == 2) cardOffset_ = std::clamp(cardOffset_ + steps*5, 0,
                    std::max(0, (int(visibleCards_.size()) - 1) / 5 * 5 - 15));
                else if (decorationTab_ == 1) decorationOffset_ = std::clamp(decorationOffset_ + steps, 0, std::max(0, int(boardBases_.size())-2));
                else if (decorationTab_ == 2) decorationOffset_ = std::clamp(decorationOffset_ + steps*5, 0,
                    std::max(0, (int(boardStickers_.size()) - 1) / 5 * 5 - 15));
                dragged_ = true;
            }
            return;
        }
        const bool skillLevelDrag = page_ == Page::Skill && std::abs(input.x - touchStart_.x) > std::abs(input.y - touchStart_.y);
        const bool vertical = (page_ == Page::Songs && touchStart_.x >= 510 && touchStart_.y > 160 && touchStart_.y < 1700)
            || page_ == Page::Mode || (page_ == Page::Skill && !skillLevelDrag);
        const bool horizontal = skillLevelDrag || (page_ == Page::Songs && touchStart_.x < 510 && touchStart_.y > 250);
        if (vertical || horizontal) {
            const float delta = vertical ? dragAnchor_.y - input.y : dragAnchor_.x - input.x;
            const float stepSize = vertical ? 92 : 105;
            const int steps = static_cast<int>(delta / stepSize);
            if (steps) {
                if (vertical) dragAnchor_.y -= steps * stepSize;
                else dragAnchor_.x -= steps * stepSize;
                rotate(vertical ? 1 : 0, steps);
                dragged_ = true;
            }
        }
        if (gaugeDrag_) {
            setGauge(*gaugeDrag_, input.y);
            dragged_ = true;
        }
        return;
    }
    finger_.reset();
    gaugeDrag_ = nullptr;
    if (stickerDragging_) { stickerDragging_ = false; return; }
    if (!dragged_) touch(input.x, input.y);
}

} // namespace sdvx
