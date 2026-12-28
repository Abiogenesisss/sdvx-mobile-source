#include "stage/internal.h"
#include "crew/catalog.h"
#include "platform/application_clock.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace sdvx {

using namespace stage_detail;

namespace {
// ver5/virtical_shot.s3p, slot 0: the WAV contains the unscaled PCM.
constexpr float slamSampleGain = .55132318f; // 10^((-1324 / 256 dB) / 20)
constexpr std::array<std::string_view, 5> outcomes{"comp", "crash", "uc", "puc", "spuc"};
constexpr std::array<std::string_view, 5> endingSounds{
    "005_comp", "004_crash", "003_uc", "002_puc", "001_spuc"
};
constexpr std::array<double, 5> endSoundMs{4000, 1994, 4000, 4000, 4000};

std::string_view grade(int score) {
    constexpr std::array<std::string_view, 10> names{"d", "c", "b", "a", "a_plus", "aa", "aa_plus", "aaa", "aaa_plus", "s"};
    return names[scoreGrade(score) - 1];
}
} // namespace

double Stage::Impl::chartTime(double now) const {
    if (phase != Phase::Playing) return frozen;
    if (postRollAt >= 0) return audio.durationMs() + std::max(0.0, now - postRollAt);
    return std::max(frozen, audio.positionMs());
}

void Stage::Impl::queueButtonSound(int number, double due) {
    if (number < firstFxSample || number > lastFxSample) return;
    // Both FX lanes can call the same single-voice sampler slot on one chart tick.
    constexpr double sameTick = .000001;
    const auto position = std::ranges::upper_bound(buttonSounds, due, {}, &ButtonSound::due);
    for (auto it = position; it != buttonSounds.begin() && std::prev(it)->due >= due - sameTick;)
        if ((--it)->sample == number) return;
    for (auto it = position; it != buttonSounds.end() && it->due <= due + sameTick; ++it)
        if (it->sample == number) return;
    buttonSounds.insert(position, {due, number});
}

void Stage::Impl::hitSlam(const StageLaser& laser, double musicTime, double now) {
    // 1804728d2 gives GameAudio the same offset used by the judge clock.
    // 1804b8a86 subtracts it from the hit delta, leaving the music-clock delta.
    slamSoundDue.push_back(std::floor(now) - std::trunc(musicTime - laser.start.time));
    // Event 12 resets the HG animation when consumed (180436bb0).
    auto& fx = laserFx[laser.side];
    fx.turnedAt = now;
    fx.turn = &laser;
}

void Stage::Impl::stopInputs(double time) {
    if (phase == Phase::Playing && !options.autoPlay) playChart->clearInputs(time);
    buttons.fill(false);
    physicalButtons.fill(false);
    touchButtons.fill(std::nullopt);
    touchDials.fill(std::nullopt);
    startHeld = false;
    speedRemainder.fill(0);
    shortcutAt = -1;
}

void Stage::Impl::setButton(int button, bool down, double time, double inputAt, double now) {
    auto& chart = *playChart;
    if (buttons[button] == down) return;
    buttons[button] = down;
    if (phase != Phase::Playing || options.autoPlay) return;
    if (down) {
        const auto [result, sample, offset] = chart.press(button, time);
        if (offset && result != judgmentCritical) {
            const bool near = result == 2 || result == 8;
            const bool outerCritical = result == 3 || result == 7;
            const std::array styles{options.cueStyle, options.timingMsStyle};
            for (size_t i = 0; i < styles.size(); ++i) {
                const int style = styles[i];
                if (style == 3 || (style > 0 && near) || (style == 2 && outerCritical))
                    timingCues[i] = {inputAt, *offset, result};
            }
        }
        if (result >= 2 && result <= 8) hitAt[button] = now;
        if (sample) queueButtonSound(sample, time + *offset);
        if (result != 0) SDL_Log("SDVX Input lane=%d result=%d score=%d", button, result, chart.score());
    } else {
        chart.release(button, time);
    }
    syncJudgmentFeedback(now);
}

