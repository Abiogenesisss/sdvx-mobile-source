#include "chart/stage_chart.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace sdvx {

namespace {
// 18047c5e7 divides .125 by the range in the original normalized space.
// StageLaser positions already include the range transform.
constexpr float knobTolerance = .125f;
constexpr double matchedDirectionMs = 80;
constexpr double rotaryHistoryMs = 1000. / 12; // Retained controller sample history in ms.
constexpr double cursorPreviewMs = 350; // Visual lead observed before the right phrase in the cabinet capture.
constexpr double liveEqDelay = 80; // GameAudio 1804b7eb0, control queue age in ms.

float clampKnob(float position, float range) {
    return std::clamp(position, .5f - range * .5f, .5f + range * .5f);
}
} // namespace

int StageChart::resultAt(Window table, double input, double object) const {
    const float delta = static_cast<float>(input / 1000) - static_cast<float>(object / 1000);
    int result = 0;
    for (const auto& boundary : windows_[table]) {
        if (delta < boundary.seconds) break;
        result = boundary.result;
    }
    return result;
}

StageChart::Window StageChart::chipWindow(const StageNote& note) const {
    return note.button >= 4 && note.sample != 0 ? FxChip : Chip;
}

StageNote* StageChart::currentHold(Button& button) {
    return button.nextHold < button.holds.size() ? &notes[button.holds[button.nextHold]] : nullptr;
}

bool StageChart::holding(int index) const {
    const auto& button = buttons_[index];
    return button.nextHold < button.holds.size() && notes[button.holds[button.nextHold]].active;
}

const StageLaser* StageChart::currentLaser(int side, const CursorState& state) const {
    const auto& lane = knobs_[side].lasers;
    return state.nextLaser < lane.size() ? &lasers[lane[state.nextLaser]] : nullptr;
}

StageChart::TiltTarget StageChart::tiltTarget(double time) const {
    const auto group = std::ranges::upper_bound(tiltCurves_, time, {}, [](const auto& keys) {
        return keys.front().time;
    });
    if (group != tiltCurves_.begin()) {
        const auto& keys = *std::prev(group);
        const auto next = std::ranges::upper_bound(keys, time, {}, &TiltKey::time);
        if (next != keys.end()) {
            const auto& key = *std::prev(next);
            const float progress = (time - key.time) / (next->time - key.time);
            return {std::lerp(key.value, next->value, progress), 2.f};
        }
    }

    // AngleUpdater 18044b3bf consumes the chart's unscaled cursor path.
    // Each side contributes displacement from its own outer edge.
    float target = 0;
    for (int side = 0; side < 2; ++side) {
        const auto& segments = knobs_[side].lasers;
        const auto next = std::ranges::upper_bound(segments, time, {}, [&](size_t index) {
            return lasers[index].start.time;
        });
        if (next == segments.begin()) continue;
        const auto& laser = lasers[*std::prev(next)];
        if (time >= laser.end.time) continue;
        const float progress = (time - laser.start.time) / (laser.end.time - laser.start.time);
        const float position = std::lerp(laser.start.position, laser.end.position, progress);
        target += (position - .5f) / laser.range() + .5f - side;
    }
    return {target, 1.f};
}

std::optional<float> StageChart::cursorForDraw(int side, double time) const {
    const auto& knob = knobs_[side].display;
    const auto* laser = currentLaser(side, knob);
    if (knob.entered) {
        // 18047addc draws connected cursors on the visual chart clock.
        // Keep the cursor in the segment reached by the judgment clock.
        if (knob.active && !laser->slam()) return laser->positionAt(tickAt(time));
        return knob.position;
    }
    if (laser && laser->start.time - time <= cursorPreviewMs) return laser->start.position;
    return std::nullopt;
}

void StageChart::setFeedback(int button, int result) {
    feedback_[button] = result;
    ++feedbackSequence_[button];
}

void StageChart::judgeChip(StageNote& note, int result) {
    note.judged = true;
    record(result, ChipObject, note.start);
    setFeedback(note.button, result);
}

