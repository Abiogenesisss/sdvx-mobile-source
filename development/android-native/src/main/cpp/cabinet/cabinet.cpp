#include "cabinet/cabinet.h"
#include "platform/android.h"
#include "platform/application_clock.h"
#include "chart/automation.h"
#include "cabinet/common.h"

#include <RmlUi/Core.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

namespace sdvx {

using namespace cabinet_detail;

namespace {
// Use the original state counters 10 and 352 on the mobile 120 fps AFP clock.
constexpr double CautionOpenSoundAt = 10000. / 120, CautionCloseSoundAt = 352000. / 120;
constexpr double TitleCallAt = 240000. / 120;
constexpr auto ShutterIn = "flow/se_02_in006_shutter_nabra.wav";
constexpr auto TrackIn = "flow/se_02_in004_musicselect_shutter.wav";
constexpr auto TrackOut = "flow/se_03_out003_musicselect_shutter.wav";
constexpr auto KonamiSound = "startup/sd_sram04_logo_konami.wav";
} // namespace

Cabinet::Cabinet(Render& render, Audio& audio, bool showStartup)
    : render_(render), audio_(audio), navigator_(render, audio), keyMap_(DefaultKeys) {
    if (showStartup) {
        startup_.emplace();
        return;
    }
    loadCatalogs();
    prepareProfile();
    render_.prefetchAfp("title_original", "title", "in", true);
    openDocument();
    now_ = SDL_GetTicksNS() / 1000000.0;
    enter(Page::Title);
}

void Cabinet::prepareProfile() {
    loadProfile();
    rebuildFolders();
    activeFolder_ = 0;
    rebuildSongs();
    updateAchievements();
    stageOptions_ = options_;
}

void Cabinet::openDocument() {
    if (auto* ui = render_.ui()) {
        document_ = ui->LoadDocument("ui/cabinet.rml");
        if (!document_) throw std::runtime_error("Missing ui/cabinet.rml");
        document_->Show();
        inputDocument_ = ui->LoadDocument("ui/menu-input.rml");
        if (!inputDocument_) throw std::runtime_error("Missing ui/menu-input.rml");
        inputDocument_->Show();
    }
}

void Cabinet::closeDocuments() {
    if (inputDocument_) inputDocument_->Close();
    if (document_) document_->Close();
    inputDocument_ = document_ = nullptr;
    inputView_ = gaugeDrag_ = nullptr;
    pendingFields_.clear();
    visibleFields_.clear();
    uiLayers_.clear();
}

void Cabinet::preload() {
    if (startup_ && startup_->started < 0) {
        startup_->started = applicationTime();
        startup_->catalogs = std::async(std::launch::async, &Cabinet::loadCatalogs, this);
        audio_.prepareSample(KonamiSound, 1);
        // Compile the shared Cubism programs once the static warning has been presented.
        CrewModel::prepareShaders();
    }
    if (menuWarmup_ == MenuWarmup::Queued) return;
    if (menuWarmup_ == MenuWarmup::Pending) {
        if (startup_) {
            render_.queueImage(StartupKonami);
            render_.queueImage(StartupAmusement);
        }
        static constexpr std::string_view folders[]{
            "title_original", "shutter_nabla", "entry_original", "entry_wait", "entry_profile", "entry_checkin",
            "mode_flow", "room_flow", "caution_original", "cabinet_timer", "menu", "selection_ui", "song_row",
            "crew_selector", "crew_selector/background", "subscreen", "settings",
            "track_intro", "next_area", "matching", "stage_ready", "ex_track",
            "result_original", "result_score", "result_gauge", "result_profile"
        };
        render_.queueAfpData(folders);
        menuWarmup_ = MenuWarmup::Parsing;
        return;
    }
    if (!render_.afpDataReady()) return;
    menuWarmup_ = MenuWarmup::Queued;
    if (startup_) render_.queueAfp("title_original", "title", "in");
    render_.queueAfp("shutter_nabla", "shutter_default", "in");
    render_.queueAfp("shutter_nabla", "shutter_default", "out");
    render_.queueAfp("entry_original", "entry_07", "in");
    render_.queueAfp("entry_wait", "win_connect", "in");
    render_.queueAfp("entry_profile", "entry_02_id", "in");
    render_.queueAfp("entry_checkin", "win_paseli_gray", "in");
    render_.queueAfp("entry_checkin", "win_paseli_green", "in");
    render_.queueAfp("entry_checkin", "win_paseli_yellow", "in");
    render_.queueAfp("mode_flow", "mode_select", "in");
    render_.queueAfp("mode_flow", "mode_current", "in");
    render_.queueAfp("room_flow", "room_1", "in");
    render_.queueAfp("room_flow", "cursor", "in");
    render_.queueAfp("room_flow", "cursor", "decide");
    render_.queueAfp("room_flow", "cursor", "out");
    render_.queueAfp("caution_original", "caution", "0");
    render_.queueAfp("menu", "bg_room", "60");
    render_.queueAfp("menu", "ms_sel", "in_end");
    render_.queueAfp("menu", "cursor", "60");
    render_.queueAfp("menu", "operation_ms_sel", "operation_01");
    render_.queueAfp("song_row", "panel_music", "60");
    render_.queueAfp("selection_ui", "panel_folder", "in_end");
    render_.queueAfp("selection_ui", "panel_folder_sub", "in_end");
    render_.queueAfp("selection_ui", "window_select", "in");
    render_.queueImage("selection_ui/tex/cursor_level.png");
    render_.queueAfp("selection_ui", "sort", "in");
    for (const auto path : {"selection_ui/panel_effective.png", "selection_ui/panel_excessive.png",
                            "selection_ui/panel_excessive_ars.png", "selection_ui/panel_ultra.png",
                            "selection_ui/panel_ultra_ars.png"})
        render_.queueImage(path);
    for (const auto label : {"adv", "exh", "grv", "hvn", "inf", "mxm", "nbl", "nov", "ult", "vvd", "xcd"})
        render_.queueImage(std::string("song_row/level_sel_") + label + ".png");
    for (int digit = 0; digit < 10; ++digit) {
        render_.queueImage("next_area/num_level_" + std::to_string(digit) + ".png");
        render_.queueImage("cabinet_timer/num_time_" + std::to_string(digit) + ".png");
    }
    render_.queueAfp("next_area", "loading", "loading_in");
    render_.queueAfp("next_area", "loading", "loading_loop");
    render_.queueAfp("next_area", "loading", "loading_out");
    render_.queueAfp("matching", "ready", "matching_in");
    render_.queueAfp("matching", "maching_ue", "mat_in");
    render_.queueAfp("matching", "maching_ue", "mat_loop");
    render_.queueAfp("matching", "hispeed", "hispeed_in");
    render_.queueImage("menu/art/bg_iseki.png");
    for (const auto path : {ShutterIn, ShutterOut, TrackIn, TrackOut, DifficultyOpen, DifficultyClose,
            EntryOpenLow, EntryCloseLow,
            "flow/se_08_big03_musicselect_nextarea.wav", "flow/se_01_short002_matching_ok.wav",
            "flow/se_08_big02_matching_ready2.wav", "stage_ready/ready.wav"})
        audio_.prepareSample(path);
}

Cabinet::~Cabinet() {
    closeDocuments();
}

void Cabinet::releaseGraphics() {
    closeDocuments();
    resultRecordArtReady_ = false;
    controllerTabLabelReady_ = false;
    navigator_.releaseGraphics();
}

void Cabinet::restoreGraphics() {
    menuWarmup_ = MenuWarmup::Pending;
    navigator_.restoreGraphics();
    if (!startup_ || startup_->profileReady) openDocument();
    profileCacheState_.fill(-2);
    entryProfileReady_ = false;
    modeLabelsReady_ = false;
    blasterMaskText_ = {};
    battleMatch_.labelsReady = false;
    if (megamix_) megamix_->labelsReady = false;
    if (arena_) arena_->labelsReady = false;
    if (blasterUnlock_) blasterUnlock_->artReady = false;
    nextAreaLabelsReady_ = false;
    matchingCardReady_ = false;
}

void Cabinet::play(std::string_view path, float gain) { audio_.sfx(path, gain); }

void Cabinet::notice(std::string text) {
    message_ = std::move(text);
    messageUntil_ = now_ + 2600;
}

void Cabinet::setDisplayReady(bool ready, double now) {
    if (!ready && displayReady_) {
        displayWaitingAt_ = now;
        resetInput();
    } else if (ready && !displayReady_) {
        // Orientation changes are asynchronous. Start the submonitor's authored
        // entrance only after its surface is visible; session clocks keep running.
        if (landscape()) entered_ += now - displayWaitingAt_;
        if (page_ == Page::Matchmake && landscape()) battleMatch_.padAt = now;
        if (transition_) transition_->started += now - displayWaitingAt_;
        displayWaitingAt_ = -1;
    }
    displayReady_ = ready;
}

void Cabinet::enter(Page next, bool newTrack) {
    const Page previous = page_;
    sortOpen_=songConfirm_=songConfirmAccept_=false; songOverlayOutAt_=-1;
    page_ = next;
    if (page_ == Page::Songs) songScrollIndex_ = songScrollFrame_ = -1.f;
    if (page_ == Page::Songs && megamixLevels()) {
        // MATCHING and a cancelled stage return to the rival list without a new payment.
        megamix_->entered = now_;
        megamix_->leaving = -1;
        megamix_->stage = {};
    }
    cardFilterOpen_ = false;
    messageUntil_ = 0;
    achievementPopupAt_ = -1;
    if (next != Page::Room && next != Page::Crew) {
        crewSwitchPending_ = false;
        startAfterSubscreen_ = false;
    }
    roomDepartureAt_ = -1;
    entered_ = now_;
    characterView_ = false;
    resetInput();
    audio_.stopPreview();
    audio_.stopEffectLoop();
    previewAt_ = -1;
    songPromptPending_ = page_ == Page::Songs && newTrack && track_ == 1 && sessionType_ != StartType::Premium;
    songPromptAt_ = -1;
    if (page_ == Page::Songs && newTrack && exTrack() && sessionType_ == StartType::Standard) {
        activeFolder_ = 0;
        rebuildFolders();
        const auto challenge = std::find_if(songFolders_.begin(), songFolders_.end(),
            [](const SongFolder& folder) { return folder.kind == FolderKind::ExChallenge; });
        const bool hasChallenge = challenge != songFolders_.end();
        if (hasChallenge) activeFolder_ = int(challenge - songFolders_.begin());
        wheelIndex_ = activeFolder_;
        wheel_ = Wheel::Songs;
        rebuildSongs();
        if (hasChallenge) {
            // 180286200 focuses the first eligible song in campaign order.
            songIndex_ = int(std::min_element(visibleSongs_.begin(), visibleSongs_.end(), [&](int a, int b) {
                return songs_[a].challenge < songs_[b].challenge;
            }) - visibleSongs_.begin());
            chartIndex_ = displayChart(song());
        }
    } else if (page_ == Page::Songs && (songFoldersDirty_ || (newTrack && exTrack()))) {
        if (blasterFolder()) {
            const auto [begin, end] = chartRange(song(), FolderKind::BlasterGate);
            if (begin == end) {
                wheel_ = Wheel::Folder;
                wheelIndex_ = activeFolder_;
            }
        }
        rebuildFolders(folderGroup_, folderGroupValue_);
        rebuildSongs();
    }
    std::string music;
    switch (page_) {
    case Page::Title:
        practiceUntil_ = 0;
        continuing_ = false;
        titleCallPending_ = true;
        pin_.clear();
        pendingPin_.clear();
        music = "menu/audio/bgm_ver7_01_title.wav";
        break;
    case Page::Pin: case Page::Room: case Page::Generator: case Page::Valkyrie:
    case Page::Caution: case Page::Mode: case Page::Credit: case Page::Crew: case Page::Skill: case Page::BattleFormat:
        music = "menu/audio/bgm_ver7_02_modeselect.wav"; break;
    case Page::Matchmake: music = "megamix/match/sound/arena.wav"; break;
    case Page::ArenaLevel:
        music = "flow/matching.wav";
        songOverlayAt_ = now_;
        play(DifficultyOpen);
        break;
    case Page::Matching:
        music = "flow/matching.wav";
        matchingGo_ = matchingSound_ = false;
        matchingCardReady_ = false;
        break;
    case Page::Result: music = "result/bgm.wav"; break;
    case Page::Summary: music = megamix_ || arena_ ? "result/bgm.wav" : "entry_flow/total.wav"; break;
    case Page::Exit: if (premiumExit()) music = activeMusic_; break;
    case Page::Settings: music = activeMusic_; break;
    default: break;
    }
    if (music != activeMusic_) {
        activeMusic_.clear();
        if (music.empty()) audio_.stopMusic();
        else if (page_ == Page::Matchmake ? audio_.playMusic(music, true, .71659445f, 68727)
                                          : audio_.playMusic(music, true))
            activeMusic_ = std::move(music);
    }
    if (page_ == Page::Songs && !transition_) startSongSelectionAudio();
    if (page_ == Page::Result) {
        resultRecordArtReady_ = false;
        resultRewardsAt_ = -1;
    }
    if (page_ == Page::Credit) {
        creditFocus_ = 0;
        paymentAcceptedAt_ = paymentReceiptAt_ = paymentReceiptOutAt_ = -1;
        paymentReceiptPrice_ = 0;
        paymentCanceled_ = false;
    }
    using enum NavigatorCue;
    auto cue = Silent;
    switch (page_) {
    case Page::Pin: {
        const auto card = localCardState();
        cardId_ = card.substr(0, 16);
        pinPhase_ = card.size() == 17 && card.back() == '1' ? PinPhase::Verify : PinPhase::Create;
        pin_.clear();
        pendingPin_.clear();
        pinFocus_ = 0;
        pinVerification_.reset();
        pinError_ = cardId_.empty() ? "カード情報を保存できませんでした" : "";
        entryAuthenticated_ = false;
        if (pinPhase_ == PinPhase::Create) entryNeedsName_ = true;
        draftName_.clear();
        navigator_.play(Silent, selectedCrew_, now_);
        entryStep_ = cardId_.empty() ? EntryStep::Registration : EntryStep::CardRead;
        if (!transition_ || transition_->next != Page::Pin) entryStep(entryStep_);
        break;
    }
    case Page::Room:
        if (previous == Page::Credit || previous == Page::BattleFormat) {
            roomStarted_ = now_;
            roomFocus_ = 1;
            cue = Room;
        } else if (previous != Page::Settings && previous != Page::Crew) {
            roomStarted_ = now_;
            cue = RoomReturn;
        }
        break;
    case Page::Generator: case Page::Valkyrie:
        generatorPhase_ = 0;
        generatorCount_ = 1;
        generatorAt_ = now_;
        cue = page_ == Page::Generator ? Generator : Valkyrie;
        break;
    case Page::Mode:
        megamix_.reset();
        arena_.reset();
        if (previous != Page::Credit) modeStarted_ = now_;
        if (previous == Page::Pin) play("entry_flow/mode.wav");
        if (previous != Page::Credit && previous != Page::Settings) cue = Mode;
        break;
    case Page::Credit: play(EntryOpenLow); break;
    case Page::BattleFormat:
        setMatchPhase(BattleMatch::Phase::Format);
        break;
    case Page::Matchmake: cue = Matching; break;
    case Page::ArenaLevel: cue = Silent; break;
    case Page::Caution:
        cautionOpened_ = cautionClosing_ = false;
        render_.queueAfp("shutter_nabla", "shutter_default", "loop");
        render_.queueAfp("track_intro", trackIntroName(), "in");
        render_.queueAfp("track_intro", trackIntroName(), "out");
        play("caution_original/audio/s207_caution.wav", twoDxGain(98));
        break;
    case Page::Skill:
        activeCourse_.reset();
        skillIntroMs_ = previous == Page::Matching ? 0 : render_.afpDuration("skill_effects", "in_skill_sel", "in");
        skillReadyMs_ = skillIntroMs_ > 0 ? skillIntroMs_ + render_.afpDuration("skill_effects", "in_skill_sel", "tail") : 0;
        skillMovedAt_ = -1;
        render_.queueAfp("next_area", "loading", "loading_in");
        if (skillIntroMs_ > 0) play("skill_effects/audio/select-in.wav", .398107f);
        break;
    case Page::Crew:
        roomTab_ = 0;
        draftCard_ = appealCard_;
        draftStyle_ = boardStyle_;
        draftBase_ = boardBase_;
        draftStickers_ = placedStickers_;
        activeSticker_ = stickerFocus_ = -1;
        cardFilter_ = 0;
        favoriteCardsOnly_ = false;
        rebuildCards();
        decorationOffset_ = 0;
        crewLeavingAt_ = -1;
        crewChangedAt_ = now_;
        crewButton_ = -1;
        crewButtonAt_ = -1;
        crewPreview_ = selectedCrew_;
        keepCrewVisible();
        break;
    case Page::Songs:
        render_.queueAfp("next_area", "loading", "loading_in");
        if (newTrack && !(transition_ && transition_->newTrack)) cue = trackIntroCue();
        break;
    case Page::Matching: if (previous != Page::Settings) cue = Matching; break;
    case Page::Summary:
        cue = Total;
        summaryCountDone_ = summaryCountPlaying_ = false;
        skillChangePlayed_ = false;
        skillChangeEndPlayed_ = false;
        skillFailureSpoken_ = false;
        skillTitleHandled_ = false;
        skillRateShown_ = -1;
        skillRateDoneAt_ = -1;
        skillTitleAt_ = skillTitleFocusAt_ = skillTitleDecidedAt_ = -1;
        skillBonusPhase_ = SkillBonusPhase::Pending;
        skillResultIntroMs_ = skillChangeAt_ = skillChangeEnd_ = 0;
        if (arena_) {
            summaryCountDone_ = true;
            arena_->labelsReady = false;
            arena_->personal = false;
            if (track_ == 4) {
                cue = Silent;
                const auto movie = arena_->finale();
                arena_->announceAt = render_.afpDuration("arena/result", movie, "in");
                arena_->boardDelay = arena_->announceAt + render_.afpDuration("arena/result", movie, "info_in")
                    + 2000. + render_.afpDuration("arena/result", movie, "out");
            } else {
                cue = arenaResultCue(track_, arena_->series.board.ranks[0], SDL_rand(2));
            }
        } else if (megamix_) {
            summaryCountDone_ = true;
            cue = result_.outcome == "win" ? MegamixWin : result_.outcome == "lose" ? MegamixLose : MegamixDraw;
            play("megamix/sound/result.wav", .70003f);
        } else if (activeCourse_) {
            skillResultIntroMs_ = render_.afpDuration("skill_effects", skillResultIntro(), "in");
            if (skillPanelChanged_) {
                // The skill_total_info clip ends on the original skill_change_in label.
                skillChangeAt_ = render_.afpDuration("skill_effects", "skill_total_info", "0");
                skillChangeEnd_ = skillChangeAt_ + render_.afpDuration("skill_effects", "skill_change", "in");
            }
            // 1805ab880 starts bank 24 slot 1 on success and slot 2 on failure.
            play(skillPassed() ? "skill_effects/audio/analysis-success.wav" : "skill_effects/audio/analysis-fail.wav",
                 .398107f);
        } else {
            play("result_force/audio/total_build.wav");
        }
        break;
    case Page::Exit:
        exitDecidedAt_ = 0;
        if (continuing_) cue = Continue;
        break;
    case Page::Saved: cue = Saved; break;
    case Page::GameEnd:
        play("entry_flow/ending.wav");
        // 1805012d7 chooses between end05 and end06 when the ending begins.
        cue = SDL_rand(2) ? Farewell : FarewellAlternate;
        break;
    case Page::Title: case Page::Stage: cue = Hidden; break;
    default: break;
    }
    if (page_ == Page::Result) {
        resultShineDuration_ = resultShine_.empty() ? 0 : render_.afpDuration("result_grade", resultShine_, resultShineClip());
        navigator_.result(result_, resultChangedLamp_, selectedCrew_, now_, resultShineDuration_);
        if (resultShineDuration_ > 0) play(resultGradeSound_);
    }
    else if (page_ == Page::Room && (previous == Page::Credit || previous == Page::BattleFormat)) navigator_.enqueue(cue, now_);
    else if (page_ != Page::Pin && page_ != Page::Settings && page_ != Page::Credit && page_ != Page::BattleFormat && page_ != Page::Crew
        && !(page_ == Page::Mode && previous == Page::Credit)
        && !(page_ == Page::Songs && newTrack && transition_ && transition_->newTrack)
        && !(page_ == Page::Caution && previous == Page::Room)
        && !(page_ == Page::Room && previous == Page::Crew)) navigator_.play(cue, selectedCrew_, now_);
    if (page_ == Page::Matchmake)
        setMatchPhase(megamix_ && battleMatch_.second ? BattleMatch::Phase::Search : BattleMatch::Phase::RoomCode);
    if (page_ == Page::Settings) {
        optionFocus_ = 0;
        optionPopup_ = -1;
    }
}

void Cabinet::startTrackSelection() {
    if (sessionType_ == StartType::Premium && practiceUntil_ == 0) practiceUntil_ = now_ + 600000;
    if (battleMode()) go(Page::Matchmake);
    else if (sessionType_ == StartType::Skill) go(Page::Skill);
    else go(Page::Songs, true);
}

std::string_view Cabinet::trackIntroName() const {
    if (sessionType_ == StartType::Premium) return "in_premium";
    if (exTrack()) return "in_ex";
    return track_ == 1 ? "in_1st" : track_ == 2 ? "in_2nd" : "in_final";
}

NavigatorCue Cabinet::trackIntroCue() const {
    if (sessionType_ == StartType::Premium) return NavigatorCue::PremiumStart;
    if (exTrack()) return NavigatorCue::ExtraTrack;
    return track_ == 1 ? NavigatorCue::FirstTrack : track_ == 2 ? NavigatorCue::SecondTrack : NavigatorCue::FinalTrack;
}

void Cabinet::go(Page next, bool track) {
    if (transition_) return;
    if (page_ == Page::Pin && next == Page::Title)
        navigator_.play(NavigatorCue::Silent, selectedCrew_, now_);
    messageUntil_ = 0;
    achievementPopupAt_ = -1;
    if (page_ == Page::Settings) {
        if (lanePreview_) {
            lanePreview_.reset();
            audio_.stopPreview(true);
            saveProfile();
        }
        page_ = settingsReturn_;
        entered_ = coveredAt_;
        settingsLeavingAt_ = -1;
        nextSettingsTab_.reset();
        bindTarget_ = -1;
        optionPopup_ = -1;
        searchEditing_ = false;
        resetInput();
    }
    if (((page_ == Page::Songs || page_ == Page::Skill || page_ == Page::Result ||
          page_ == Page::Summary || page_ == Page::ArenaLevel) && next == Page::Matching)
        || (page_ == Page::Songs && megamix_ && next == Page::Stage)) {
        if (page_ != Page::Result) quickRetries_ = 0;
        stageOptions_.randomSeed = SDL_rand_bits();
        render_.queueAfp("stage_ready", "ready", megamix_ ? "megamix_out" : "matching_out");
        nextAreaLabelsReady_ = false;
        transition_ = Transition{next, now_, render_.afpDuration("next_area", "loading", "loading_in"),
            1800, render_.afpDuration("next_area", "loading", "loading_out"), TransitionKind::NextArea};
        audio_.stopPreview();
        if (page_ == Page::Songs) {
            audio_.stopMusic();
            activeMusic_.clear();
        }
        previewAt_ = -1;
        play("flow/se_08_big03_musicselect_nextarea.wav");
        if (megamix_) audio_.startEffectLoop("megamix/match/sound/lottery-loop.wav", .56234133f);
        SDL_Log("SDVX NEXT AREA %s track=%d", stageTrack().title.c_str(), track_);
        return;
    }
    if (page_ == Page::Matching && next == Page::Stage) {
        pendingSelection_ = *stagePreparation();
        const auto panelOut = characterView_ ? 0. : render_.afpDuration("matching", "maching_ue", "mat_comp");
        transition_ = Transition{next, now_, panelOut, 0, render_.afpDuration("stage_ready", "ready", "matching_out"),
            TransitionKind::MatchingOut, TransitionPhase::WaitingForStage};
        navigator_.play(NavigatorCue::Leave, selectedCrew_, now_);
        return;
    }
    if (page_ == Page::Matching) navigator_.play(NavigatorCue::Leave, selectedCrew_, now_);
    const auto announcement = trackIntroName();
    const double announcementIn = track ? render_.afpDuration("track_intro", announcement, "in") : 0;
    const double announcementOut = track ? render_.afpDuration("track_intro", announcement, "out") : 0;
    const bool intro = announcementIn > 0 && announcementOut > 0;
    const bool loading = track && track_ == 1 && !intro;
    const auto folder = loading ? "track_entry" : "shutter_nabla";
    const auto name = loading ? "loading" : "shutter_default";
    // CAUTION already covers the old scene. RESULT needs to close the cabinet
    // shutter before the song wheel and its announcement can appear together.
    const bool alreadyCovered = page_ == Page::Caution && (intro || next == Page::Skill || next == Page::Matchmake);
    const double in = alreadyCovered ? 0 : render_.afpDuration(folder, name, loading ? "loading_in" : "in");
    const double out = render_.afpDuration(folder, name, loading ? "loading_out" : "out");
    if ((in > 0 || alreadyCovered) && out > 0) {
        if (page_ == Page::Title && next == Page::Pin && menuWarmup_ != MenuWarmup::Queued)
            now_ = std::max(now_, applicationTime());
        const auto kind = intro ? TransitionKind::TrackIntro : loading ? TransitionKind::TrackEntry : TransitionKind::Shutter;
        transition_ = Transition{next, now_, in, loading ? 640. : 0.,
            intro ? std::max(out, announcementIn + announcementOut) : out, kind, TransitionPhase::Covering, track};
        if (intro) {
            transition_->announcementInMs = announcementIn;
            render_.queueAfp("track_intro", announcement, "in");
            render_.queueAfp("track_intro", announcement, "out");
        }
        audio_.stopPreview();
        previewAt_ = -1;
        if (!alreadyCovered) play(loading ? TrackIn : ShutterIn);
        if (track && !intro) navigator_.play(trackIntroCue(), selectedCrew_, now_);
    } else {
        enter(next, track);
        if (next == Page::Stage) pendingSelection_ = stageTrack();
    }
}

bool Cabinet::advanceTransition() {
    auto& transition = *transition_;
    if (transition.phase == TransitionPhase::WaitingForStage) return false;
    if (transition.kind == TransitionKind::MatchingOut) {
        if (now_ - transition.started < transition.holdMs + transition.outMs) return false;
        page_ = Page::Stage;
        navigator_.play(NavigatorCue::Hidden, selectedCrew_, now_);
        transition_.reset();
        return false;
    }
    const double covered = transition.started + transition.inMs;
    const double hold = transition.holdMs;
    if (transition.phase == TransitionPhase::Covering) {
        if (now_ < covered + hold) return false;
        if (transition.kind == TransitionKind::NextArea && transition.next == Page::Stage) {
            // The two seats were filled before song select. Keep loading_loop
            // up until the battle world can draw, without a second search.
            pendingSelection_ = *stagePreparation();
            transition.phase = TransitionPhase::WaitingForStage;
            return false;
        }
        enter(transition.next, transition.newTrack);
        if (transition.next == Page::Stage) {
            transition.phase = TransitionPhase::WaitingForStage;
            pendingSelection_ = stageTrack();
            return false;
        }
        transition.phase = TransitionPhase::Opening;
        if (transition.kind == TransitionKind::TrackIntro) {
            transition.started += now_ - covered - hold;
            play(TrackIn);
            navigator_.play(trackIntroCue(), selectedCrew_, now_);
            return false;
        } else if (transition.kind != TransitionKind::NextArea) {
            play(transition.kind == TransitionKind::TrackEntry ? TrackOut : ShutterOut);
        }
    }
    if (transition.kind == TransitionKind::TrackIntro && transition.announcementOutOffset < 0
            && now_ >= covered + hold + transition.announcementInMs) {
        // Start the fade and its sound on the same frame even after a slow
        // song-wheel draw. Keep the entire authored out segment visible.
        transition.announcementOutOffset = now_ - covered - hold;
        transition.outMs = std::max(transition.outMs, transition.announcementOutOffset
            + render_.afpDuration("track_intro", trackIntroName(), "out"));
        play(TrackOut);
    }
    if (now_ < covered + hold + transition.outMs) return false;
    const Page opened = transition.next;
    transition_.reset();
    if (opened == Page::Songs) startSongSelectionAudio();
    if (opened == Page::Pin) {
        entered_ = now_;
        entryStep(entryStep_);
    }
    return true;
}

void Cabinet::update(double nowMs) {
    const double ticks = std::max(0., nowMs - now_) * .12;
    now_ = nowMs;
    if (startup_) {
        if (startup_->started < 0) return;
        if (startup_->catalogs.valid() && startup_->catalogs.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            startup_->catalogs.get();
            prepareProfile();
            openDocument();
            startup_->profileReady = true;
        }
        const double elapsed = now_ - startup_->started;
        if (!startup_->logoPlayed && elapsed >= KonamiLogoAt) {
            startup_->logoPlayed = true;
            audio_.sfx(KonamiSound, 1, 1);
        }
        if (elapsed >= StartupEnd && displayReady_ && startup_->profileReady && menuWarmup_ == MenuWarmup::Queued) {
            startup_.reset();
            enter(Page::Title);
        }
        return;
    }
    // Voice and motion continue while the page is covered or waiting for layout.
    navigator_.update(now_);
    if (!displayReady_) return;
    if (page_ == Page::Songs) {
        const auto [position, count] = songListPosition();
        if (songScrollIndex_ < 0.f) songScrollIndex_ = float(position);
        // 180293740 follows the nearest index around the circular list at .3 per 120 Hz tick.
        float delta = position - songScrollIndex_;
        if (delta > count * .5f) delta -= count;
        if (delta < -count * .5f) delta += count;
        songScrollIndex_ = std::abs(delta) < .01f ? float(position)
            : std::fmod(songScrollIndex_ + delta * float(1. - std::pow(.7, ticks)) + count, float(count));
        // The AFP seek then averages the existing frame and the new target.
        const float frame = 1000.f * songScrollIndex_ / count;
        if (songScrollFrame_ < 0.f || std::abs(frame - songScrollFrame_) < .01f) songScrollFrame_ = frame;
        else songScrollFrame_ += (frame - songScrollFrame_) * float(1. - std::exp2(-ticks));
    }
    if (songPromptPending_ && navigator_.readyForVoice()) {
        if (songPromptAt_ < 0) songPromptAt_ = now_ + 500;
        if (now_ >= songPromptAt_) {
            songPromptPending_ = false;
            navigator_.play(NavigatorCue::SongPrompt, selectedCrew_, now_);
        }
    }
    if (lanePreview_) lanePreview_->update(audio_.previewPositionMs());
    const bool modeModelReady = page_ != Page::Pin || navigator_.prepareModel(selectedCrew_);
    if (page_ == Page::Pin && entryStep_ >= EntryStep::Loading) {
        if (!entryProfileReady_) {
            // big_1_wallet is 1080x500, with the 960x360 card inset by (60,70).
            render_.captureImage("runtime/entry-profile", 1080, 500, [&] {
                drawProfile({60,70,960,360}, false);
                const auto packet = render_.imageSize("entry_checkin/box_pc.png");
                const auto block = render_.imageSize("entry_checkin/box_bloc.png");
                render_.image("entry_checkin/box_pc.png", {679.25f,400,packet.x * .85f,packet.y * .85f});
                render_.image("entry_checkin/box_bloc.png", {842.25f,400,block.x * .85f,block.y * .85f});
                render_.text(std::to_string(packets_), 798, 424, 15, White, TextAlign::Right, 74);
                render_.text(std::to_string(blocks_), 961, 424, 15, White, TextAlign::Right, 74);
                if (blasterPassActive()) ap("entry_checkin", "blpass_active", "0", 68, 34, 0);
            });
            entryProfileReady_ = true;
        }
        if (!modeLabelsReady_) prepareModeArtwork();
    }
    if (page_ == Page::Crew && (roomTab_ == 2 || roomTab_ == 3)) {
        const std::array state{draftCard_,draftStyle_,draftBase_,selectedCrew_,totalForce()};
        if (state != profileCacheState_ || draftStickers_ != profileCacheStickers_) {
            render_.captureImage("runtime/profile-preview",960,360,[&] { drawProfile({0,0,960,360},true); });
            profileCacheState_ = state;
            profileCacheStickers_ = draftStickers_;
        }
    }
    if (page_ == Page::Room && crewSwitchPending_) {
        crewSwitchPending_ = false;
        crewOnMain_ = selectedCrew_;
        navigator_.play(NavigatorCue::CrewConfirmed, selectedCrew_, now_);
    }
    if (page_ == Page::Room && startAfterSubscreen_ && !navigator_.acting() && navigator_.readyForVoice()) {
        startAfterSubscreen_ = false;
        setRoomFocus(1);
        confirm();
        return;
    }
    if (transition_ && !advanceTransition()) return;
    if (roomDepartureAt_ >= 0) {
        const auto decide = render_.afpDuration("room_flow", "cursor", "decide");
        const auto out = render_.afpDuration("room_flow", "room_1", "out");
        if (now_ - roomDepartureAt_ >= decide + out && !navigator_.acting()) {
            // 1804fd8b0 still closes the shutter after CONTINUE, but bypasses CAUTION.
            if (continuing_) startTrackSelection();
            else enter(Page::Caution);
        }
        return;
    }
    if (page_ == Page::Songs && megamixLevels() && megamix_->leaving >= 0) {
        if (now_ - megamix_->leaving >= render_.afpDuration("megamix/select", "window_megamix_level_sel", "out")) {
            if (megamix_->choosingRival()) launchMegamix();
            else changeMegamixStep(MegamixSelection::Step::RivalLevels);
        }
        return;
    }
    if (page_==Page::Songs && songOverlayOutAt_>=0) {
        const auto movie=sortOpen_?"sort":"window_select";
        if (now_-songOverlayOutAt_>=render_.afpDuration("selection_ui",movie,"out")) {
            const bool enterSong=songConfirm_ && songConfirmAccept_;
            if (songConfirm_ && visibleCharts_[songIndex_] >= 0 && !enterSong) chartIndex_ = visibleCharts_[songIndex_];
            if (songConfirm_ && visibleCharts_[songIndex_] < 0 && !exChallengeFolder()) preferredChart_ = chartIndex_;
            sortOpen_=songConfirm_=songConfirmAccept_=false; songOverlayOutAt_=-1;
            if (enterSong) {
                if (!arenaMode()) go(Page::Matching);
                else if (dealArena()) beginArenaRound();
                return;
            }
        } else return;
    }
    if (page_ == Page::Settings) updateSettings();
    const double elapsed = now_ - entered_;
    if (page_ == Page::Title && titleCallPending_ && elapsed >= TitleCallAt) {
        titleCallPending_ = false;
        navigator_.play(alternateTitleCall_ ? NavigatorCue::TitleCallSecond : NavigatorCue::TitleCallFirst,
                        selectedCrew_, now_);
        alternateTitleCall_ = !alternateTitleCall_;
    }
    if (page_ == Page::Generator && generatorPhase_ >= 2) {
        const auto name = generatorPhase_ == 2 ? "anime_gene" : "parts_get";
        if (now_ - generatorAt_ >= render_.afpDuration("generator_vii", name, "in")) {
            generatorAt_ = now_;
            if (generatorPhase_ == 2) {
                generatorPhase_ = 3;
                play("generator_vii/get.wav");
            } else if (++generatorRewardIndex_ < generatorRewards_.size()) {
                generatorPhase_ = 2;
                play("generator_vii/roll.wav");
            } else {
                generatorPhase_ = 0;
                generatorRewards_.clear();
                generatorCount_ = std::clamp(generatorCount_, 1, std::max(1, packets_ / GeneratorPrice));
            }
        }
        return;
    }
    if (page_ == Page::Pin) return updateEntry(modeModelReady);
    if (page_ == Page::Caution) {
        if (!cautionOpened_ && elapsed >= CautionOpenSoundAt) {
            cautionOpened_ = true;
            play(EntryOpenHigh);
        }
        if (!cautionClosing_ && elapsed >= CautionCloseSoundAt) {
            cautionClosing_ = true;
            play(EntryCloseHigh);
        }
    }
    if (page_ == Page::BattleFormat || page_ == Page::Matchmake) {
        updateBattleMatch();
        return;
    }
    if (page_ == Page::Credit && paymentAcceptedAt_ >= 0) return updatePayment();
    if (page_ == Page::Exit) {
        if (exitDecidedAt_ > 0) {
            const double closing = premiumExit() ? render_.afpDuration("session_dialog", "win_yes_no", "out") : 0;
            if (now_ - exitDecidedAt_ >= 420 + closing && (!continuing_ || navigator_.readyForVoice())) {
                if (continuing_) {
                    if (exitFocus_ == 0) go(Page::Mode);
                    else enter(Page::Saved);
                } else if (exitFocus_ == 0) {
                    if (exitReturn_ == Page::Songs && !sessionResults_.empty()) go(Page::Summary);
                    else enter(Page::Saved);
                } else {
                    enter(exitReturn_);
                    entered_ = now_ - exitElapsed_;
                }
            }
            return;
        }
        if (continuing_ && elapsed >= ContinueTime) {
            exitFocus_ = 1;
            confirm();
            return;
        }
    }
    if ((page_ == Page::Result || page_ == Page::Summary) && updateResults(elapsed)) return;
    if ((page_ == Page::Caution && elapsed >= render_.afpDuration("caution_original","caution","0"))
        // 180550371 / 180551b0c: after the 60-second countdown, show 00 for a second and accept the focus.
        || (page_ == Page::Skill && elapsed >= skillReadyMs_ + SongTime + 1000)
        || (page_ == Page::ArenaLevel && elapsed >= ArenaLevelTime)
        || (page_ == Page::Result && elapsed >= ResultTime) || (page_ == Page::Summary && elapsed >= SummaryTime + (arena_ ? arena_->boardDelay : 0.))
        || (page_ == Page::Saved && elapsed >= 4200 && navigator_.readyForVoice())
        || (page_ == Page::GameEnd && elapsed >= 8000 && navigator_.readyForVoice())) {
        confirm();
        return;
    }
    if (practiceExpired() && (page_ == Page::Songs || page_ == Page::Matching
        || page_ == Page::Settings || page_ == Page::Exit)) {
        go(sessionResults_.empty() ? Page::Saved : Page::Summary);
        return;
    }
    if (page_ == Page::Songs && sessionType_ != StartType::Premium && elapsed >= songTime()) {
        if (sortOpen_) { closeSongOverlay(false); return; }
        if (songConfirm_) { confirm(); return; }
        if (megamix_) { confirmMegamix(true); return; }
        if (activeFolder_ < 0) {
            rebuildFolders();
            activeFolder_ = 0;
            rebuildSongs();
        }
        wheel_ = Wheel::Songs;
        std::vector<std::pair<int,int>> playable;
        for (int index = 0; index < int(visibleSongs_.size()); ++index) {
            const auto& entry = songs_[visibleSongs_[index]];
            const auto [begin, end] = chartRange(entry, activeFolderKind());
            const int fixed = visibleCharts_[index];
            for (int chart = begin; chart < end; ++chart)
                if (entry.charts[chart].installed && (fixed < 0 || fixed == chart))
                    playable.emplace_back(index, chart);
        }
        if (playable.empty()) {
            rebuildFolders(); activeFolder_=0;
            rebuildSongs();
            return;
        }
        const auto selected = exChallengeFolder() ? std::pair{songIndex_, chartIndex_}
            : playable[SDL_rand(int(playable.size()))];
        songIndex_ = selected.first;
        chartIndex_ = selected.second;
        SDL_Log("SDVX song timeout selected %s %s", chart().track.folder.c_str(), chart().track.difficulty.c_str());
        confirm();
        return;
    }
    audio_.updatePreview();
    if (page_ == Page::Songs && previewAt_ >= 0) {
        const auto& selected = chart();
        if (selected.installed && !selected.track.preview.empty() && selected.track.id != AutomationParadise2019) {
            const auto& track = selected.track;
            const auto path = track.asset(track.preview);
            // Decode during the original selection delay so a compressed preview does not block rendering.
            if (audio_.previewReady(path, track.externalPreview) && now_ >= previewAt_) {
                previewAt_ = -1;
                audio_.preview(path, .82f, false, track.externalPreview);
            }
        } else if (now_ >= previewAt_) {
            previewAt_ = -1;
            audio_.stopPreview(true);
        }
    }
    if (page_ == Page::Matching) {
        if (!matchingSound_ && now_ - entered_ >= 350) {
            matchingSound_ = true;
            play("flow/se_08_big02_matching_motion.wav");
        }
        if (now_ - entered_ >= MatchTime) confirm();
    }
    if (page_ == Page::Crew && crewLeavingAt_ >= 0) {
        // Prepare the new model during the submonitor's exit so a cold load
        // cannot consume the portrait entrance or delay it behind its voice.
        const bool crewReady = !crewSwitchPending_ || navigator_.prepareModel(selectedCrew_);
        if (crewReady && now_ - crewLeavingAt_ >=
                render_.afpDuration(roomTab_ == 1 ? "crew_selector" : "subscreen", roomPageName(), "out"))
            enter(Page::Room);
    }
}

} // namespace sdvx
