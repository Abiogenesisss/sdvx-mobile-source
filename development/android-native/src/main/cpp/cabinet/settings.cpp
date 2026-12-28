#include "cabinet/cabinet.h"
#include "cabinet/common.h"

#include <SDL3/SDL_scancode.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace sdvx {

using namespace cabinet_detail;

void Cabinet::openSettings() {
    songPromptPending_ = false;
    settingsReturn_ = page_;
    coveredAt_ = entered_;
    page_ = Page::Settings;
    entered_ = now_;
    optionFocus_ = 0;
    optionPopup_ = -1;
    settingsLeavingAt_ = -1;
    nextSettingsTab_.reset();
    playTab_ = settingsReturn_ == Page::Room || settingsReturn_ == Page::Matchmake ? 1 : 0;
    settingsTab_ = SettingsTab::General;
    bindTarget_ = -1;
    searchEditing_ = false;
    resetInput();
    play("menu/audio/cursor/se_04_cursor004_submonitor1.wav");
}

double Cabinet::settingsDuration(std::string_view clip) const {
    if (playTab_ != 1 || settingsTab_ == SettingsTab::Controller) return 0;
    return render_.afpDuration("settings", "page_option", clip);
}

void Cabinet::switchSettingsTab(SettingsTab tab) {
    optionPopup_ = -1;
    bindTarget_ = -1;
    settingsLeavingAt_ = now_;
    nextSettingsTab_ = tab;
    resetInput();
    play("menu/audio/cursor/se_04_cursor004_submonitor1.wav");
}

void Cabinet::activateBinding(int control) {
    bindingFocus_ = control;
    bindTarget_ = control < ButtonCount ? control : -1;
    if (bindTarget_ >= 0) return;
    const bool joystick = controllerMode_ == ControllerMode::Joystick;
    auto& keys = joystick ? controllerMap_ : keyMap_;
    auto& swapped = joystick ? controllerLeftUsesY_ : leftUsesX_;
    auto& reverse = joystick ? controllerReverse_ : reverse_;
    switch (control) {
    case Axes: swapped = !swapped; break;
    case ReverseLeft: case ReverseRight: reverse[control - ReverseLeft] = !reverse[control - ReverseLeft]; break;
    case ResetBindings:
        keys = joystick ? DefaultControllerKeys : DefaultKeys;
        swapped = false;
        reverse.fill(false);
        break;
    }
    calibration_.fill(0);
    resetInput();
    saveProfile();
}

int Cabinet::optionValue(Option option) const {
    switch (option) {
    case Option::Speed: return static_cast<int>(std::lround(options_.speed * 100));
    case Option::Judgment: return options_.timingValue(0);
    case Option::Display: return options_.timingValue(1);
    case Option::Brightness: return options_.brightness;
    case Option::Timing: return options_.cueStyle;
    case Option::Position: return options_.timingPosition;
    case Option::Mirror: return options_.randomMode;
    case Option::Score: return options_.exScore;
    case Option::SCritical: return options_.sCritical;
    case Option::TimingColor: return options_.timingColor;
    case Option::Rate: return options_.ultra ? 2 : options_.excessive;
    case Option::Ars: return options_.ars;
    case Option::LeftColor: return options_.leftColor;
    case Option::RightColor: return options_.rightColor;
    case Option::Retry: return options_.autoRetry;
    case Option::Constant: return options_.constantSpeed;
    case Option::TimingMs: return options_.timingMsStyle;
    case Option::SystemVoice: return options_.systemVoice;
    case Option::ValkyrieEffect: return options_.valkyrieEffect;
    case Option::Rank: return options_.showRank;
    case Option::Average: return options_.average;
    case Option::Challenge: return options_.challenge;
    case Option::Target: return options_.target;
    case Option::BestScore: return options_.bestScore;
    case Option::AutoPlay: return options_.autoPlay;
    case Option::Nemsys: return options_.nemsys;
    case Option::LanePreview: return lanePreview_.has_value();
    case Option::Count: break;
    }
    return 0;
}