void Stage::Impl::syncJudgmentFeedback(double now) {
    const auto& chart = *playChart;
    for (int i = 0; i < 6; ++i) {
        const auto sequence = chart.feedbackSequence(i);
        if (feedbackSeen[i] != sequence) {
            feedbackSeen[i] = sequence;
            feedbackAt[i] = now;
            if (options.autoPlay) hitAt[i] = now;
        }
        auto& hold = holdEffects[i];
        if (chart.holding(i)) {
            if (hold.started < 0) hold = {now, -1};
        } else if (hold.started >= 0) hold = {-1, now};
    }
    // 1804344c7 / 180433b60: only a hit refreshes the one-second CHAIN display.
    if (megamix && chainTurn != megamix->turn()) {
        chainTurn = megamix->turn();
        chainHitsSeen = 0; // The hundred-hit effect threshold belongs to the whole match.
    }
    const auto& stats = megamix ? chart.scoreSections()[chainTurn].score : chart.stats();
    const int hits = stats.critical + stats.near;
    if (hits == chainHitsSeen) return;
    chainHitsSeen = hits;
    chainVisibleUntil = now + 1000;
    const auto bindChain = [](Bindings& bindings, int value, bool gold, bool dimLeadingZeros) {
        for (int digit = 0; digit < 4; ++digit) {
            auto& binding = bindings["chain_" + std::string(digit + 1, '0') + "_usr"];
            binding.path = (gold ? "hud/num_chain_a_" : "hud/num_chain_b_") + std::to_string(value % 10) + ".png";
            binding.sourceRect = {1, 1, 54, 60};
            binding.tint.a = dimLeadingZeros && digit > 0 && value == 0 ? .3f : 1.f;
            value /= 10;
        }
    };
    bindChain(chainBindings, stats.lastHitChain, stats.lastHitGold, true);
    const int milestone = stats.maxChain / 100;
    if (milestone > chainMilestone) {
        chainMilestone = milestone;
        chainMilestoneAt = now;
        bindChain(milestoneBindings, milestone * 100, stats.milestoneGold, false);
    }
}

void Stage::Impl::finish(double now, bool challengeFailed) {
    const auto& chart = *playChart;
    frozen = chartTime(now);
    audio.pauseMusic();
    phase = Phase::Ending;
    phaseAt = now;
    if (megamix) {
        // 1804847ea, 18048496e. Offline battle finish does not branch
        // into a clear or crash sequence for the individual chart.
        endDuration = 7000;
        audio.sfx("stage_end/se_07_comp005_comp.wav");
        return;
    }
    outcome = chart.clearType(options.sCritical, forcedCrash || challengeFailed);
    const auto index = static_cast<size_t>(outcome);
    endDuration = std::max(render.afpDuration("stage_end", endingAnimations[index], "0"), endSoundMs[index]);
    audio.sfx("stage_end/se_07_comp" + std::string(endingSounds[index]) + ".wav");
    static constexpr std::array voices{"comp01.wav", "comp07.wav", "comp02.wav", "comp03.wav", "comp04.wav"};
    if (options.systemVoice)
        if (const auto* voice = crewVoice(options.crew, voices[index])) audio.announce(voice->path, true, voice->gain);
    SDL_Log("SDVX Stage ended %s score=%d gauge=%.4f chain=%d judgments=%d", outcomes[index].data(), chart.score(),
        chart.stats().gauge, chart.stats().maxChain, chart.stats().critical + chart.stats().near + chart.stats().errors);
}

void Stage::Impl::makeResult(double now) {
    const auto& chart = *playChart;
    const auto& stats = chart.stats();
    Result report;
    report.autoPlay = options.autoPlay;
    report.outcome = outcomes[static_cast<size_t>(outcome)];
    if (megamix) {
        report.megamix = std::make_shared<const MegamixResult>(megamix->result());
        const auto& stars = report.megamix->stars;
        report.outcome = stars[0] > stars[1] ? "win" : stars[0] < stars[1] ? "lose" : "draw";
    }
    report.score = chart.score();
    report.grade = grade(report.score);
    report.exScore = chart.exScore();
    if (selection.arena) {
        const auto final = standings(std::numeric_limits<double>::infinity());
        report.arenaScores = final.scores;
        report.arenaExScores = final.exScores;
    }
    report.maxExScore = stats.maxEx;
    report.critical = stats.critical;
    report.sCritical = chart.judgments()[0][4] + chart.judgments()[0][6];
    report.near = stats.near;
    report.error = stats.errors;
    report.maxChain = stats.maxChain;
    report.judgments = stats.total;
    report.gauge = stats.gauge;
    // 1804c339e / 1804cfe82 store the play clock divided by the VOX end time, both in seconds.
    report.progress = std::clamp(static_cast<float>(clock / 1000.) / (static_cast<float>(chart.endMs) * .001f), 0.f, 1.f);
    report.excessive = stats.excessive;
    report.ultra = stats.ultra;
    while (nextGauge < gaugeHistory.size()) gaugeHistory[nextGauge++] = stats.gauge;
    report.gaugeHistory = gaugeHistory;
    const auto& counts = chart.judgments();
    for (size_t kind = 0; kind < counts.size(); ++kind) {
        for (int value = 1; value <= 10; ++value) {
            const int count = counts[kind][value];
            const int bucket = value == 1 || value == 10 ? 2 : value == 2 || value == 8 ? 1 : 0;
            const int timing = value == 1 ? 0 : value == 2 ? 1 : value == 8 ? 3 : value == 10 ? 4 : 2;
            report.objectCounts[kind][bucket] += count;
            report.timingCounts[timing] += count;
        }
    }
    report.retry = now < options.practiceUntil && options.autoRetry && outcome == ClearType::Crash;
    result = std::move(report);
    phase = Phase::Complete;
}