void StageChart::publishHold(int button, const Button& state, const StageNote* hold) {
    if (button < 4) return;
    const int index = (state.down || autoPlay_) && hold && hold->active && hold->preset != 0
        ? static_cast<int>(hold - notes.data()) : -1;
    holds_[button - 4].store(index, std::memory_order_relaxed);
}

StageChart::KnobAudio StageChart::tabControl(int side, const CursorState& knob, const StageLaser* laser, double time) const {
    if (!laser || !knob.active || laser->start.time > time) return {};
    const int id = laser->start.filter;
    const auto inward = [&](float x) {
        const float position = (x - .5f) / laser->range() + .5f;
        return std::clamp(side ? 1 - position : position, 0.f, 1.f);
    };
    if (id == 0) {
        // TumamiNote 180477b40 evaluates the chart curve once the knob is in contact.
        return {0, static_cast<int>(127 * inward(laser->positionAt(tickAt(time)))), false};
    }
    if (id < 0 || id > 255 || static_cast<size_t>(id) > tabPresets_.size() || tabPresets_[id - 1][0] == 0)
        return {0, 0, true};
    const auto& assignments = tabAssignments_[id - 1];
    const bool assigned = assignments[0].parameter || assignments[1].parameter;
    const float position = assigned ? laser->positionAt(tickAt(time)) : knob.position;
    const auto fraction = static_cast<uint32_t>(inward(position) * tabFractionMask);
    return {(static_cast<uint32_t>(id) << tabFractionBits) | fraction, 0, true};
}

void StageChart::publishTabs(double time) {
    const auto& [left, right] = knobAudio_;
    if (left.authored || right.authored) {
        pendingEq_.clear();
        queuedEq_ = liveEq_ = 0;
    } else {
        const int position = std::max(left.position, right.position);
        if (position != queuedEq_) {
            queuedEq_ = position;
            pendingEq_.emplace_back(time, position);
        }
        while (!pendingEq_.empty() && time - pendingEq_.front().first > liveEqDelay) {
            liveEq_ = pendingEq_.front().second;
            pendingEq_.pop_front();
        }
    }
    const auto snapshot = uint64_t{left.preset} | (uint64_t{right.preset} << tabControlBits) |
                          (static_cast<uint64_t>(liveEq_) << (2 * tabControlBits));
    tabControls_.store(snapshot, std::memory_order_relaxed);
}

int StageChart::laserMaterial(const StageLaser& laser) const {
    const auto& knob = knobs_[laser.side].display;
    const auto* current = currentLaser(laser.side, knob);
    if (!knob.entered || advancedTo_ < laser.start.sectionStart ||
        current->start.sectionStart != laser.start.sectionStart) return 0;
    // Sustained contact lights every segment of the current section.
    return knob.active ? 1 : 2;
}

void StageChart::matchHold(Button& button, double time) {
    if (!button.holdPressedAt) return;
    while (button.nextWindow < button.holdWindows.size()) {
        auto& point = checks_[button.holdWindows[button.nextWindow]];
        if (point.opens > time) break;
        if (!point.resolved) {
            if (*button.holdPressedAt < notes[point.object].holdOpens) break;
            point.resolved = true;
            record(judgmentCritical, HoldObject, point.time);
        }
        ++button.nextWindow;
    }
}

ButtonPress StageChart::press(int index, double time) {
    advance(time);
    auto& button = buttons_[index];
    if (button.down) return {};
    button.down = true;
    auto* hold = currentHold(button);
    const bool inHold = hold && time >= hold->holdOpens && time <= hold->end;
    // 18041b50d queues objects when their early window opens. A chip consumes
    // the press (1804acc13), and a hold removes it from the chip queue (1804ad0e0).
    if (button.nextChip < button.chips.size()) {
        auto& chip = notes[button.chips[button.nextChip]];
        const auto window = chipWindow(chip);
        const double chipOpens = chip.start + windows_[window].front().seconds * 1000.0;
        if (!inHold || time > hold->holdDeadline || chipOpens <= hold->holdOpens) {
            const int result = resultAt(window, time, chip.start);
            if (result != 0 && result != judgmentMiss) {
                judgeChip(chip, result);
                if (result < 2 || result > 8) return {.judgment = result};
                return {result, chip.sample, chip.start - time};
            }
        }
    }
    if (!inHold) return {};
    button.holdPressedAt = time;
    hold->active = true;
    publishHold(index, button, hold);
    matchHold(button, time);
    setFeedback(index, judgmentCritical);
    return {.judgment = judgmentCritical};
}