std::string Cabinet::optionLabel(Option option) const {
    const int value = optionValue(option);
    char formatted[24];
    switch (option) {
    case Option::Speed: std::snprintf(formatted, sizeof(formatted), "%.2f", value / 100.); return formatted;
    case Option::Judgment: case Option::Display:
        return options_.fineTiming[option == Option::Display] ? (value > 0 ? "+" : "") + std::to_string(value) + "ms"
                                                             : std::to_string(value);
    case Option::Brightness: return std::to_string(value) + "%";
    case Option::Timing: return std::array{"OFF", "NEAR", "CRITICAL", "ALL"}[value];
    case Option::Position: return std::array{"STANDARD", "LOWER", "UPPER+", "UPPER", "OFF"}[value];
    case Option::Score: return value ? "EX SCORE" : "NORMAL";
    case Option::Rate: return std::array{"EFFECTIVE", "EXCESSIVE", "ULTRA"}[value];
    case Option::LeftColor: case Option::RightColor: return std::array{"BLUE", "RED", "GREEN", "YELLOW"}[value];
    default: return value ? "ON" : "OFF";
    }
}

void Cabinet::adjust(Option option, int steps) {
    if (lockedScoreOptions() && (option == Option::Score || option == Option::SCritical)) return;
    if (page_ == Page::Settings && settingsReturn_ != Page::Room && lightStart()
        && (option == Option::Ars || option == Option::Score || option == Option::SCritical)) return;
    const int value = optionValue(option) + steps * (option == Option::Brightness ? 25 : 1);
    switch (option) {
    case Option::Speed: options_.speed = std::clamp(value, 100, 1000) / 100.; break;
    case Option::Judgment: case Option::Display: options_.setTimingValue(option == Option::Display, value); break;
    case Option::Brightness: options_.brightness = std::clamp(value, 50, 100); break;
    case Option::Timing: options_.cueStyle = std::clamp(value, 0, 3); break;
    case Option::Position: options_.timingPosition = std::clamp(value, 0, 4); break;
    case Option::Mirror:
        options_.randomMode = std::clamp(value, 0, 4);
        options_.mirror = options_.randomMode == 2 || options_.randomMode == 3;
        break;
    case Option::Score: options_.exScore = value > 0; break;
    case Option::SCritical:
        options_.sCritical = value > 0;
        if (!options_.sCritical) options_.ultra = false;
        break;
    case Option::TimingColor: options_.timingColor = value > 0; break;
    case Option::Rate:
        options_.excessive = value > 0;
        options_.ultra = value >= 2 && optionChoices(option) == 3;
        break;
    case Option::Ars: options_.ars = value > 0; break;
    case Option::LeftColor: options_.leftColor = std::clamp(value, 0, 3); break;
    case Option::RightColor: options_.rightColor = std::clamp(value, 0, 3); break;
    case Option::Retry: options_.autoRetry = value > 0; break;
    case Option::Constant: options_.constantSpeed = value > 0; break;
    case Option::TimingMs: options_.timingMsStyle = std::clamp(value, 0, 3); break;
    case Option::SystemVoice:
        options_.systemVoice = value > 0;
        audio_.setNarrationEnabled(options_.systemVoice);
        break;
    case Option::ValkyrieEffect: options_.valkyrieEffect = value > 0; break;
    case Option::Rank: options_.showRank = value > 0; break;
    case Option::Average: options_.average = value > 0; break;
    case Option::Challenge: options_.challenge = std::clamp(value, 0, 3); break;
    case Option::Target: options_.target = std::clamp(value, 0, 4); break;
    case Option::BestScore: options_.bestScore = std::clamp(value, 0, 2); break;
    case Option::AutoPlay: options_.autoPlay = value > 0; break;
    case Option::Nemsys: options_.nemsys = wrap(value, NemsysSkinCount); break;
    case Option::LanePreview:
        if (value > 0 && audio_.preview("selection_ui/audio/lanespeed.flac", 1, true)) {
            lanePreview_.emplace();
            resetInput();
        }
        break;
    case Option::Count: break;
    }
}

