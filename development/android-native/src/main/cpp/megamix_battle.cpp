#include "megamix_battle.h"

#include "stage_chart.h"
#include "stage_vox.h"

#include <nlohmann/json.hpp>
#include <numeric>
#include <stdexcept>

namespace sdvx {
namespace {

using Json = nlohmann::json;
constexpr int fullScore = 10'000'000;

// 18012e420 and 180306a50 draw a 32-bit MT value, reject the incomplete
// final group, then take the remainder. A singleton consumes no random bits.
unsigned draw(std::mt19937& generator, unsigned count) {
    if (count == 1) return 0;
    constexpr uint64_t span = 1ULL << 32;
    const uint64_t limit = span - span % count;
    unsigned n;
    do n = generator();
    while (n >= limit);
    return n % count;
}

constexpr auto fxRows = "FXBUTTON EFFECT INFO";
constexpr auto tabRows = "TAB EFFECT INFO";
constexpr auto tabParameters = "TAB PARAM ASSIGN INFO";

std::string chartPath(const Selection& song) {
    return song.chart.starts_with("music/") ? song.chart : song.asset(song.chart);
}

struct ChartSource {
    struct Event {
        int tick, first, last; // A laser belongs to its whole run.
        Json data;
        enum { None, Head, Tail } cutSlam = None;
    };
    int quarter;
    Json meters, tempos, cues;
    std::vector<Event> events;
};

ChartSource loadSource(const Selection& song, const std::string& path, const Json& judgment, Json& banks) {
    auto vox = parseVox(song.externalChart ? readExternalAsset(path) : readAsset(path), judgment, song.maxExscore);
    ChartSource chart;
    chart.quarter = vox.at("ticks_per_quarter");
    chart.meters = std::move(vox.at("meter_map"));
    chart.tempos = std::move(vox.at("tempo_map"));
    chart.cues = std::move(vox.at("controllers"));
    // StageChart reads an FX pair for a hold and a single TAB row for a
    // laser. Chip sample IDs and filter 0 are global and stay unchanged.
    auto& source = vox.at("other_vox_sections");
    const int version = std::stoi(source.at("FORMAT VERSION").at(0).get<std::string>());
    const int fxBase = int(banks[fxRows].size() / 2), tabBase = int(banks[tabRows].size());
    for (auto& row : source[fxRows]) banks[fxRows].push_back(std::move(row));
    if (banks[fxRows].size() % 2) banks[fxRows].push_back("0");
    for (auto& row : source[tabRows]) banks[tabRows].push_back(std::move(row));
    const int fxCount = int(banks[fxRows].size() / 2) - fxBase;
    const int tabCount = int(banks[tabRows].size()) - tabBase;
    for (const auto& row : source[tabParameters]) {
        const auto& text = row.get_ref<const std::string&>();
        const int index = std::stoi(text);
        // Source tables include unused padding pairs. Never let a padded
        // assignment refer to a preset from the following song.
        if (index + 1 >= tabCount) continue;
        banks[tabParameters].push_back(std::to_string(index + tabBase) + text.substr(text.find(',')));
    }

    // Index complete runs once so a reordered deck only copies events inside
    // the requested bars. The same chart can supply INTRO, Main and Sub.
    chart.events.reserve(vox.at("events").size());
    std::array<std::vector<Json*>, 2> runs;
    for (auto& event : vox.at("events")) {
        const int track = event.at("track"), tick = event.at("tick");
        event.erase("position");
        auto& fields = event.at("fields");
        if (track == 1 || track == 8) {
            auto& run = runs[track == 8];
            const auto& type = fields.at(1).get_ref<const std::string&>();
            if (type == "1") run.clear();
            run.push_back(&event);
            if (type != "2") continue;
            const int first = run.front()->at("tick");
            for (auto* point : run) {
                auto& filter = point->at("fields").at(3);
                const int id = std::stoi(filter.get_ref<const std::string&>());
                if (id > 0) filter = id <= tabCount ? std::to_string(id + tabBase) : "-1";
                (*point)["vox_version"] = version;
                chart.events.push_back({point->at("tick"), first, tick, std::move(*point)});
            }
            // NOT YOUR IDOL MXM 031,01,00 ends an earlier laser with two
            // endpoints exactly on the new cut. Keep that slam on its own.
            if (first < tick && run.size() >= 2 && chart.events[chart.events.size() - 2].tick == tick) {
                chart.events[chart.events.size() - 2].cutSlam = ChartSource::Event::Head;
                chart.events.back().cutSlam = ChartSource::Event::Tail;
            }
            run.clear();
        } else {
            if (event.contains("hold_end") && (track == 2 || track == 7)) {
                const int id = std::stoi(fields.at(1).get_ref<const std::string&>());
                if (id >= 2) fields[1] = id < fxCount + 2 ? std::to_string(id + fxBase) : "0";
            }
            chart.events.push_back({tick, tick, tick, std::move(event)});
        }
    }
    std::ranges::stable_sort(chart.events, {}, &ChartSource::Event::tick);
    return chart;
}

struct Route {
    int from, until, end;
};

Route cutRoute(const ChartSource& source, const MegamixRound& round, const std::string& folder) {
    Route route;
    const auto tickAtBar = [&](double bar) {
        const auto meter = std::find_if(source.meters.rbegin(), source.meters.rend(),
                                        [bar](const Json& row) { return row.at("bar").get<int>() <= bar; });
        if (meter == source.meters.rend()) throw std::runtime_error("Invalid MEGAMIX start bar: " + folder);
        const double beats = (bar - meter->at("bar").get<int>()) * meter->at("numerator").get<int>();
        return meter->at("tick").get<int>() +
               int(std::lround(beats * 4 * source.quarter / meter->at("denominator").get<int>()));
    };
    // An older multi-phrase card spans consecutive bars of the same source.
    // Keep runs intact across its internal boundaries. Only its final negative
    // post margin removes judgment points, without shortening the music.
    const auto& last = round.segments.back();
    route.from = tickAtBar(round.segments.front().startBar);
    route.end = route.until = tickAtBar(last.endBar);
    if (last.noteEndMs < last.endMs) {
        const double cutoff = last.sourceEndMs + last.noteEndMs - last.endMs;
        const auto tempo = std::find_if(source.tempos.rbegin(), source.tempos.rend(), [cutoff](const Json& row) {
            return row.at("time_ms").get<double>() <= cutoff;
        });
        if (tempo == source.tempos.rend()) throw std::runtime_error("Invalid MEGAMIX post margin: " + folder);
        route.until =
            tempo->at("tick").get<int>() + int(std::lround((cutoff - tempo->at("time_ms").get<double>()) *
                                                           source.quarter * tempo->at("bpm").get<double>() / 60000));
    }

    return route;
}

} // namespace

struct MegamixCharts::Data {
    int quarter = 4;
    Json header;
    std::unordered_map<std::string, ChartSource> sources;
};

MegamixCharts::MegamixCharts(const MegamixSet& set) {
    auto data = std::make_shared<Data>();
    const Json judgment = Json::parse(readAsset("songs/judgment.json"));
    Json banks = {{fxRows, Json::array()}, {tabRows, Json::array()}, {tabParameters, Json::array()}};
    // Keep preset indices and the tick resolution fixed across all choices.
    for (const auto& pick : set.picks) {
        const auto path = chartPath(pick.selection);
        if (data->sources.contains(path)) continue;
        auto source = loadSource(pick.selection, path, judgment, banks);
        data->quarter = std::lcm(data->quarter, source.quarter);
        data->sources.emplace(path, std::move(source));
    }
    data->header = {{"ticks_per_quarter", data->quarter},
                    {"judgment", judgment.at("judgment")},
                    {"offsets", judgment.at("offsets")},
                    {"max_exscore", 0}};
    data->header["other_vox_sections"] = std::move(banks);
    data_ = std::move(data);
}

Json MegamixCharts::prepare(const MegamixSet& set, const MegamixTimeline& timeline, uint16_t mirrorMask) const {
    const int quarter = data_->quarter;
    Json chart = data_->header;
    auto& tempos = chart["tempo_map"];
    auto& meters = chart["meter_map"];
    auto& events = chart["events"];
    auto& cues = chart["controllers"];
    int at = 0;
    for (size_t i = 0; i < set.picks.size(); ++i) {
        const auto& song = set.picks[i].selection;
        const auto& source = data_->sources.at(chartPath(song));
        const auto& round = timeline.rounds[i];
        const auto route = cutRoute(source, round, song.folder);
        const bool flip = (mirrorMask & (1u << i)) != 0;
        const auto& first = round.segments.front();
        const auto& last = round.segments.back();
        // StageChart's checkpoint clock is single precision, like VOX.
        chart["score_sections"].push_back(i ? float(round.startMs) : 0.f);
        const int scale = quarter / source.quarter;
        const int begin = i ? route.from : 0;
        const auto tick = [&](int local) { return at + (local - begin) * scale; };
        const auto time = [&](const Json& row) {
            return float(row.at("tick") == route.from
                             ? round.startMs
                             : row.at("time_ms").get<double>() + round.startMs - first.sourceStartMs);
        };
        // Carry the active meter and tempo into the cut, including the
        // authored lead-in before INTRO. Segment boundaries always lie on bars.
        for (const auto* map : {&source.meters, &source.tempos}) {
            auto row =
                std::find_if(map->rbegin(), map->rend(), [begin](const Json& e) { return e.at("tick") <= begin; });
            if (row == map->rend()) throw std::runtime_error("Missing MEGAMIX start tempo or meter");
            for (auto it = std::prev(row.base()); it != map->end() && it->at("tick") < route.end; ++it) {
                const int t = std::max(begin, it->at("tick").get<int>());
                if (map == &source.meters) {
                    meters.push_back({{"tick", tick(t)},
                                      {"numerator", it->at("numerator")},
                                      {"denominator", it->at("denominator")}});
                } else {
                    const double ms = it->at("tick") <= begin
                                          ? (i ? round.startMs : 0.)
                                          : it->at("time_ms").get<double>() + round.startMs - first.sourceStartMs;
                    tempos.push_back({{"tick", tick(t)}, {"time_ms", ms}, {"bpm", it->at("bpm")}});
                }
            }
        }

        auto event = std::ranges::lower_bound(source.events, route.from, {}, &ChartSource::Event::tick);
        for (; event != source.events.end() && event->tick < route.until; ++event) {
            if (event->last >= route.until) continue;
            const bool cut = event->first < route.from;
            if (cut && (event->tick != route.from || !event->cutSlam)) continue;
            auto row = event->data;
            if (flip) row["flip"] = true;
            const int t = tick(event->tick);
            row["time_ms"] = time(row);
            row["tick"] = t;
            auto& fields = row.at("fields");
            if (cut && event->cutSlam == ChartSource::Event::Head) fields[1] = "1";
            if (auto tail = row.find("hold_end"); tail != row.end()) {
                const bool clipped = tail->at("tick") > route.until;
                const int end = tick(clipped ? route.until : tail->at("tick").get<int>());
                (*tail)["time_ms"] = clipped ? float(last.noteEndMs) : time(*tail);
                (*tail)["tick"] = end;
                fields.at(0) = std::to_string(end - t);
            }
            if (scale != 1) {
                const bool laser = row.at("track") == 1 || row.at("track") == 8;
                const size_t step = laser ? (row.at("vox_version") >= 13 ? 9 : 8) : 2;
                if (fields.size() > step)
                    fields[step] = std::to_string(std::stoi(fields[step].get_ref<const std::string&>()) * scale);
            }
            events.push_back(std::move(row));
        }
        bool manual = false, hidden = false;
        for (const auto& original : source.cues) {
            const int start = original.at("tick");
            if (start >= route.until) break;
            const auto& name = original.at("name");
            if (start < route.from && name != "AIRL_ScaX" && name != "AIRR_ScaX" && name != "BAROFF" &&
                name != "ManualSpeed")
                continue;
            const auto& params = original.at("parameters");
            if (name == "SetFrameLabel" || (name == "SpecialN" && !params.empty() &&
                                            (params[0] == "EXBG" || params[0] == "EXBGTEX" || params[0] == "LIVE2D")))
                continue;
            auto cue = original;
            const int t = std::max(start, route.from);
            if (start < route.from) {
                cue["tick"] = t;
                cue["duration_ticks"] = 0;
            }
            // The stage still applies the global option. Invert only authored
            // side/angle cues here, leaving AIR range-group IDs untouched.
            if (flip && name == "AIRL_RotX") cue["name"] = "AIRR_RotX";
            if (flip && name == "AIRR_RotX") cue["name"] = "AIRL_RotX";
            if (flip && (name == "Tilt" || name == "BIL_RotZ")) {
                for (size_t j = 0; j < 2; ++j) {
                    auto& value = cue["parameters"].at(j).get_ref<std::string&>();
                    const size_t pos = value.starts_with('d') || value.starts_with('f') ? 1 : 0;
                    if (value[pos] == '-')
                        value.erase(pos, 1);
                    else if (value[pos] == '+')
                        value[pos] = '-';
                    else
                        value.insert(pos, 1, '-');
                }
            }
            if (name == "ManualSpeed") manual = true;
            if (name == "BAROFF") hidden = cue.at("parameters").at(0) == "ON";
            cue["time_ms"] = time(cue);
            cue["tick"] = tick(t);
            cue["duration_ticks"] = scale * std::min(route.until - t, cue.at("duration_ticks").get<int>());
            cues.push_back(std::move(cue));
        }
        at = tick(route.end);
        if (i == timeline.bridges.size()) break;
        const auto& bridge = timeline.bridges[i];
        if (manual)
            cues.push_back({{"name", "ManualSpeed"},
                            {"tick", at},
                            {"time_ms", round.endMs},
                            {"duration_ticks", 0},
                            {"parameters", {"1"}}});
        if (hidden)
            cues.push_back({{"name", "BAROFF"},
                            {"tick", at},
                            {"time_ms", round.endMs},
                            {"duration_ticks", 0},
                            {"parameters", {"OFF"}}});
        meters.push_back({{"tick", at}, {"numerator", 4}, {"denominator", 4}});
        for (size_t j = 0; j < bridge.bpms.size(); ++j) {
            if (!j || bridge.bpms[j] != bridge.bpms[j - 1])
                tempos.push_back({{"tick", at}, {"time_ms", bridge.timesMs[j]}, {"bpm", bridge.bpms[j]}});
            at += quarter / 4;
        }
    }
    chart["bpm"] = tempos.front().at("bpm");
    chart["chart_end"] = {{"tick", at}, {"time_ms", timeline.durationMs}};
    return chart;
}

std::vector<MegamixCandidate> megamixCpuDeck(std::span<const MegamixCandidate> candidates, int maxPlayerLevel,
                                             uint32_t seed) {
    // 1800fb270: one eligible chart per song, checking slot 6 through 1.
    // A CPU pick may overlap the player's deck. The original five-card draw
    // assumes a full catalog. Pass a short pool back to the caller unchanged.
    const int highest = std::max(6, maxPlayerLevel / 10);
    std::vector<MegamixCandidate> deck;
    std::unordered_map<int, size_t> indices;
    for (const auto& candidate : candidates) {
        const int level = candidate.level / 10;
        if (level < highest - 2 || level > highest) continue;
        const auto [it, inserted] = indices.emplace(candidate.song, deck.size());
        if (inserted)
            deck.push_back(candidate);
        else if (candidate.slot > deck[it->second].slot)
            deck[it->second] = candidate;
    }
    std::mt19937 generator(seed);
    for (size_t i = 1; i < deck.size(); ++i) std::swap(deck[i], deck[draw(generator, unsigned(i + 1))]);
    if (deck.size() > 5) deck.resize(5);
    return deck;
}

bool megamixPlayerFirst(uint32_t seed) {
    // The offline shuffle starts with [local ID 0, CPU ID 1].
    std::mt19937 generator(seed);
    return draw(generator, 2) == 1;
}

MegamixBattle::MegamixBattle(const MegamixSet& set, const MegamixTimeline& timeline, const StageChart& chart)
    : playerFirst_(set.playerFirst), gauge_(playerFirst_ ? 0.f : 10'000.f), random_(set.seed) {
    loadRounds(timeline, chart, 0);
    begin();
}

void MegamixBattle::loadRounds(const MegamixTimeline& timeline, const StageChart& chart, size_t from) {
    const auto sections = chart.scoreSections();
    if (sections.size() != rounds_.size()) throw std::runtime_error("Invalid MEGAMIX section count");
    for (size_t i = from; i < sections.size(); ++i) {
        const auto& points = sections[i].points;
        if (points.empty()) throw std::runtime_error("No MEGAMIX judgments in turn " + std::to_string(i + 1));
        const int chips = int(std::ranges::count(points, true, &StageScoreSection::Point::chip));
        const auto& round = timeline.rounds[i];
        rounds_[i] = {round.startMs, round.endMs, chips, int(points.size()) - chips};
    }
}

void MegamixBattle::replaceFuture(const MegamixTimeline& timeline, const StageChart& chart, int choice) {
    const int next = turn_ + 1;
    loadRounds(timeline, chart, next);
    // 18040b35b removes the card from its owner's queue. Only that side's
    // alternating slots move. Keep the CPU generator, history and gear intact.
    auto& order = result_.order;
    const int selected = next + 2 * choice;
    const int card = order[selected];
    for (int i = selected; i > next; i -= 2) order[i] = order[i - 2];
    order[next] = card;
}

int MegamixBattle::level() const {
    return (gauge_ >= 10'000) + (gauge_ >= 25'000) + (gauge_ >= 40'000);
}

void MegamixBattle::charge(int amount) {
    gauge_ = std::min(40'000.f, gauge_ + float(amount) * multiplier_);
}

void MegamixBattle::begin() {
    const int turn = turn_ + 1;
    auto& row = result_.rounds[turn_];
    row.gear = (requested_ || turn == 12) ? level() : 0;
    requested_ = false;
    constexpr int costs[] = {0, 10'000, 25'000, 40'000};
    gauge_ -= float(costs[row.gear]);
    if (turn == 12 && row.gear) gauge_ = multiplier_ = 0;

    // 18040a5a3: with CPU ID 1, the scheduled Lv2 activations fall on
    // its second and fourth songs, plus OUTRO.
    const int phase = turn - 2 - int(!playerFirst_);
    row.cpuGear = (turn == 12 || (turn > 2 && phase % 4 == 3)) ? 2 : 0;

    int weighted = 0, weights = 0;
    for (int i = 0; i < historySize_; ++i) {
        weighted += history_[i] * (4 - i);
        weights += 4 - i;
    }
    const int target = weighted / weights;
    const auto& round = rounds_[turn_];
    chipsLeft_ = round.chips;
    sustainedLeft_ = round.sustained;
    const int total = round.chips + round.sustained;

    // 180359422. Only a chip can carry an odd half-hit (NEAR).
    const int halves = int((target + 1LL) * 2 * total / fullScore);
    int chipHalves = int(1LL * halves * round.chips / total);
    if (round.chips && ((chipHalves ^ halves) & 1)) ++chipHalves;
    longHits_ = (halves - chipHalves) / 2;
    const int hits = chipHalves / 2, odd = chipHalves % 2;
    const int pairs = std::min(hits, round.chips - odd - hits);

    // 180358f94 copies the assignment stream before the per-round split.
    assignments_ = random_;
    const int split = pairs / 2 + int(draw(random_, unsigned(pairs - pairs / 2 + 1)));
    const float percent = !row.cpuGear ? 70.f : turn == 12 ? 75.f : 80.f;
    const int critical = hits - split;
    const int sCritical = int(float(critical) * percent * .01f);
    chipPool_ = {sCritical, critical - sCritical, odd + 2 * split, round.chips - odd - hits - split};
    cpuIndex_ = playerIndex_ = 0;
    cpu_ = player_ = {};
    if (row.gear || row.cpuGear) cpu_.pace = player_.pace = 3;
}

void MegamixBattle::Points::add(bool chip, int judgment) {
    if (judgment < 2 || judgment > 8) {
        pace = 0;
        return;
    }
    const bool near = judgment == 2 || judgment == 8;
    if (near)
        pace = std::min(pace, 1);
    else if (chip && judgment != 4 && judgment != 6)
        pace = std::min(pace, 2);
    halfHits += near ? 1 : 2;
    if (!chip || near)
        ex += 2;
    else
        ex += judgment == 4 || judgment == 6 ? 5 : 4;
}

void MegamixBattle::update(const StageChart& chart, double clockMs) {
    for (;;) {
        const auto& round = rounds_[turn_];
        auto& row = result_.rounds[turn_];
        if (row.done) {
            if (complete() || clockMs < rounds_[turn_ + 1].startMs) return;
            ++turn_;
            begin();
            continue;
        }
        const auto& section = chart.scoreSections()[turn_];
        while (playerIndex_ < section.hits.size()) {
            const auto hit = section.hits[playerIndex_++];
            player_.add(hit.chip, hit.judgment);
            if (hit.judgment >= 2 && hit.judgment <= 8) charge(hit.judgment >= 4 && hit.judgment <= 6 ? 10 : 8);
        }
        // 180359e33 requires the clock to pass the authored point. 18035a080
        // then draws without replacement from the corresponding judgment pool.
        while (cpuIndex_ < section.points.size() && section.points[cpuIndex_].time < clockMs) {
            const bool chip = section.points[cpuIndex_++].chip;
            if (chip) {
                int n = int(draw(assignments_, unsigned(chipsLeft_--)));
                size_t group = 0;
                while (n >= chipPool_[group]) n -= chipPool_[group++];
                --chipPool_[group];
                constexpr int ids[] = {6, 7, 8, 10};
                cpu_.add(true, ids[group]);
            } else {
                const bool hit = int(draw(assignments_, unsigned(sustainedLeft_--))) < longHits_;
                if (hit) --longHits_;
                cpu_.add(false, hit ? judgmentCritical : judgmentMiss);
            }
        }
        const int total = round.chips + round.sustained;
        const int maxEx = round.chips * 5 + round.sustained * 2;
        const int normal = int(5'000'000LL * player_.halfHits / total);
        if (row.gear || row.cpuGear) {
            row.you = int(1LL * fullScore * player_.ex / maxEx);
            row.cpu = int(1LL * fullScore * cpu_.ex / maxEx);
        } else {
            row.you = normal;
            row.cpu = int(5'000'000LL * cpu_.halfHits / total);
        }
        if (clockMs < round.endMs || playerIndex_ < section.points.size() || cpuIndex_ < section.points.size())
            return;
        finish(normal);
    }
}

void MegamixBattle::finish(int normal) {
    auto& row = result_.rounds[turn_];
    constexpr int awards[] = {1, 2, 5, 8};
    if (row.you >= row.cpu) row.yours = awards[row.gear];
    if (row.cpu >= row.you) row.theirs = awards[row.cpuGear];
    row.done = true;
    result_.stars[0] += row.yours;
    result_.stars[1] += row.theirs;

    // 180409d70: the round bonus uses the updated deficit and the score
    // actually compared. CPU history always uses the player's normal score.
    const int behind = result_.stars[1] - result_.stars[0];
    multiplier_ = 1.f + std::max(0.f, .15f * float(behind));
    if (!complete()) charge(int(3000LL * row.you / fullScore));
    const float scale = std::clamp(1.f - .001f * float(behind), 0.f, 1.f);
    historySize_ = std::min(4, historySize_ + 1);
    for (int i = historySize_ - 1; i > 0; --i) history_[i] = history_[i - 1];
    history_[0] = std::max(8'000'000, int(float(normal) * scale));
}

} // namespace sdvx