void Stage::Impl::quickRetry() {
    result = Result{};
    result->retry = true;
    phase = Phase::Complete;
}

void Stage::Impl::applyCue(const StageCue& cue) {
    if (cue.name == "Realize" && (cue.mode == 3 || cue.mode == 4 || cue.mode == 6 || cue.mode == 7)) {
        const float low=std::stof(cue.parameters[0]), center=std::stof(cue.parameters[1]), high=std::stof(cue.parameters[2]);
        // 1802da5b0 and 1802da660 share one table for AIRL and AIRR.
        auto& coefficients = cue.mode == 3 ? radiusRealize : cue.mode == 4 ? pitchRealize : laserPitchRealize;
        coefficients = {low-center+(high-low)*.5f,(high-low)*.5f,center};
    } else if (cue.name == "Morphing2") morph.apply(cue);
    else if (cue.name == "CAM_RotX") pitch.apply(cue,&pitchRealize);
    else if (cue.name == "CAM_Radi") radius.apply(cue,&radiusRealize);
    else if (cue.name == "AIRL_RotX" || cue.name == "AIRR_RotX") {
        auto& curve = laserPitch[(cue.name == "AIRR_RotX") ^ options.mirror];
        if (!curve) {
            const float current = pitch.at(cue.time);
            curve = Curve{0, 0, current, current};
        }
        curve->apply(cue, &laserPitchRealize);
    }
    else if (cue.name == "BIL_RotZ") billboardRotation.apply(cue);
    else if (cue.name == "LaneY") laneY.apply(cue);
    else if (cue.post) postEffects[cue.post->layer].apply(cue, cue.post->index);
    else if (postEffects[0].apply(cue, 0)) return;
    else if (cue.name == "SpecialN" && cue.parameters.size() >= 2) {
        const auto& target = cue.parameters[0];
        const auto& event = cue.parameters[1];
        if (cue.nemsys) {
            console = &nemsysViews.at(*cue.nemsys);
        } else if (target == "LANECOL" || target == "LANECLEARCOL") {
            if (!event.starts_with('x') && !event.starts_with('i')) return;
            const auto first = event.data() + 1;
            const auto last = event.data() + event.size();
            uint32_t packed = 0;
            if (event.starts_with('x')) {
                const auto [end, error] = std::from_chars(first, last, packed, 16);
                if (error != std::errc{} || end != last) return;
            } else {
                // The EXHAUST chart for Λkasha stores these same ARGB bits as signed decimals.
                int32_t value = 0;
                const auto [end, error] = std::from_chars(first, last, value);
                if (error != std::errc{} || end != last) return;
                packed = static_cast<uint32_t>(value);
            }
            auto& color = target == "LANECOL" ? laneColor : laneClearColor;
            color = {((packed >> 16) & 255) / 255.f, ((packed >> 8) & 255) / 255.f,
                     (packed & 255) / 255.f, (packed >> 24) / 255.f};
        } else {
            scene.cue(cue);
        }
    } else {
        scene.cue(cue);
    }
}