void StageChart::release(int index, double time) {
    advance(time);
    releaseButton(index, time);
}

void StageChart::releaseButton(int index, double time) {
    auto& button = buttons_[index];
    if (!button.down) return;
    button.down = false;
    if (button.holdPressedAt) {
        button.presses.emplace_back(*button.holdPressedAt, time);
        button.holdPressedAt.reset();
    }
    if (auto* hold = currentHold(button)) hold->active = false;
    publishHold(index, button, nullptr);
}

void StageChart::clearInputs(double time) {
    advance(time);
    for (int index = 0; index < 6; ++index) releaseButton(index, time);
    for (int side = 0; side < 2; ++side) {
        auto& knob = knobs_[side];
        advanceKnob(side, knob, knob.confirmedAt, advancedTo_, true);
        knob.confirmedAt = advancedTo_;
        knob.fractionalCounts = 0;
        knob.inputAt = advancedTo_;
        knob.heldDirection = 0;
        knob.directionUntil = advancedTo_;
        knob.active = false;
        knob.display = knob;
    }
    flushLaserResults();
    knobAudio_ = {};
    pendingEq_.clear();
    queuedEq_ = liveEq_ = 0;
    tabControls_.store(0, std::memory_order_relaxed);
}

const StageLaser* StageChart::matchSlam(int side, int direction, double time) {
    auto& knob = knobs_[side];
    const auto* current = currentLaser(side, knob);
    if (!knob.entered || !current) return nullptr;
    const auto* next = knob.nextLaser + 1 < knob.lasers.size() ? &lasers[knob.lasers[knob.nextLaser + 1]] : nullptr;
    Checkpoint* outgoing = nullptr;
    while (knob.nextSlam < knob.slams.size() && checks_[knob.slams[knob.nextSlam]].resolved) ++knob.nextSlam;
    for (size_t i = knob.nextSlam; i < knob.slams.size(); ++i) {
        const size_t index = knob.slams[i];
        auto& check = checks_[index];
        if (time < check.time + windows_[LaserSlam].front().seconds * 1000.) break;
        auto& hit = lasers[check.object];
        if (&hit == current && !check.resolved) outgoing = &check;
        if (check.resolved || time >= check.deadline || hit.direction() != direction) continue;
        // An independent head starts with its own cursor. If the outgoing tail is
        // still waiting for the opposite turn, it must not swallow this input.
        const bool incomingHead = next == &hit && hit.start.startsPhrase && current->slam() &&
                                  time >= hit.start.time;
        // 18047c5cd publishes the turn direction before the tracking distance
        // check. The slam referee (1804ad35c/1804ad3b0) tests direction and time.
        if (!incomingHead && hit.start.sectionStart != current->start.sectionStart) continue;
        if (incomingHead && outgoing && !outgoing->queued) {
            // Settle the older note first even if the next turn has already arrived.
            pendingResults_.push_back({outgoing, 0, LaserObject, true, outgoing->time});
            outgoing->queued = true;
        }
        check.resolved = hit.slamHit = true;
        if (!check.queued) record(judgmentCritical, LaserObject, check.time, true);
        if (incomingHead) {
            advanceKnob(side, knob, time, time, true);
        } else if (time >= hit.start.time) {
            knob.active = true;
            knob.position = hit.end.position;
            knob.heldDirection = 0;
            knob.directionUntil = time;
        }
        return &hit;
    }
    return nullptr;
}

