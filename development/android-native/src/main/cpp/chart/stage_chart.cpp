#include "chart/stage_chart.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <random>
#include <ranges>
#include <sstream>
#include <stdexcept>
#include <nlohmann/json.hpp>

namespace sdvx {

namespace {
int value(const nlohmann::json& fields, size_t index, int fallback = 0) {
    if (index >= fields.size()) return fallback;
    const auto& item = fields[index];
    return item.is_number_integer() ? item.get<int>() : std::stoi(item.get<std::string>());
}
} // namespace

float StageLaser::range() const { return std::max(start.range, end.range); }

float StageLaser::positionAt(double tick) const {
    if (start.tick == end.tick) return end.position;
    const auto t = std::clamp((tick - start.tick) / (end.tick - start.tick), 0.0, 1.0);
    return static_cast<float>(std::lerp(start.position, end.position, t));
}

// Both battles consume the original scoring checks. Arena does not enable
// section scoring on the player's chart, which would redirect the chain.
static void forScorePoints(const auto& notes, const auto& checks, auto emit) {
    for (const auto& note : notes)
        if (!note.longNote) emit(note.start, true);
    for (const auto& check : checks)
        if (check.scores) emit(check.time, false);
}

ScoreTimeline StageChart::scoreTimeline() const {
    ScoreTimeline result{{}, gaugeGain_};
    result.points.reserve(stats_.total);
    forScorePoints(notes, checks_, [&](double time, bool chip) { result.points.push_back({time, chip}); });
    std::ranges::stable_sort(result.points, {}, &StageScoreSection::Point::time);
    return result;
}

StageChart::StageChart(const nlohmann::json& source, bool mirror, bool excessive, bool ars, bool autoPlay,
                       double permissiveRate, int randomMode, uint32_t seed, bool ultra)
    : endMs(source.at("chart_end").at("time_ms").get<double>()),
      ticksPerQuarter_(source.at("ticks_per_quarter").get<int>()), ars_(ars), autoPlay_(autoPlay),
      permissive_(permissiveRate >= 0) {
    stats_.ultra = ultra && !permissive_;
    stats_.excessive = (excessive || ultra) && !permissive_;
    stats_.gauge = permissive_ ? permissiveRate : stats_.excessive ? 1.0 : 0.0;
    knobs_[1].position = knobs_[1].display.position = 1;

    if (const auto it = source.find("tempo_map"); it != source.end()) {
        for (const auto& row : *it) {
            const Tempo tempo{row.at("tick").get<int>(), row.at("time_ms").get<double>(), row.at("bpm").get<double>()};
            tempos_.push_back(tempo);
        }
    } else {
        tempos_.push_back({0, 0, source.at("bpm").get<double>()});
    }
    if (ticksPerQuarter_ < 4 || tempos_.empty()) throw std::runtime_error("Invalid VOX tempo map");
    // VOX 1802d77c0: the tick grid restarts at meter changes and selects
    // quarter/eighth-beat spacing using the BPM at each grid point.
    std::vector<int> meterStarts{0}, meterNumerators{4}, grid;
    if (source.contains("meter_map")) {
        meterStarts.clear();
        meterNumerators.clear();
        for (const auto& meter : source.at("meter_map")) {
            meterStarts.push_back(meter.at("tick"));
            meterNumerators.push_back(meter.value("numerator", 4));
        }
    }
    const int endTick = source.at("chart_end").at("tick");
    for (size_t m = 0; m < meterStarts.size(); ++m) {
        const int end = m + 1 < meterStarts.size() ? meterStarts[m + 1] : endTick;
        for (int tick = meterStarts[m]; tick < end;) {
            grid.push_back(tick);
            tick += ticksPerQuarter_ / (bpmAt(timeAt(tick)) >= 255 ? 2 : 4);
        }
    }
    const auto checkTicks = [&](int begin, int end, int step) {
        std::vector<double> times;
        if (step == 0) {
            for (auto tick = std::lower_bound(grid.begin(), grid.end(), begin); tick != grid.end() && *tick < end; ++tick)
                times.push_back(timeAt(*tick));
        } else {
            for (size_t m = 0; m < meterStarts.size() && meterStarts[m] < end; ++m) {
                const int stop = m + 1 < meterStarts.size() ? std::min(end, meterStarts[m + 1]) : end;
                const int first = meterStarts[m] + std::max(0, (begin - meterStarts[m] + step - 1) / step) * step;
                for (int tick = first; tick < stop; tick += step) times.push_back(timeAt(tick));
            }
        }
        return times;
    };

    const auto sections = source.find("other_vox_sections");
    const auto meters = source.find("meter_map");
    const bool sourcePostEffects = sections != source.end() && sections->contains("POSTEFFECT") && meters != source.end();
    for (const auto& row : source.at("controllers")) {
        const auto& name = row.at("name").get_ref<const std::string&>();
        // Prior exporters mirrored these rows and lost target metadata and millisecond durations.
        if (sourcePostEffects && (name == "ChromaticAbberationStrength" || name == "RadicalBlurStrength" ||
            name == "ChromaticAberrationStrength" || name == "CrtMonitorEffectActive" ||
            name == "CrtMonitorEffectDistortion" || name == "SetFrameLabel")) continue;
        cues.push_back({
            name,
            row.at("time_ms").get<double>(),
            timeAt(row.at("tick").get<int>() + row.at("duration_ticks").get<int>()),
            row.at("parameters").get<std::vector<std::string>>(), row.value("mode",0)
        });
    }
    if (sourcePostEffects) {
        const auto resolution = sections->find("BEAT RESOLUTION");
        const int tickScale = ticksPerQuarter_ /
            (resolution == sections->end() ? 48 : std::stoi(resolution->front().get<std::string>()));
        for (const auto& row : sections->at("POSTEFFECT")) {
            std::istringstream fields(row.get<std::string>());
            std::string position, duration, effect, parameter, first, last;
            int mode;
            unsigned target, index;
            if (!(fields >> position >> mode >> duration >> effect >> target >> index >> parameter >> first >> last))
                continue;
            int bar, beat, offset;
            char comma;
            std::istringstream positionFields(position);
            if (!(positionFields >> bar >> comma >> beat >> comma >> offset)) continue;
            const auto meter = std::ranges::find_if(*meters | std::views::reverse,
                [bar](const auto& entry) { return entry.at("bar").template get<int>() <= bar; });
            if (meter == meters->rend()) continue;
            const int beats = (bar - meter->at("bar").get<int>()) * meter->at("numerator").get<int>() + beat - 1;
            const int tick = meter->at("tick").get<int>() + beats * (4 * ticksPerQuarter_ / meter->at("denominator").get<int>())
                           + offset * tickScale;
            const auto start = timeAt(tick);
            if (effect == "SetFrameLabel") {
                cues.push_back({effect, start, start, {std::to_string(target), std::move(parameter)}, mode});
                continue;
            }
            if (target >= 2 || index >= 2) continue;
            const auto end = duration.ends_with("ms") ? start + std::stod(duration)
                : timeAt(tick + std::stoi(duration) * tickScale);
            cues.push_back({effect + parameter, start, end, {std::move(first), std::move(last)}, mode,
                            std::nullopt, StageCue::PostTarget{target, index}});
        }
        std::stable_sort(cues.begin(), cues.end(), [](const auto& left, const auto& right) { return left.time < right.time; });
    }
    // BuildTilt 180459520 uses the third parameter to group keys. Only the
    // standalone row or the closing row supplies its end value and duration.
    std::vector<TiltKey> tiltGroup;
    for (const auto& cue : cues) {
        if (cue.name != "Tilt") continue;
        const int mode = static_cast<int>(std::stof(cue.parameters.at(2)));
        const bool starts = tiltGroup.empty();
        if (starts && (mode < 0 || mode > 2)) continue;
        const auto target = [&](size_t index) {
            const float value = std::stof(cue.parameters.at(index));
            return std::abs(value) <= .01f ? 0.f : value * (mirror ? 2.375f : -2.375f);
        };
        tiltGroup.push_back({cue.time, target(0)});
        if ((starts && mode == 1) || mode == 3) {
            tiltGroup.push_back({cue.end, target(1)});
            tiltCurves_.push_back(std::move(tiltGroup));
            tiltGroup.clear();
        }
    }
    if (tiltGroup.size() >= 2) tiltCurves_.push_back(std::move(tiltGroup));
    if (source.contains("meter_map")) {
        const auto& meters = source.at("meter_map");
        size_t control = 0;
        bool hidden = false;
        for (size_t m = 0; m < meters.size(); ++m) {
            const auto& meter = meters[m];
            const int end = m + 1 < meters.size() ? meters[m + 1].at("tick").get<int>() : endTick;
            const int width = ticksPerQuarter_ * 4 * meter.value("numerator",4) / meter.value("denominator",4);
            for (int tick = meter.at("tick"); tick < end; tick += width) {
                const auto time = timeAt(tick);
                while (control < cues.size() && cues[control].time <= time) {
                    const auto& cue = cues[control++];
                    if (cue.name == "BAROFF") hidden = cue.parameters[0] == "ON";
                }
                if (!hidden) barLines.push_back(time);
            }
        }
    }
    int voxVersion = 10;
    double gaugeMultiplier = 1;
    if (const auto sections = source.find("other_vox_sections"); sections != source.end()) {
        if (const auto version = sections->find("FORMAT VERSION"); version != sections->end())
            voxVersion = value(*version, 0, voxVersion);
        if (const auto option = sections->find("BPM OPTION"); option != sections->end()) {
            bool constant = false;
            double bpm = tempos_.front().bpm;
            for (const auto& row : *option) {
                std::istringstream fields(row.get_ref<const std::string&>());
                std::string name;
                fields >> name;
                if (name == "ConstantScroll") fields >> constant;
                else if (name == "RepresentativeBpm") fields >> bpm;
            }
            if (constant) representativeBpm_ = bpm;
        }
        if (const auto option = sections->find("GAUGE OPTION"); option != sections->end()) {
            for (const auto& row : *option) {
                std::istringstream fields(row.get_ref<const std::string&>());
                std::string name;
                fields >> name;
                if (name == "TotalGaugeMag") fields >> gaugeMultiplier;
            }
        }
        const auto load = [&](const char* name, std::vector<Preset>& presets) {
            const auto section = sections->find(name);
            if (section == sections->end()) return;
            for (const auto& row : *section) {
                Preset preset{};
                const auto& line = row.get_ref<const std::string&>();
                const char* field = line.c_str();
                for (float& parameter : preset) {
                    char* end;
                    parameter = std::strtof(field, &end);
                    if (*end != ',') break;
                    field = end + 1;
                }
                presets.push_back(preset);
            }
        };
        load("FXBUTTON EFFECT INFO", buttonPresets_);
        if (buttonPresets_.size() % 2) buttonPresets_.emplace_back();
        load("TAB EFFECT INFO", tabPresets_);
        std::vector<Preset> assignments;
        load("TAB PARAM ASSIGN INFO", assignments);
        tabAssignments_.resize(tabPresets_.size());
        // 1806c2c50 looks up the two parameter rows under the laser filter ID minus two.
        for (size_t i = 0; i < assignments.size(); ++i) {
            const auto& row = assignments[i];
            const int preset = static_cast<int>(row[0]) + 1;
            if (row[1] > 0 && preset >= 0 && static_cast<size_t>(preset) < tabAssignments_.size())
                tabAssignments_[preset][i % 2] = {static_cast<int>(row[1]), row[2], row[3]};
        }
    }
    // 1804574a4 merges ManualSpeed with the tempo map for the draw clock.
    // Judgment and DSP continue to use the VOX tempo map directly.
    std::vector<std::pair<double, double>> manual;
    for (const auto& cue : cues) {
        if (cue.name != "ManualSpeed") continue;
        const auto& parameter = cue.parameters.at(0);
        manual.emplace_back(cue.time, std::stod(parameter.starts_with('f') ? parameter.substr(1) : parameter));
    }
    for (size_t mode = 0; mode < scroll_.size(); ++mode) {
        auto& sections = scroll_[mode];
        const double fixedBpm = mode ? 100. : representativeBpm_;
        const auto rate = [&](double time) { return (fixedBpm > 0 ? fixedBpm : bpmAt(time)) * .008; };
        std::vector<double> changes{0};
        if (fixedBpm <= 0)
            for (const auto& tempo : tempos_) changes.push_back(static_cast<float>(tempo.time));
        for (const auto& entry : manual) changes.push_back(entry.first);
        std::ranges::sort(changes);
        double multiplier = 1;
        size_t next = 0;
        for (const double time : changes) {
            if (!sections.empty() && sections.back().time == time) continue;
            double position = time * rate(time);
            if (!sections.empty()) {
                const auto& previous = sections.back();
                position = previous.position + (time - previous.time) * previous.unitsPerMs;
            }
            while (next < manual.size() && manual[next].first <= time) multiplier = manual[next++].second;
            sections.push_back({time, position, rate(time) * multiplier});
        }
    }
    for (auto& preset : tabPresets_) {
        if (preset[0] != 1 && preset[0] != 2 && preset[0] != 3) preset[0] = 0;
    }
    tabHistory_.resize(tabPresets_.size());

    static constexpr const char* tableNames[] = {
        "chip", "fx_chip_special", "hold_wide", "hold_narrow", "laser_track", "laser_slam"
    };
    const auto& tables = source.at("judgment").at("tables");
    for (size_t i = 0; i < windows_.size(); ++i) {
        for (const auto& row : tables.at(tableNames[i])) {
            windows_[i].push_back({row.at("from_seconds").get<float>(), row.at("result_id").get<int>()});
        }
        if (windows_[i].empty()) throw std::runtime_error("Empty VOX judgment window");
    }

    const auto addCheck = [&](Check type, size_t object, double time, Window window) {
        checks_.push_back({type, object, time, time + windows_[window].back().seconds * 1000.0, type != Tail});
    };
    std::vector<std::array<int, 3>> holdTicks;
    const auto& events = source.at("events");
    const auto buttonTrack = [](int track) { return track == 2 ? 4 : track == 7 ? 5 : track - 3; };
    constexpr std::array reflected{3, 2, 1, 0, 5, 4};
    auto buttonMap = mirror ? reflected : std::array{0, 1, 2, 3, 4, 5};
    std::minstd_rand random(seed);
    if (randomMode == 1 || randomMode == 3) {
        std::shuffle(buttonMap.begin(), buttonMap.begin() + 4, random);
        std::shuffle(buttonMap.begin() + 4, buttonMap.end(), random);
    }
    const bool superRandom = randomMode == 4;
    std::vector<int> buttonLanes;
    if (superRandom) {
        // Keep connected long notes together. Objects which overlap in time
        // retain separate lanes, including all members of a same-tick chord.
        struct Object { int source, start, end; std::vector<size_t> events; };
        std::vector<Object> objects;
        std::array<int, 6> lastObject;
        lastObject.fill(-1);
        for (size_t i = 0; i < events.size(); ++i) {
            const auto& row = events[i];
            const int track = row.at("track"), tick = row.at("tick");
            if (track < 2 || track > 7) continue;
            const auto tail = row.find("hold_end");
            const int end = tail == row.end() ? tick : tail->at("tick").get<int>();
            const int source = buttonTrack(track);
            auto& last = lastObject[source];
            if (last < 0 || objects[last].end < tick) {
                last = static_cast<int>(objects.size());
                objects.push_back({source, tick, end, {i}});
            } else {
                objects[last].end = std::max(objects[last].end, end);
                objects[last].events.push_back(i);
            }
        }
        buttonLanes.resize(events.size());
        std::array<int, 6> busyUntil;
        busyUntil.fill(std::numeric_limits<int>::min());
        for (const auto& object : objects) {
            const int begin = object.source < 4 ? 0 : 4;
            const int end = object.source < 4 ? 4 : 6;
            std::array<int, 4> free;
            int count = 0;
            for (int lane = begin; lane < end; ++lane)
                if (busyUntil[lane] < object.start) free[count++] = lane;
            const int lane = free[std::uniform_int_distribution<int>(0, count - 1)(random)];
            busyUntil[lane] = object.end;
            for (const auto index : object.events) buttonLanes[index] = lane;
        }
    }
    std::vector<float> laserScales(events.size(), 1);
    std::vector<bool> laserMirrors(events.size(), mirror);
    struct LaserPhrase { int start, end; std::vector<size_t> events; };
    std::vector<LaserPhrase> laserPhrases;
    // FumenDataFromVoxFile::BuildTumami (180458290) selects AIRL/AIRR
    // by the phrase's range-group ID, not by the physical knob. The scale
    // is sampled at the phrase head and remains fixed through that phrase.
    for (int track : {1, 8}) {
        std::vector<size_t> phrase;
        int group = 1;
        for (size_t i = 0; i < events.size(); ++i) {
            const auto& row = events[i];
            if (row.at("track").get<int>() != track) continue;
            const auto& fields = row.at("fields");
            phrase.push_back(i);
            group = std::max(group, value(fields, 4, 1));
            if (value(fields, 1) != 2) continue;
            float scale = 1;
            const double start = events[phrase.front()].at("time_ms");
            const auto name = group == 1 ? "AIRL_ScaX" : group == 2 ? "AIRR_ScaX" : "";
            for (const auto& cue : cues) {
                if (cue.time > start) break;
                if (cue.name == name) scale = std::stof(cue.parameters.at(1));
            }
            for (const auto index : phrase) laserScales[index] = scale;
            if (superRandom) laserPhrases.push_back({events[phrase.front()].at("tick"), row.at("tick"), phrase});
            phrase.clear();
            group = 1;
        }
    }
    if (superRandom) {
        // A continuous laser is one object. Overlapping phrases must move
        // together so two curves never occupy the same knob simultaneously.
        std::ranges::sort(laserPhrases, {}, &LaserPhrase::start);
        int until = std::numeric_limits<int>::min();
        bool swap = false;
        for (const auto& phrase : laserPhrases) {
            if (phrase.start > until) swap = std::uniform_int_distribution<int>(0, 1)(random) != 0;
            until = std::max(until, phrase.end);
            for (const auto index : phrase.events) laserMirrors[index] = swap;
        }
    }
    std::array<std::optional<LaserPoint>, 2> previous;
    std::array<std::optional<double>, 2> laserEnd;
    std::array<double, 2> sectionStart{};
    for (size_t eventIndex = 0; eventIndex < events.size(); ++eventIndex) {
        const auto& row = events[eventIndex];
        const int track = row.at("track").get<int>();
        const int tick = row.at("tick").get<int>();
        const double time = row.at("time_ms").get<double>();
        const auto& fields = row.at("fields");
        const bool flip = row.value("flip", false);
        if (track == 1 || track == 8) {
            const int version = row.value("vox_version", voxVersion);
            const bool swapped = laserMirrors[eventIndex] != flip;
            const int side = (track == 1 ? 0 : 1) ^ int(swapped);
            const float range = laserScales[eventIndex];
            const auto& coordinate = fields.at(0);
            float normalized = coordinate.is_number() ? coordinate.get<float>() : std::stof(coordinate.get_ref<const std::string&>());
            // VOX 1802d2b90 uses 7-bit coordinates before v12 and floats from v12 onward.
            if (version < 12) normalized = normalized == 63 || normalized == 64 ? .5f : normalized / 127.f;
            const float position = (normalized - .5f) * range + .5f;
            const int type = value(fields, 1);
            // A section boundary inside the notice window belongs to the same phrase.
            const bool startsPhrase = type == 1 && !previous[side];
            if (startsPhrase) sectionStart[side] = time;
            const bool phraseHead = startsPhrase && (!laserEnd[side] || time - *laserEnd[side] >= laserNoticeLeadMs);
            // VOX 1802d50d0/1802d5186 parse the explicit tick interval into offset 0x3c.
            LaserPoint point{time, swapped ? 1 - position : position, tick, range, value(fields, 3), phraseHead,
                value(fields, version >= 13 ? 9 : 8), startsPhrase, sectionStart[side]};
            if (phraseHead) laserStarts.emplace_back(side, time);
            if (type != 1 && previous[side]) {
                const auto start = *previous[side];
                // BuildTumami 180458290 folds small legacy coordinate differences.
                // A coincident tail marker must keep the preceding endpoint.
                if (version < 12 && start.tick == tick && std::abs(point.position - start.position) <= .020685039f * range)
                    point.position = start.position;
                const size_t id = lasers.size();
                const StageLaser laser{side, start, point, time};
                lasers.push_back(laser);
                knobs_[side].lasers.push_back(id);
                if (laser.slam()) {
                    addCheck(Slam, id, time, LaserSlam);
                }
            }
            if (type == 2) laserEnd[side] = time;
            previous[side] = type == 2 ? std::nullopt : std::optional(point);
            continue;
        }
        if (track < 2 || track > 7) throw std::runtime_error("Invalid VOX button track");
        const int lane = superRandom ? buttonLanes[eventIndex] : buttonMap[buttonTrack(track)];
        const int button = flip ? reflected[lane] : lane;
        const auto tail = row.find("hold_end");
        const bool hold = tail != row.end();
        const double end = hold ? tail->at("time_ms").get<double>() : time;
        const int effect = button >= 4 ? value(fields, 1) : 0;
        const size_t id = notes.size();
        StageNote note{button, time, end, effect, hold ? 0 : effect, hold};
        if (hold && effect >= 2 && static_cast<size_t>(effect - 2) < buttonPresets_.size() / 2) {
            const auto slot = static_cast<size_t>(effect - 2) * 2;
            const double beatFrames = stageSampleRate * 60 / bpmAt(time);
            for (size_t row = 0; row < note.fx.size(); ++row) {
                const auto& p = buttonPresets_[slot + row];
                auto& timing = note.fx[row];
                const int type = static_cast<int>(p[0]);
                double beats = 1;
                switch (type) {
                    case 1: case 8: {
                        const int divisions = std::clamp(static_cast<int>(p[1]), 1, 32);
                        const double periodBeats = p[3];
                        const int period = static_cast<int>(std::clamp(periodBeats * beatFrames, .1 * stageSampleRate, 8. * stageSampleRate));
                        timing.cycle = period / divisions;
                        // 1806bd2f0 aligns Retrigger to the active tempo/meter grid.
                        // RetriggerEx instead takes a lookback in beats (1806c03b0).
                        if (type == 1) {
                            const auto meter = std::prev(std::upper_bound(meterStarts.begin(), meterStarts.end(), tick));
                            const auto& tempo = tempoAt(time);
                            const auto origin = std::max(tempo.time, timeAt(*meter));
                            const int beatsPerMeasure = meterNumerators[meter - meterStarts.begin()];
                            const auto inMeasure = (frameAt(time) - frameAt(origin))
                                % std::max<int64_t>(1, static_cast<int64_t>(beatFrames * beatsPerMeasure));
                            const int lead = static_cast<int>(inMeasure % std::max<int64_t>(1, std::llround(periodBeats * beatFrames)));
                            if (lead <= period - 512. * stageSampleRate / 44100) timing.lead = lead;
                        } else {
                            timing.lead = static_cast<int>(beatFrames * p[7]);
                        }
                        break;
                    }
                    case 2: beats = p[3]; break;
                    case 3: {
                        // 1806c0d10 derives the LFO rate from the meter, BPM and VOX multiplier.
                        const auto meter = std::prev(std::upper_bound(meterStarts.begin(), meterStarts.end(), tick));
                        const int beatsPerMeasure = meterNumerators[meter - meterStarts.begin()];
                        beats = 2 * beatsPerMeasure / std::max(.01f, p[3]);
                        break;
                    }
                    case 5: beats = p[2]; break;
                    case 6: beats = 1 / p[6]; break;
                }
                if (type != 1 && type != 8) {
                    timing.cycle = std::max(1, static_cast<int>(beats * beatFrames));
                }
                timing.mix = std::clamp(p[type == 1 || type == 8 ? 2 : type == 6 ? 3 : 1], 0.f, 100.f) * .01f;
            }
            const int second = static_cast<int>(buttonPresets_[slot + 1][0]);
            // These effects read earlier samples. Row two reads row one's output.
            note.storeIntermediate = buttonPresets_[slot][0] != 0 &&
                (second == 1 || second == 3 || second == 4 || second == 7 || second == 8 || second == 10);
            if (note.storeIntermediate) {
                auto& pcm = intermediatePcm_[button - 4].frames;
                const auto frames = static_cast<size_t>(frameAt(end) - frameAt(time));
                if (frames > pcm.size()) pcm.resize(frames);
            }
        } else if (hold) {
            note.preset = 0;
        }
        notes.push_back(note);
        holdTicks.push_back({tick, hold ? tail->at("tick").get<int>() : tick, value(fields, 2)});
        if (hold) {
            buttons_[button].holds.push_back(id);
        } else {
            buttons_[button].chips.push_back(id);
            ++totalChips_;
        }
    }
    // 1802d74a2/1802d75f3: connected FX segments share a hold head.
    // Remove up to two trailing grid points, leaving at least four interior
    // points. The tail changes input/FX state but is not a scoring note.
    for (const auto& button : buttons_) {
        std::vector<std::pair<size_t, double>> interior;
        size_t group = 0;
        for (size_t i = 0; i < button.holds.size(); ++i) {
            const auto id = button.holds[i];
            auto& note = notes[id];
            const auto& ticks = holdTicks[id];
            const bool continues = i && holdTicks[button.holds[i - 1]][1] == ticks[0];
            if (!continues) {
                group = i;
                addCheck(Head, id, note.start, HoldWide);
                checks_.back().opens = note.start + windows_[HoldWide].front().seconds * 1000.0;
            }
            for (double time : checkTicks(ticks[0] + !continues, ticks[1], ticks[2])) interior.emplace_back(id, time);
            addCheck(Tail, id, note.end, HoldNarrow);
            const bool follows = i + 1 < button.holds.size() && holdTicks[button.holds[i + 1]][0] == ticks[1];
            if (!follows) {
                const size_t remove = std::min<size_t>(2, interior.size() > 4 ? interior.size() - 4 : 0);
                interior.resize(interior.size() - remove);
                // 180474ced–180474fa2: type 2 can be hit as soon as the window
                // opens. Type 3 measures the interval since the preceding point.
                const double head = notes[button.holds[group]].start;
                const double wideEarly = windows_[HoldWide].front().seconds * 1000.0;
                const double headDeadline = head + windows_[HoldWide].back().seconds * 1000.0;
                const double narrowEarly = windows_[HoldNarrow].front().seconds * 1000.0;
                double previous = head, deadline = headDeadline;
                for (const auto& [object, time] : interior) {
                    addCheck(Hold, object, time, HoldNarrow);
                    auto& point = checks_.back();
                    point.opens = time + narrowEarly;
                    if (point.deadline < headDeadline) {
                        point.deadline = headDeadline;
                    } else if (previous < point.opens && headDeadline < time + wideEarly) {
                        point.type = HoldSpan;
                        point.opens = previous;
                        point.deadline = time;
                    }
                    previous = time;
                    deadline = point.deadline;
                }
                for (size_t segment = group; segment <= i; ++segment) {
                    auto& part = notes[button.holds[segment]];
                    part.holdOpens = head + wideEarly;
                    part.holdDeadline = deadline;
                }
                interior.clear();
            }
        }
    }
    // 1802db4c0/1802db530 remove regular ticks within 50 ms of the
    // adjacent slam, while keeping the slam's own checkpoint.
    for (const auto& knob : knobs_) {
        double phraseDeadline = 0;
        double directionEventAt = 0;
        double previousSlope = 0;
        int previousDirection = 0;
        for (size_t i = 0; i < knob.lasers.size(); ++i) {
            const auto id = knob.lasers[i];
            auto& laser = lasers[id];
            if (laser.start.startsPhrase) phraseDeadline = laser.start.time;
            const int direction = laser.direction();
            const double duration = laser.end.time - laser.start.time;
            const double slope = duration > 0 ? (laser.end.position - laser.start.position) * 1000.0 / (duration * laser.range()) : 0;
            // 18047b3a8/18047b550: a long run gets a direction event before
            // its turn. The event retains the outgoing direction and forces contact to stay on the curve.
            if (!laser.start.startsPhrase && !laser.slam() && previousDirection && direction != previousDirection &&
                laser.start.time - directionEventAt > 100) {
                const double assistAt = laser.start.time - (direction ? contactGraceMs : 20);
                for (size_t j = i; j > 0; --j) {
                    auto& outgoing = lasers[knob.lasers[j - 1]];
                    if (outgoing.end.time < assistAt) break;
                    outgoing.turnAssistAt = assistAt;
                }
            }
            if (laser.start.startsPhrase || laser.slam() || direction != previousDirection || std::abs(slope - previousSlope) > .7)
                directionEventAt = laser.start.time;
            previousDirection = laser.slam() ? 0 : direction;
            previousSlope = slope;
            if (laser.slam()) {
                phraseDeadline = std::max(phraseDeadline, laser.start.time + windows_[LaserSlam].back().seconds * 1000.0);
            } else {
                const auto* before = i ? &lasers[knob.lasers[i - 1]] : nullptr;
                const auto* after = i + 1 < knob.lasers.size() ? &lasers[knob.lasers[i + 1]] : nullptr;
                for (double time : checkTicks(laser.start.tick, laser.end.tick, laser.start.tickStep)) {
                    if (before && before->slam() && time < before->end.time + 50) continue;
                    if (after && after->slam() && time > after->start.time - 50) continue;
                    addCheck(Track, id, time, LaserTrack);
                    phraseDeadline = std::max(phraseDeadline, checks_.back().deadline);
                }
            }
            // 1804256c0: retirement covers the authored tail and the last judgment window.
            laser.cursorEnd = std::max(laser.end.time, phraseDeadline);
        }
    }
    std::stable_sort(checks_.begin(), checks_.end(), [autoPlay](const Checkpoint& a, const Checkpoint& b) {
        return autoPlay ? a.time < b.time : a.deadline < b.deadline;
    });

    int sustained = 0, slams = 0;
    for (size_t i = 0; i < checks_.size(); ++i) {
        const auto& check = checks_[i];
        sustained += check.scores;
        if (!autoPlay && (check.type == Head || check.type == Hold))
            buttons_[notes[check.object].button].holdWindows.push_back(i);
        if (check.type == Slam) {
            knobs_[lasers[check.object].side].slams.push_back(i);
            slams += check.scores;
        }
        if (check.type == Track) knobs_[lasers[check.object].side].tracks.push_back(i);
    }
    stats_.total = totalChips_ + sustained;
    stats_.maxEx = 5 * totalChips_ + 2 * sustained;
    if (const auto sections = source.find("score_sections"); sections != source.end()) {
        for (const auto& start : *sections) scoreSections_.push_back({start.get<double>(), {}, {}});
        forScorePoints(notes, checks_, [&](double time, bool chip) { scoreSection(time).points.push_back({time, chip}); });
        for (auto& section : scoreSections_) {
            std::ranges::stable_sort(section.points, {}, &StageScoreSection::Point::time);
            section.hits.reserve(section.points.size());
        }
    }
    // 1804a7ad0 / 1804a9120: PERMISSIVE distributes 110 gauge points
    // across short buttons and slams (weight 1) and sustained checks (0.25).
    gaugeGain_ = permissive_ ? 440.f / std::max(1, (totalChips_ + slams) * 4 + sustained - slams)
                             : 2.1 / std::max(1, totalChips_ * 4 + sustained);
    ultraGain_ = 900.f / std::max(1, (totalChips_ + slams) * 4 + sustained - slams);
    // 180446714 applies the authored total multiplier on positive gauge changes.
    gaugeGain_ *= gaugeMultiplier;
    ultraGain_ *= gaugeMultiplier;
}

void StageChart::replaceFuture(StageChart&& prepared, size_t nextTurn) {
    // During the empty bridge the completed notes and checkpoints form a
    // shared prefix. Carry their live flags over without judging them again.
    size_t noteCount = 0;
    for (const auto& button : buttons_) noteCount += button.nextChip + button.nextHold;
    const size_t laserCount = knobs_[0].nextLaser + knobs_[1].nextLaser;
    std::copy_n(notes.begin(), noteCount, prepared.notes.begin());
    std::copy_n(lasers.begin(), laserCount, prepared.lasers.begin());
    std::copy_n(checks_.begin(), nextCheck_, prepared.checks_.begin());
    autoFeedback_.samples.clear();
    autoFeedback_.slams.clear();
    notes.swap(prepared.notes);
    lasers.swap(prepared.lasers);
    checks_.swap(prepared.checks_);
    for (size_t i = nextTurn; i < scoreSections_.size(); ++i)
        std::swap(scoreSections_[i], prepared.scoreSections_[i]);

    // Retain physical button state and the confirmed knob clock. Resume each
    // sorted lane at its first unplayed object, including unused input windows.
    const auto resume = [](const auto& ids, size_t first) {
        return size_t(std::ranges::lower_bound(ids, first) - ids.begin());
    };
    for (size_t i = 0; i < buttons_.size(); ++i) {
        auto& button = buttons_[i];
        button.chips.swap(prepared.buttons_[i].chips);
        button.holds.swap(prepared.buttons_[i].holds);
        button.holdWindows.swap(prepared.buttons_[i].holdWindows);
        button.nextChip = resume(button.chips, noteCount);
        button.nextHold = resume(button.holds, noteCount);
        button.nextWindow = resume(button.holdWindows, nextCheck_);
    }
    for (size_t i = 0; i < knobs_.size(); ++i) {
        auto& knob = knobs_[i];
        knob.lasers.swap(prepared.knobs_[i].lasers);
        knob.tracks.swap(prepared.knobs_[i].tracks);
        knob.slams.swap(prepared.knobs_[i].slams);
        knob.nextLaser = knob.display.nextLaser = resume(knob.lasers, laserCount);
        knob.nextTrack = resume(knob.tracks, nextCheck_);
        knob.nextSlam = resume(knob.slams, nextCheck_);
    }

    endMs = prepared.endMs;
    tempos_.swap(prepared.tempos_);
    scroll_.swap(prepared.scroll_);
    tiltCurves_.swap(prepared.tiltCurves_);
    barLines.swap(prepared.barLines);
    laserStarts.swap(prepared.laserStarts);
    cues.swap(prepared.cues);
    // Preset banks and tick resolution are shared across the match. The
    // longest serial FX buffer on each physical button can change on MIRROR.
    intermediatePcm_.swap(prepared.intermediatePcm_);
    stats_.total = prepared.stats_.total;
    stats_.maxEx = prepared.stats_.maxEx;
    totalChips_ = prepared.totalChips_;
    gaugeGain_ = prepared.gaugeGain_;
    ultraGain_ = prepared.ultraGain_;
}

double StageChart::timeAt(double tick) const {
    const auto next = std::upper_bound(tempos_.begin(), tempos_.end(), tick,
        [](double target, const Tempo& tempo) { return target < tempo.tick; });
    const auto& tempo = next == tempos_.begin() ? tempos_.front() : *std::prev(next);
    return static_cast<float>(tempo.time + static_cast<double>(tick - tempo.tick) / ticksPerQuarter_ * (60000 / tempo.bpm));
}

const StageChart::Tempo& StageChart::tempoAt(double time) const {
    const auto next = std::upper_bound(tempos_.begin(), tempos_.end(), time,
        [](double target, const Tempo& tempo) { return target < static_cast<float>(tempo.time); });
    return next == tempos_.begin() ? tempos_.front() : *std::prev(next);
}

double StageChart::tickAt(double time) const {
    const auto& tempo = tempoAt(time);
    return tempo.tick + (time - tempo.time) * tempo.bpm * ticksPerQuarter_ / 60000;
}

double StageChart::bpmAt(double time) const { return tempoAt(time).bpm; }

double StageChart::scrollBpm(bool constantSpeed) const {
    return constantSpeed ? 100 : representativeBpm_ > 0 ? representativeBpm_ : bpmAt(0);
}

// DrawTimer::SetFumen (18014e390) integrates 8 * BPM units per second.
double StageChart::scrollPosition(double time, bool constantSpeed) const {
    const auto& sections = scroll_[constantSpeed];
    const auto next = std::ranges::upper_bound(sections, time, {}, &ScrollSection::time);
    const auto& section = next == sections.begin() ? sections.front() : *std::prev(next);
    return section.position + (time - section.time) * section.unitsPerMs;
}

double StageChart::scrollTime(double position, bool constantSpeed) const {
    const auto& sections = scroll_[constantSpeed];
    const auto next = std::ranges::upper_bound(sections, position, {}, &ScrollSection::position);
    const auto& section = next == sections.begin() ? sections.front() : *std::prev(next);
    if (section.unitsPerMs > 0) return section.time + (position - section.position) / section.unitsPerMs;
    return position < section.position ? section.time : std::numeric_limits<double>::infinity();
}

} // namespace sdvx