void Stage::update(double nowMs) {
    auto& s = *impl_;
    auto& chart = *s.playChart;
    if (s.phase == Impl::Phase::Complete) return;
    if (s.phaseAt < 0) {
        s.startedAt = s.phaseAt = nowMs;
        SDL_Log("SDVX READY %s",s.selection.title.c_str());
    }
    // Original login capture: matching_ready2 -> +1.1516 s main_ready.
    // Keep the complete sample; its tail continues over the first music bars.
    if (s.phase == Impl::Phase::Ready && !s.readySound && (s.megamix || nowMs - s.phaseAt >= 1150)) {
        s.readySound = true;
        s.audio.sfx("stage_ready/ready.wav");
    }
    if (s.phase == Impl::Phase::Ready && nowMs - s.phaseAt >= s.readyDuration) {
        s.audio.startMusic();
        s.phase = Impl::Phase::Playing;
        s.phaseAt = nowMs;
        s.buttons.fill(false);
        s.physicalButtons.fill(false);
        SDL_Log("SDVX Stage started %s %s", s.selection.title.c_str(), s.selection.difficulty.c_str());
    }
    if (s.phase == Impl::Phase::Playing) {
        if (s.postRollAt < 0 && s.audio.musicEnded()) s.postRollAt = nowMs;
        s.clock = s.chartTime(nowMs);
        s.frozen = s.clock;
        const auto judgment = s.options.autoPlay ? s.clock : stageJudgeTime(s.clock,s.options.judgmentOffset);
        chart.advance(judgment - (s.options.autoPlay ? 0 : 12));
        if (s.megamix) {
            if (s.megamix->update(chart, s.clock, s.audio, s.options)) s.prepareChartGraphics();
            s.options.sCritical = s.megamix->exceed();
        }
        if (s.options.autoPlay) {
            const auto& feedback = chart.autoplayFeedback();
            for (const auto* note : feedback.samples) s.queueButtonSound(note->sample, note->start);
            for (const auto* slam : feedback.slams) s.hitSlam(*slam, s.clock, nowMs);
        }
        // GameAudio 1804b7eb0 queues FX chips at the authored music position.
        // 180644460 seeks ordinary samples by their lateness. Slots 11–13 restart.
        while (!s.buttonSounds.empty() && s.buttonSounds.front().due <= s.clock) {
            const auto [due, slot] = s.buttonSounds.front();
            const double offset = slot >= 11 && slot <= 13 ? 0 : s.clock - due;
            s.audio.sfx("stage/sound/" + std::to_string(slot) + ".wav", s.fxSampleGains[slot - firstFxSample], 1, offset);
            s.buttonSounds.pop_front();
        }
        while (s.nextSceneSound < s.sceneSounds.size() && s.sceneSounds[s.nextSceneSound].due <= s.clock) {
            const auto& sound = s.sceneSounds[s.nextSceneSound++];
            s.audio.sfx(sound.path, sound.gain, 1);
        }
        while (s.nextGauge < s.gaugeHistory.size() && s.clock >= chart.endMs * s.nextGauge / 99.0) {
            s.gaugeHistory[s.nextGauge++] = chart.stats().gauge;
        }
        const auto& stats = chart.stats();
        bool challengeFailed = false;
        if (s.options.practiceUntil > 0 && s.options.challenge != 0) {
            // PREMIUM TIME crashes as soon as its target is unreachable.
            // The matching-opponent target has no score in an offline session.
            const std::array targets{0, s.previousBest, 9900000, 9800000, 9700000};
            const auto possible = (2LL * (stats.total - stats.errors) - stats.near) * 5000000 / std::max(1, stats.total);
            if (s.options.challenge == 1) challengeFailed = possible < targets[s.options.target];
            else if (s.options.challenge == 2) challengeFailed = stats.errors != 0 || stats.near != 0;
            else if (s.options.challenge == 3) challengeFailed = stats.errors != 0;
        }
        if (s.megamix ? judgment >= chart.endMs + 180 && s.megamix->readyToFinish(s.clock)
                      : chart.failedRate() || challengeFailed || judgment >= chart.endMs + 180) {
            chart.advance(judgment);
            s.finish(nowMs, challengeFailed);
        }
    }
    // 1804b8f84 consumes the sound queue in order, after its due millisecond.
    const double audioFrame = std::floor(nowMs);
    while (!s.slamSoundDue.empty() && s.slamSoundDue.front() < audioFrame) {
        // Both knobs restart the same bank 13, slot 0 voice (180733090).
        s.audio.sfx("stage/sound/virtical_shot.wav", slamSampleGain, 1);
        s.slamSoundDue.pop_front();
    }
    if (s.phase == Impl::Phase::Ending) {
        // 1804d2e81–1804d2eaf measures the held chord during the crash sequence.
        if (s.shortcutAt >= 0 && nowMs - s.shortcutAt > PremiumRetryHoldMs && nowMs < s.options.practiceUntil) {
            s.quickRetry();
            return;
        }
        if (nowMs - s.phaseAt >= s.endDuration) s.makeResult(nowMs);
    }
    const double drawTime = stageDrawTime(s.clock,s.options.displayOffset);
    const auto& gauge = chart.stats();
    s.scene.setGauge(drawTime, s.megamix ? s.megamix->gearActive() :
        !gauge.excessive && s.options.permissiveRate < 0 && gauge.gauge >= .7);
    while (s.nextCue < chart.cues.size() && chart.cues[s.nextCue].time <= drawTime) {
        s.applyCue(chart.cues[s.nextCue++]);
    }
    s.scene.update(drawTime, nowMs, s.phase == Impl::Phase::Ready ? 0 : chart.bpmAt(s.clock));
    s.syncJudgmentFeedback(nowMs);
    for (int side = 0; side < 2; ++side) {
        auto& fx = s.laserFx[side];
        if (chart.tracking(side)) {
            if (fx.heldAt < 0) fx.heldAt = nowMs;
        } else fx.heldAt = -1;
    }
    const float delta = s.lastFrame < 0 ? 0.f : static_cast<float>(std::floor(nowMs) - std::floor(s.lastFrame));
    // AngleUpdater 18044c335–18044c454. One accumulator unit is ten degrees.
    constexpr float neutral = 1.f / 127;
    const auto [target, speed] = chart.tiltTarget(drawTime);
    if (std::abs(target) >= neutral) {
        const float step = delta * .00375f * speed;
        s.roll += std::clamp(target - s.roll, -step, step);
    } else if (std::abs(s.roll) >= neutral) {
        const float step = std::min(delta * speed * .0009375f, std::abs(s.roll) / 15 + neutral);
        s.roll += std::copysign(step, target - s.roll);
    } else s.roll = 0;
    s.lastFrame = nowMs;
}