int Cabinet::optionChoice(Option option) const {
    if (lockedScoreOptions() && (option == Option::Score || option == Option::SCritical)) return 1;
    if (option == Option::Brightness) return (100 - options_.brightness) / 25;
    if (option == Option::Position) return std::array{2,3,0,1,4}[options_.timingPosition];
    if (option == Option::Rate) return std::min(optionValue(option), optionChoices(option) - 1);
    return optionValue(option);
}

int Cabinet::optionChoices(Option option) const {
    if (option == Option::Rate)
        return options_.sCritical && (page_ != Page::Settings || settingsReturn_ == Page::Room
                                      || !lightStart()) ? 3 : 2;
    if (option == Option::Position) return 5;
    if (option == Option::Brightness || option == Option::BestScore) return 3;
    if (option == Option::Timing || option == Option::TimingMs || option == Option::Challenge) return 4;
    if (option == Option::Mirror || option == Option::Target) return 5;
    if (option == Option::LeftColor || option == Option::RightColor) return 4;
    return 2;
}

void Cabinet::chooseOption(Option option, int choice) {
    int value = choice;
    if (option == Option::Brightness) value = 100 - choice * 25;
    if (option == Option::Position) value = std::array{2,3,0,1,4}[choice];
    adjust(option,(value-optionValue(option))/(option == Option::Brightness ? 25 : 1));
    play("menu/audio/cursor/se_04_cursor005_submonitor2.wav");
}

std::string_view Cabinet::optionArtwork(Option option, int choice) const {
    switch(option) {
    case Option::Position: return std::array{"upper_plus","upper","standard","lower","option_off"}[choice];
    case Option::Timing: case Option::TimingMs: return std::array{"early_late_off","early_late_near","early_late_critical","early_late_all"}[choice];
    case Option::Brightness: return std::array{"bg_100per","bg_75per","bg_50per"}[choice];
    case Option::Mirror: return std::array{"option_off","random","mirror","mirror_rondom","rondom_s"}[choice];
    case Option::Challenge: return std::array{"option_off","challenge_target","challenge_puc","challenge_uc"}[choice];
    case Option::Target: return std::array{"challenge_matching","challenge_hiscore","challenge_s","challenge_aaaplus","challenge_aaa"}[choice];
    case Option::BestScore: return std::array{"best_score_new","best_score_all","best_score_all_konasute"}[choice];
    case Option::Rate: return std::array{"effective_rate", "excessive_rate", "ultra_rate"}[choice];
    case Option::LeftColor: case Option::RightColor:
        return std::array{"panel_linecoler_blue","panel_linecoler_red","panel_linecoler_green","panel_linecoler_yellow"}[choice];
    case Option::Score: return "score_style";
    case Option::Constant: return "fix";
    default: return choice ? "option_on" : "option_off";
    }
}

void Cabinet::updateSettings() {
    if (page_ == Page::Settings && settingsLeavingAt_ >= 0
        && now_ - settingsLeavingAt_ >= settingsDuration("out")) {
        if (nextSettingsTab_) {
            settingsTab_ = *nextSettingsTab_;
            nextSettingsTab_.reset();
            optionFocus_ = 0;
            bindingFocus_ = 0;
            calibration_.fill(0);
            entered_ = now_;
        } else {
            page_ = settingsReturn_;
            entered_ = coveredAt_;
            if (page_ == Page::Songs && wheel_ == Wheel::Songs) previewAt_ = now_ + SongPreviewDelay;
        }
        settingsLeavingAt_ = -1;
        resetInput();
    }
    if (page_ == Page::Settings
        && ((settingsReturn_ == Page::Songs && sessionType_ != StartType::Premium && now_ - coveredAt_ >= songTime())
            || (settingsReturn_ == Page::Matching && now_ - coveredAt_ >= MatchTime)
            || (settingsReturn_ == Page::Matchmake && now_ >= battleMatch_.deadline))) {
        if (lanePreview_) {
            lanePreview_.reset();
            audio_.stopPreview(true);
        }
        saveProfile();
        page_ = settingsReturn_;
        entered_ = coveredAt_;
        settingsLeavingAt_ = -1;
        nextSettingsTab_.reset();
        bindTarget_ = -1;
        optionPopup_ = -1;
        resetInput();
    }
}