const StageLaser* StageChart::rotate(int side, float delta, double time, bool discreteCounts) {
    auto& knob = knobs_[side];
    if (autoPlay_ || time < knob.confirmedAt) return nullptr;
    if (time > advancedTo_) advance(time);
    advanceKnob(side, knob, knob.confirmedAt, time, true);
    knob.confirmedAt = time;
    float counts = delta;
    if (delta != 0 && discreteCounts) {
        if (time - knob.inputAt > rotaryHistoryMs) knob.fractionalCounts = 0;
        knob.inputAt = time;
        knob.fractionalCounts += delta;
        counts = std::trunc(knob.fractionalCounts);
        knob.fractionalCounts -= counts;
    }
    const int direction = (counts > 0) - (counts < 0);
    const auto* hit = direction ? matchSlam(side, direction, time) : nullptr;
    const auto* laser = currentLaser(side, knob);
    if (!hit && counts && knob.entered && time >= laser->start.time && time <= laser->cursorEnd) {
        const float target = laser->slam() ? laser->start.position : laser->positionAt(tickAt(time));
        // The cabinet adds dial travel in normalized coordinates (18047c808),
        // then scales the cursor for display (18043e38f). Touch is already in lane space.
        const float range = laser->range();
        const float travel = (counts / RotaryUnitsPerLane) * (discreteCounts ? range : 1.f);
        const float moved = clampKnob(knob.position + travel, range);
        if (laser->slam()) {
            knob.position = moved;
            knob.active = false;
        } else {
            const int chartDirection = laser->direction();
            const bool holdingDirection = time < knob.directionUntil;
            if (!holdingDirection || direction == chartDirection) knob.heldDirection = direction;

            const bool beforeTurn = laser->turnAssistAt && time >= *laser->turnAssistAt && time < laser->end.time;
            if (knob.active && (!chartDirection || beforeTurn)) {
                // 18047c867: keep contact and take the raw direction during the approach to the turn.
                knob.position = target;
                knob.heldDirection = direction;
                knob.directionUntil = time + contactGraceMs;
            } else if (holdingDirection && !knob.heldDirection) {
                knob.position = target;
            } else if (chartDirection && knob.heldDirection == chartDirection) {
                // 18047c66a: an attached cursor follows, and an approaching cursor stops at the line.
                const bool crosses = (target - knob.position) * direction > 0 && (moved - target) * direction >= 0;
                knob.position = knob.active || crosses ? target : moved;
                if (direction == chartDirection && std::abs(knob.position - target) < knobTolerance)
                    knob.directionUntil = time + matchedDirectionMs;
            } else {
                knob.position = moved;
            }
            knob.active = std::abs(knob.position - target) < knobTolerance;
        }
        if (knob.active) markLaserContact(knob, time, time, false);
    }
    knob.display = knob;
    knobAudio_[side] = time < advancedTo_ ? advanceKnob(side, knob.display, time, advancedTo_, false)
                                          : tabControl(side, knob, laser, time);
    publishTabs(advancedTo_);
    flushLaserResults();
    return hit;
}