bool Stage::landscape() const {
    return impl_->phase == Impl::Phase::Playing && impl_->megamix && impl_->megamix->landscape();
}

void Stage::setTouchControls(bool enabled, double now) {
    auto& s = *impl_;
    s.stopInputs(stageJudgeTime(s.chartTime(now), s.options.judgmentOffset));
    s.touchControls = enabled && !s.options.autoPlay;
}

Stage::InputClock Stage::inputClock() const {
    const double now = applicationTime();
    return {now, impl_->chartTime(now)};
}

void Stage::input(const GameInput& event, InputClock clock) {
    auto& s = *impl_;
    if (s.phase == Impl::Phase::Complete) return;
    using Type = GameInput::Type;
    const double now = applicationTime();
    const double inputAt = std::min(now, event.time);
    const double musicTime = clock.musicMs + (now - clock.applicationMs);
    const double time = stageJudgeTime(clock.musicMs + (inputAt - clock.applicationMs), s.options.judgmentOffset);
    if (s.megamix && s.phase == Impl::Phase::Playing) {
        const bool touch = event.type == Type::TouchDown || event.type == Type::TouchMove ||
                           event.type == Type::TouchUp || event.type == Type::TouchCancel;
        if (touch && !s.render.displayReady(landscape())) return;
        const bool wasOpen = s.megamix->landscape();
        if (s.megamix->input(event, musicTime, s.audio, s.options)) {
            if (!wasOpen && s.megamix->landscape()) s.stopInputs(time);
            return;
        }
    }
    if (event.type == GameInput::Type::Back || (event.type == GameInput::Type::KeyUp && event.button == Back)) {
        s.audio.pauseMusic();
        s.result = Result{};
        s.result->cancelled = true;
        s.phase = Impl::Phase::Complete;
        return;
    }
    if (event.type == GameInput::Type::FocusLost) {
        s.stopInputs(time);
        return;
    }
    const auto turn = [&](int side, float delta) {
        if (const auto* slam = s.playChart->rotate(side, delta, time, event.type != Type::TouchMove))
            s.hitSlam(*slam, musicTime, now);
    };
    if (event.type == GameInput::Type::Rotary || event.type == GameInput::Type::Scroll) {
        const std::array<float, 2> delta{event.left, event.right};
        for (int side = 0; side < 2; ++side) {
            if (s.startHeld) {
                s.speedRemainder[side] += delta[side];
                const auto step = static_cast<int>(s.speedRemainder[side] / 20);
                s.speedRemainder[side] -= step * 20;
                s.options.speed = std::clamp(s.options.speed + step * .05, .5, 12.0);
            } else if (s.phase == Impl::Phase::Playing && !s.options.autoPlay) {
                turn(side, delta[side]);
            }
        }
        return;
    }
    bool down = event.type == Type::KeyDown;
    int button = event.button;
    const bool touch = event.type == Type::TouchDown || event.type == Type::TouchMove ||
                       event.type == Type::TouchUp || event.type == Type::TouchCancel;
    if (touch) {
        if (!s.touchControls || s.phase != Impl::Phase::Playing) return;
        down = event.type == Type::TouchDown;
        if (down) {
            const auto key = std::ranges::find_if(touchKeys, [&](Rect bounds) {
                return event.x >= bounds.x && event.x < bounds.x + bounds.w &&
                       event.y >= bounds.y && event.y < bounds.y + bounds.h;
            });
            if (key != touchKeys.end()) {
                button = static_cast<int>(key - touchKeys.begin());
                if (s.touchButtons[button]) return;
                s.touchButtons[button] = event.finger;
            } else {
                if (event.x < 0 || event.x >= Width || event.y < 0 || event.y >= touchKeysY) return;
                auto& dial = s.touchDials[event.x >= Width / 2];
                if (!dial) dial = Impl::TouchDial{event.finger, event.x};
                return;
            }
        } else {
            // Each finger keeps the key or laser side where it started, even across the center.
            for (int side = 0; side < 2; ++side) {
                auto& dial = s.touchDials[side];
                if (!dial || dial->finger != event.finger) continue;
                if (event.type == Type::TouchMove) {
                    constexpr float unitsPerPixel = StageChart::RotaryUnitsPerLane / (Width / 2);
                    const float dx = event.x - std::exchange(dial->x, event.x);
                    turn(side, dx * unitsPerPixel);
                } else dial.reset();
                return;
            }
            if (event.type == Type::TouchMove) return;
            const auto key = std::ranges::find(s.touchButtons, std::optional{event.finger});
            if (key == s.touchButtons.end()) return;
            button = static_cast<int>(key - s.touchButtons.begin());
            key->reset();
        }
    } else if ((!down && event.type != Type::KeyUp) || event.repeat) return;
    if (down && button < 0) {
        // 180472250 reads the cabinet's keypad rows 2/8 (sound) and 3/9 (draw).
        switch (event.key) {
        case SDL_SCANCODE_KP_2: s.options.setTimingValue(0, s.options.timingValue(0) - 1); return;
        case SDL_SCANCODE_KP_8: s.options.setTimingValue(0, s.options.timingValue(0) + 1); return;
        case SDL_SCANCODE_KP_3: s.options.setTimingValue(1, s.options.timingValue(1) - 1); return;
        case SDL_SCANCODE_KP_9: s.options.setTimingValue(1, s.options.timingValue(1) + 1); return;
        default: break;
        }
    }
    if (button < 0 && (event.key == SDL_SCANCODE_KP_00 || event.key == SDL_SCANCODE_KP_0) && down
        && s.phase == Impl::Phase::Playing && now < s.options.practiceUntil) {
        s.options.autoRetry = !s.options.autoRetry;
        return;
    }
    if (button == Start) {
        s.startHeld = down;
        if (!down) s.speedRemainder.fill(0);
    } else if (button >= BTA && button <= FXR) {
        if (!touch) s.physicalButtons[button] = down;
        s.setButton(button, s.physicalButtons[button] || s.touchButtons[button].has_value(), time, inputAt, now);
    }
    if (now >= s.options.practiceUntil) {
        s.shortcutAt = -1;
        return;
    }
    const bool chord = s.startHeld && s.buttons[FXL] && s.buttons[FXR];
    if (chord && s.phase == Impl::Phase::Playing) {
        // GameInputCheckRequestForceTrackCrash (180397e50) sets the request
        // as soon as the chord is down. 1804c31ba consumes it and zeros the gauges.
        s.shortcutAt = inputAt;
        s.forcedCrash = true;
        s.playChart->forceCrash();
        s.finish(now);
    } else if (!chord && s.shortcutAt >= 0) {
        if (inputAt - s.shortcutAt > PremiumRetryHoldMs) s.quickRetry();
        s.shortcutAt = -1;
    }
}

std::optional<Result> Stage::takeResult() {
    return std::exchange(impl_->result, std::nullopt);
}

const PlayOptions& Stage::options() const { return impl_->options; }

} // namespace sdvx