void Cabinet::inputLanePreview(const GameInput& input) {
    using Type = GameInput::Type;
    bool exit = input.type == Type::Back;
    if (input.type == Type::TouchUp)
        exit = menuTarget(input.x, input.y) != nullptr;
    if (input.type == Type::Rotary || input.type == Type::Scroll) {
        if (held_[Start]) {
            knobRemainder_[0] += input.left + input.right;
            const int steps = static_cast<int>(knobRemainder_[0] / 20);
            knobRemainder_[0] -= steps * 20;
            adjust(Option::Speed, steps * 5);
        }
    } else if (input.type == Type::KeyDown || input.type == Type::KeyUp) {
        const bool down = input.type == Type::KeyDown;
        if (input.button >= 0) {
            const auto button = input.button;
            const bool pressed = down && !held_[button] && !input.repeat;
            held_[button] = down;
            if (pressed && button <= BTD) {
                lanePreview_->update(audio_.previewPositionMs());
                lanePreview_->press(button, now_, input.time, options_);
            }
            exit |= pressed && (button == Back || (held_[FXL] && held_[FXR]));
        } else if (down && !input.repeat) {
            switch (input.key) {
            case SDL_SCANCODE_KP_2: adjust(Option::Judgment, -1); break;
            case SDL_SCANCODE_KP_8: adjust(Option::Judgment, 1); break;
            case SDL_SCANCODE_KP_3: adjust(Option::Display, -1); break;
            case SDL_SCANCODE_KP_9: adjust(Option::Display, 1); break;
            default: break;
            }
        }
    }
    if (exit) {
        lanePreview_.reset();
        audio_.stopPreview(true);
        resetInput();
        saveProfile();
    }
}

void Cabinet::confirmSettings() {
    if (playTab_ == 0) {
        playTab_ = 1;
        entered_ = now_;
        play("menu/audio/cursor/se_04_cursor004_submonitor1.wav");
        return;
    }
    if (controllerSettings()) {
        if (bindingFocus_ < BindingControlCount) activateBinding(bindingFocus_);
        else switchSettingsTab(SettingsTab::General);
        return;
    }
    if (playTab_ == 1 && optionFocus_ == ControllerTabFocus) {
        switchSettingsTab(SettingsTab::Controller);
        return;
    }
    if (playTab_ == 2) {
        searchEditing_ = false;
        searchComposition_.clear();
        if (searchMatches_.empty() || activeCourse_ || arena_ || (megamix_ && settingsReturn_ == Page::Matching)) return;
        const int selected = searchMatches_[searchFocus_];
        if (settingsReturn_ == Page::Songs && selected != visibleSongs_[songIndex_]) audio_.stopPreview();
        const auto kind = blasterFolder() ? FolderKind::BlasterGate : FolderKind::All;
        rebuildFolders();
        activeFolder_ = folderIndex(kind);
        wheel_ = Wheel::Songs;
        rebuildSongs();
        songIndex_ = int(std::ranges::find(visibleSongs_, selected) - visibleSongs_.begin());
        chartIndex_ = displayChart(song());
        // A new song chosen from Matching must pass the normal difficulty confirmation.
        if (settingsReturn_ == Page::Matching) settingsReturn_ = Page::Songs;
        back();
        return;
    }
    if (playTab_ == 1 && optionPopup_ < 0 &&
        (optionFocus_ == static_cast<int>(Option::Judgment) || optionFocus_ == static_cast<int>(Option::Display))) {
        options_.toggleTimingPrecision(optionFocus_ == static_cast<int>(Option::Display));
        play(Decide);
        return;
    }
    if (playTab_ == 1 && optionPopup_ < 0 &&
        (optionFocus_ == static_cast<int>(Option::LanePreview) || optionFocus_ == static_cast<int>(Option::Ars))) {
        const auto option = static_cast<Option>(optionFocus_);
        adjust(option, 1 - 2 * optionValue(option));
        return;
    }
    if (optionPopup_ >= 0) optionPopup_ = -1;
    else back();
}

} // namespace sdvx