void StageChart::markLaserContact(Knob& knob, double from, double to, bool following) {
    const auto object = knob.lasers[knob.nextLaser];
    const auto& laser = lasers[object];
    const double early = windows_[LaserTrack].front().seconds * 1000.0;
    while (knob.nextTrack < knob.tracks.size() && checks_[knob.tracks[knob.nextTrack]].deadline < from)
        ++knob.nextTrack;
    for (size_t i = knob.nextTrack; i < knob.tracks.size(); ++i) {
        auto& check = checks_[knob.tracks[i]];
        const double start = std::max(from, check.time + early);
        // The first MISS boundary is exclusive, including a contact acquired by an input at that instant.
        const double end = std::min(to, std::nextafter(check.deadline, -std::numeric_limits<double>::infinity()));
        if (check.time + early > to) break;
        if (check.contacted || start > end ||
            lasers[check.object].start.sectionStart != laser.start.sectionStart) continue;
        double contact = std::clamp(check.time, start, end);
        if (!following && std::abs(knob.position - laser.positionAt(tickAt(contact))) >= knobTolerance) {
            const float a = laser.positionAt(tickAt(start)), b = laser.positionAt(tickAt(end));
            if (a == b || knob.position <= std::min(a,b) - knobTolerance ||
                          knob.position >= std::max(a,b) + knobTolerance) continue;
            const double p = (std::clamp(knob.position, std::min(a,b), std::max(a,b)) - laser.start.position) /
                             (laser.end.position - laser.start.position);
            contact = std::clamp(timeAt(std::lerp(double(laser.start.tick), double(laser.end.tick), p)), start, end);
        }
        if (contact <= knob.consumedContact) continue;
        knob.consumedContact = contact;
        check.contacted = true;
    }
}

StageChart::KnobAudio StageChart::advanceKnob(int side, CursorState& knob, double from, double to, bool judging) {
    const auto& lane = knobs_[side].lasers;
    const auto* laser = currentLaser(side, knob);
    while (laser) {
        // The cabinet's cursor waits for the next phrase packet (18047bf40).
        // Arm the new phrase within the chart's early slam window.
        const double arm = laser->start.time + (laser->start.startsPhrase ? windows_[LaserSlam].front().seconds * 1000.0 : 0.);
        if (to < arm) break;
        const bool entering = !knob.entered;
        if (entering) {
            knob.entered = true;
            if (laser->start.startsPhrase) {
                knob.position = laser->start.position;
                knob.active = false;
                knob.direction = 0;
                knob.heldDirection = 0;
                knob.directionUntil = laser->slam() ? laser->start.time : laser->start.time + contactGraceMs;
            }
        }
        if (laser->slamHit && to >= laser->start.time && (entering || from < laser->start.time)) {
            knob.position = laser->end.position;
            knob.active = true;
            knob.heldDirection = 0;
            knob.directionUntil = laser->start.time;
        }
        const double start = std::max(from, laser->start.time);
        const double end = std::min(to, laser->end.time);
        if (autoPlay_) {
            if (to >= laser->start.time) knob.position = laser->positionAt(tickAt(end));
        } else if (start <= end && !laser->slam()) {
            const int direction = laser->direction();
            const auto track = [&](double first, double last) {
                const float target = laser->positionAt(tickAt(first));
                const bool touching = std::abs(knob.position - target) < knobTolerance;
                double followEnd = first;
                if (touching && !direction) {
                    followEnd = last;
                    knob.position = target;
                    knob.heldDirection = 0;
                    knob.directionUntil = last + contactGraceMs;
                } else if (touching && (!knob.heldDirection || knob.heldDirection == direction ||
                                        (laser->turnAssistAt && first >= *laser->turnAssistAt))) {
                    followEnd = std::clamp(knob.directionUntil, first, last);
                    if (followEnd > first) knob.position = laser->positionAt(tickAt(followEnd));
                }
                if (judging && followEnd > first) markLaserContact(knobs_[side], first, followEnd, true);
                // Check the swept interval after follow expires, including contacts between frames.
                if (judging) markLaserContact(knobs_[side], followEnd, last, false);
            };
            double first = start;
            if (laser->turnAssistAt && start <= *laser->turnAssistAt && from < *laser->turnAssistAt &&
                *laser->turnAssistAt <= end) {
                const double assistAt = *laser->turnAssistAt;
                track(first, assistAt);
                const float target = laser->positionAt(tickAt(assistAt));
                if (knob.heldDirection && assistAt < knob.directionUntil &&
                    std::abs(knob.position - target) < knobTolerance) {
                    knob.position = target;
                    knob.heldDirection = 0;
                    knob.directionUntil = assistAt + contactGraceMs;
                }
                first = assistAt;
            }
            track(first, end);
        }
        if (start <= end) {
            const float target = laser->positionAt(tickAt(end));
            if (!laser->slam() || autoPlay_) knob.active = std::abs(knob.position - target) < knobTolerance;
            if (laser->direction() != knob.direction && !laser->slam() && knob.active)
                knob.corner = {laser->start.time, target, laser->direction()};
            knob.direction = laser->direction();
        }
        const auto* next = knob.nextLaser + 1 < lane.size() ? &lasers[lane[knob.nextLaser + 1]] : nullptr;
        const bool phraseTail = !next || next->start.startsPhrase;
        double retire = phraseTail ? laser->cursorEnd : laser->end.time;
        bool keepBoundary = !autoPlay_ && (phraseTail || laser->slam() || next->slam());
        if (phraseTail && next && (autoPlay_ || laser->slamHit || next->slamHit || !laser->slam() || !next->slam())) {
            // An unresolved terminal slam still owns its late window. Once hit,
            // it can hand over to the next head slam at that head's own opening.
            const double handoff = laser->slamHit && next->slam()
                ? std::max(laser->end.time, next->start.time + windows_[LaserSlam].front().seconds * 1000.)
                : next->start.time;
            if (handoff <= retire) {
                retire = handoff;
                keepBoundary = false;
            }
        }
        if (to < retire || (to == retire && keepBoundary)) break;
        // 18047c0a1: the exit animation belongs to the retiring phrase.
        if (phraseTail && knob.active) knob.exit = {retire, knob.position};
        from = std::max(from, laser->end.time);
        knob.entered = false;
        ++knob.nextLaser;
        laser = currentLaser(side, knob);
    }
    if (!knob.entered) {
        knob.active = false;
        knob.position = static_cast<float>(side);
        knob.heldDirection = 0;
        knob.directionUntil = to;
    }
    return tabControl(side, knob, laser, to);
}

void StageChart::advance(double time) {
    if (time < advancedTo_) return;
    if (autoPlay_) {
        autoFeedback_.samples.clear();
        autoFeedback_.slams.clear();
    }
    for (int side = 0; side < 2; ++side) {
        auto& knob = knobs_[side];
        // A delivered HID report confirms this axis immediately. Between reports,
        // keep the cursor at the sample clock and project a copy for display/audio.
        const double confirmed = std::max(knob.confirmedAt, autoPlay_ ? time : time - rotaryHistoryMs);
        const auto audio = advanceKnob(side, knob, knob.confirmedAt, confirmed, true);
        knob.confirmedAt = confirmed;
        knob.display = knob;
        knobAudio_[side] = confirmed < time ? advanceKnob(side, knob.display, confirmed, time, false) : audio;
    }
    publishTabs(time);
    advancedTo_ = time;
    for (auto& button : buttons_) {
        matchHold(button, time);
        while (button.nextChip < button.chips.size()) {
            auto& note = notes[button.chips[button.nextChip]];
            if (!note.judged) {
                if (autoPlay_) {
                    if (time < note.start) break;
                    judgeChip(note, 6);
                    if (note.sample != 0) autoFeedback_.samples.push_back(&note);
                } else {
                    if (resultAt(chipWindow(note), time, note.start) != judgmentMiss) break;
                    judgeChip(note, judgmentMiss);
                }
            }
            ++button.nextChip;
        }
    }
    while (nextCheck_ < checks_.size() && (autoPlay_ ? checks_[nextCheck_].time : checks_[nextCheck_].deadline) <= time) {
        auto& check = checks_[nextCheck_++];
        const int result = judge(check);
        if (check.scores && result != 0)
            record(result, check.type >= Track ? LaserObject : HoldObject, check.time, check.type == Slam);
    }
    flushLaserResults();
    for (int i = 0; i < 6; ++i) {
        auto& button = buttons_[i];
        while (button.nextHold < button.holds.size()) {
            auto& note = notes[button.holds[button.nextHold]];
            if (autoPlay_ ? note.end > time : note.end >= time) break;
            note.active = false;
            ++button.nextHold;
            if (button.nextHold == button.holds.size() || notes[button.holds[button.nextHold]].holdOpens != note.holdOpens) {
                button.holdPressedAt.reset();
                button.presses.clear();
            }
        }
        auto* hold = currentHold(button);
        if (hold) {
            hold->active = autoPlay_ ? time >= hold->start && time < hold->end
                : button.holdPressedAt && *button.holdPressedAt >= hold->holdOpens && time <= hold->end;
        }
        publishHold(i, button, hold);
    }
}

int StageChart::judge(Checkpoint& check) {
    if (autoPlay_) {
        if (check.type == Head) {
            auto& note = notes[check.object];
            setFeedback(note.button, judgmentCritical);
        } else if (check.type == Tail) {
            notes[check.object].judged = true;
        } else if (check.type == Slam) autoFeedback_.slams.push_back(&lasers[check.object]);
        return judgmentCritical;
    }
    if (check.type == Head || check.type == Hold) {
        if (check.resolved) return 0;
        check.resolved = true;
        return judgmentMiss;
    }
    if (check.type == Tail) {
        auto& note = notes[check.object];
        note.active = false;
        note.judged = true;
        return 0;
    }
    if (check.type == HoldSpan) {
        // 1804acf21–1804acf86 requires strictly more than 75% coverage.
        const auto& note = notes[check.object];
        auto& button = buttons_[note.button];
        const double start = check.opens, end = check.time;
        while (!button.presses.empty() && button.presses.front().second <= start) button.presses.pop_front();
        double held = 0;
        for (const auto& [down, up] : button.presses)
            held += std::max(0.0, std::min(end, up) - std::max(start, down));
        if (button.holdPressedAt && *button.holdPressedAt >= note.holdOpens)
            held += std::max(0.0, end - std::max(start, *button.holdPressedAt));
        return held > (end - start) * .75 ? judgmentCritical : judgmentMiss;
    }
    if (check.resolved || check.queued) return 0;
    if (!check.contacted && knobs_[lasers[check.object].side].confirmedAt < check.deadline) {
        pendingResults_.push_back({&check, 0, LaserObject, check.type == Slam, check.time});
        check.queued = true;
        return 0;
    }
    check.resolved = true;
    return check.type == Track && check.contacted ? judgmentCritical : judgmentMiss;
}

void StageChart::flushLaserResults() {
    while (!pendingResults_.empty()) {
        const auto entry = pendingResults_.front();
        int result = entry.result;
        if (entry.waiting) {
            const auto& knob = knobs_[lasers[entry.waiting->object].side];
            const bool hit = entry.waiting->resolved || entry.waiting->contacted;
            if (!hit && knob.confirmedAt < entry.waiting->deadline) break;
            result = hit ? judgmentCritical : judgmentMiss;
            entry.waiting->resolved = true;
        }
        applyResult(result, entry.kind, entry.objectMs, entry.slam);
        pendingResults_.pop_front();
    }
}

StageScoreSection& StageChart::scoreSection(double objectMs) {
    const auto next = std::ranges::upper_bound(scoreSections_, objectMs, {}, &StageScoreSection::startMs);
    return next == scoreSections_.begin() ? scoreSections_.front() : *std::prev(next);
}

void StageChart::record(int result, Kind kind, double objectMs, bool slam) {
    if (pendingResults_.empty()) applyResult(result, kind, objectMs, slam);
    else pendingResults_.push_back({nullptr, result, kind, slam, objectMs});
}

void StageChart::applyResult(int result, Kind kind, double objectMs, bool slam) {
    ++results_[kind][result];
    const bool chip = kind == ChipObject;
    const bool hit = result >= 2 && result <= 8;
    const bool near = result == 2 || result == 8;
    // 180449a10..449c15 indexes the combo snapshot by the object's
    // authored time. An early first hit belongs to the incoming turn.
    auto* current = &stats_;
    if (!scoreSections_.empty()) {
        auto& section = scoreSection(objectMs);
        section.hits.push_back({static_cast<uint8_t>(result), chip});
        current = &section.score;
        if (!hit) ++stats_.errors;
        else if (near) ++stats_.near;
        else ++stats_.critical;
    }
    if (hit) {
        if (near) ++current->near;
        else ++current->critical;
        current->lastHitChain = ++current->chain;
        current->lastHitGold = current->errors == 0;
        if (current->chain > current->maxChain && current->chain % 100 == 0)
            current->milestoneGold = current->lastHitGold;
        current->maxChain = std::max(current->maxChain, current->chain);
        stats_.maxChain = std::max(stats_.maxChain, current->maxChain);
    } else {
        ++current->errors;
        current->chain = 0;
    }
    if (failedRate_) return;
    if (permissive_) {
        // 180446690 and its note-weight callbacks apply the table in percentage points.
        const float rate = static_cast<float>(stats_.gauge * 100.);
        const float weight = chip || slam ? 1.f : .25f;
        const float lossScale = rate < 30.f ? .3f + (.7f * rate) / 30.f : 1.f;
        const float change = hit ? static_cast<float>(gaugeGain_) * (near ? 1.f / 3.f : 1.f)
                                 : -3.4f * lossScale;
        const float next = std::clamp(rate + change * weight, 0.f, 100.f);
        stats_.gauge = next / 100.;
        failedRate_ = next == 0.f;
        return;
    }

    const double effectiveChange = effectiveGaugeChange(gaugeGain_, chip, hit, near);
    effectiveGauge_ = std::clamp(effectiveGauge_ + effectiveChange, 0.0, 1.0);
    if (stats_.excessive && excessiveGauge_ > 0) {
        excessiveGauge_ = std::clamp(excessiveGauge_ + effectiveChange * (hit ? .55 : 2), 0.0, 1.0);
    }
    if (stats_.ultra) {
        // 1804a9120 mode 6 uses the original judgement ID, including the two kinds of ERROR.
        constexpr std::array<float, 11> changes{0, -20, -4, 0, 1, 1, 1, 0, -4, -20, -20};
        const float change = changes[result];
        const float weight = chip || slam ? 1.f : .25f;
        const float rate = static_cast<float>(stats_.gauge * 100.);
        // 180446690 uses the 0.01-point floor for judgements 2–8, including NEAR.
        const float next = std::clamp(rate + change * weight * (change > 0 ? static_cast<float>(ultraGain_) : 1.f),
                                      hit ? .01f : 0.f, 100.f);
        stats_.gauge = next / 100.;
        if (next > 0) return;
        if (!ars_) {
            failedRate_ = true;
            return;
        }
        stats_.ultra = false;
    }
    if (stats_.excessive && excessiveGauge_ == 0) {
        if (ars_) stats_.excessive = false;
        else failedRate_ = true;
    }
    stats_.gauge = stats_.excessive ? excessiveGauge_ : effectiveGauge_;
}

int StageChart::score() const {
    return stats_.total == 0 ? 0 : static_cast<int>((2LL * stats_.critical + stats_.near) * 5000000 / stats_.total);
}

int StageChart::exScore() const {
    const auto& chips = results_[ChipObject];
    return 5 * (chips[4] + chips[6]) + 4 * (chips[3] + chips[5] + chips[7]) +
           2 * (chips[2] + chips[8] + results_[HoldObject][judgmentCritical] + results_[LaserObject][judgmentCritical]);
}

ClearType StageChart::clearType(bool showS, bool forcedCrash) const {
    if (forcedCrash || failedRate_) return ClearType::Crash;
    if (stats_.errors == 0 && stats_.critical + stats_.near == stats_.total) {
        if (stats_.near != 0) return ClearType::Ultimate;
        const auto& chips = results_[ChipObject];
        return showS && chips[4] + chips[6] == totalChips_ ? ClearType::SPerfect : ClearType::Perfect;
    }
    return permissive_ || stats_.excessive || stats_.gauge >= .7 ? ClearType::Complete : ClearType::Crash;
}

} // namespace sdvx
