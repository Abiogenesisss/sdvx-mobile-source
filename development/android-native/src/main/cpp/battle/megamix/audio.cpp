#include "battle/megamix/audio.h"
#include "platform/android.h"
#include "audio/audio.h"

#include "audio/s3v.h"

#include <bass.h>
#include <bass_fx.h>
#include <nlohmann/json.hpp>
#include <cstring>
#include <numbers>
#include <stdexcept>

namespace sdvx {

namespace {
using Json = nlohmann::json;
using Card = std::vector<MegamixSegment>;
struct Definition {
    int mask;
    std::array<std::vector<Card>, 4> cards;
};
struct Loop {
    double startMs, post;
};
struct Catalog {
    double bpm;
    std::array<Loop, MegamixLoopCount> loops;
    std::unordered_map<int, std::vector<Definition>> songs;

    Catalog() {
        const auto index = Json::parse(readAsset("songs/megamix/segments.json"));
        bpm = index.at("bpm");
        for (size_t i = 0; i < loops.size(); ++i) {
            const auto& pair = index.at("pairs").at(i);
            loops[i] = {pair.at("startMs"), pair.at("post")};
        }
        for (const auto& entry : index.at("definitions")) {
            auto& table = songs[entry.at("id").get<int>()].emplace_back();
            table.mask = entry.at("mask");
            for (size_t kind = 0; kind < table.cards.size(); ++kind) {
                for (const auto& path : entry.at("cards").at(kind)) {
                    auto& card = table.cards[kind].emplace_back();
                    for (const auto& row : path) {
                        auto& segment = card.emplace_back();
                        segment.startBar = row.at("startBar");
                        segment.endBar = row.at("endBar");
                        segment.sourceStartMs = row.at("sourceStartMs");
                        segment.sourceEndMs = row.at("sourceEndMs");
                        segment.beats = row.at("beats");
                        segment.pre = row.at("pre");
                        segment.post = row.at("post");
                        segment.preMs = row.at("preMs");
                        segment.postMs = row.at("postMs");
                        segment.firstBpm = row.at("firstBpm");
                        segment.lastBpm = row.at("lastBpm");
                        segment.firstBeatMs = row.at("firstBeatMs");
                        segment.lastBeatMs = row.at("lastBeatMs");
                        segment.flags = row.at("flags");
                    }
                }
            }
        }
    }

    const Definition* find(int id, int slot) const {
        auto it = songs.find(id);
        if (it == songs.end() || slot < 1 || slot > 6) return nullptr;
        for (const auto& table : it->second) {
            if (table.mask & (1 << (slot - 1))) return &table;
        }
        return nullptr;
    }
};

const Catalog& catalog() {
    static const Catalog index;
    return index;
}

double fold(double bpm, double base) {
    while (bpm < base * 0.7) bpm *= 2;
    while (bpm > base * 1.5) bpm /= 2;
    return bpm;
}

} // namespace

bool hasMegamixPhrase(int songId, int slot, MegamixPhrase phrase) {
    const auto* table = catalog().find(songId, slot);
    return table && !table->cards.at(static_cast<size_t>(phrase)).empty();
}

MegamixTimeline planMegamix(const MegamixSet& set) {
    const auto& db = catalog();
    MegamixTimeline result;
    std::unordered_map<int, size_t> played;
    double at = 0;
    for (size_t i = 0; i < set.picks.size(); ++i) {
        const auto& pick = set.picks[i];
        const auto* table = db.find(pick.selection.id, pick.slot);
        if (!table) throw std::runtime_error("No MEGAMIX route for " + pick.selection.folder);
        if (i < result.bridges.size() && (pick.loop < 0 || pick.loop >= MegamixLoopCount))
            throw std::runtime_error("Invalid MEGAMIX loop index");
        size_t card = 0;
        auto kind = pick.phrase;
        if (kind == MegamixPhrase::Main) {
            // Some older songs have two main cards and no alternate card.
            card = played[pick.selection.id]++;
            const auto count = table->cards[static_cast<size_t>(kind)].size();
            if (card >= count) {
                card -= count;
                kind = MegamixPhrase::Sub;
            }
        }
        auto& round = result.rounds[i];
        round.segments = table->cards.at(static_cast<size_t>(kind)).at(card);
        const auto& first = round.segments.front();
        if (i == 0) {
            at = first.sourceStartMs;
        } else {
            // 0x1801aaf65, 0x1801aa975. The hold and sweep are separate
            // sixteen-beat phrases. The sweep reaches its target after 12 beats.
            const auto& last = result.rounds[i - 1].segments.back();
            const double a = fold(last.lastBpm, db.bpm);
            const double b = fold(first.firstBpm, db.bpm);
            const auto ease = [](double x) {
                return 0.5 * (1.0 - std::cos(std::numbers::pi * std::clamp(x, 0., 1.)));
            };
            auto& bridge = result.bridges[i - 1];
            bridge.timesMs[0] = at;
            for (int j = 0; j < 128; ++j) {
                bridge.bpms[j] = std::lerp(a, b, ease(ease((j * 0.25 - 16) / 12)));
                at += 15000 / bridge.bpms[j];
                bridge.timesMs[j + 1] = at;
            }
        }
        round.startMs = at;
        for (auto& segment : round.segments) {
            segment.startMs = at;
            at += segment.sourceEndMs - segment.sourceStartMs;
            segment.noteEndMs = segment.endMs = at;
        }
        // 0x1801ad461 cuts only at a source change or the end of the route.
        auto& last = round.segments.back();
        last.noteEndMs += std::min(0., last.postMs);
        round.endMs = at;
    }
    result.durationMs = at + std::max(0., result.rounds.back().segments.back().postMs);
    return result;
}

namespace {
using Stereo = std::vector<float>;
using Pcm = std::span<const int16_t>;
constexpr int headerBytes = 44;
constexpr DWORD decodeFlags = BASS_STREAM_DECODE | BASS_SAMPLE_FLOAT;

int frameAt(double ms) {
    return int(std::lround(ms * SampleRate / 1000));
}

int sourceFrame(double ms) {
    // The original 44.1 kHz reader aligns source cuts to four frames.
    const int frame = int(float(ms / 1000) * 44100.f) & ~3;
    return int(std::lround(frame * (SampleRate / 44100.)));
}

std::string decoded(const std::string& path, bool external = false) {
    auto wave = decodeS3vWave(external ? readExternalAsset(path) : readAsset(path), SampleRate);
    if (wave.empty()) throw std::runtime_error("Unable to decode MEGAMIX S3V: " + path);
    return wave;
}

Pcm pcm(const std::string& wave) {
    return {reinterpret_cast<const int16_t*>(wave.data() + headerBytes), (wave.size() - headerBytes) / 2};
}

[[noreturn]] void bassError(const char* operation) {
    throw std::runtime_error(std::string("MEGAMIX ") + operation + ": BASS " + std::to_string(BASS_ErrorGetCode()));
}

struct Stream {
    HSTREAM channel;
    explicit Stream(HSTREAM value) : channel(value) {
        if (!channel) bassError("create decoder");
    }
    Stream(const Stream&) = delete;
    ~Stream() { BASS_StreamFree(channel); }

    void pull(std::span<float> output) const {
        while (!output.empty()) {
            const DWORD bytes = BASS_ChannelGetData(channel, output.data(), DWORD(output.size_bytes()));
            if (!bytes || bytes == DWORD(-1)) bassError("read decoder");
            output = output.subspan(bytes / sizeof(float));
        }
    }

    void process(std::span<float> audio) const {
        while (!audio.empty()) {
            auto block = audio.first(std::min<size_t>(audio.size(), 16384));
            if (BASS_StreamPutData(channel, block.data(), DWORD(block.size_bytes())) == DWORD(-1))
                bassError("feed effects");
            pull(block);
            audio = audio.subspan(block.size());
        }
    }
};

void filterTail(std::span<float> audio) {
    if (audio.empty()) return;
    Stream eq(BASS_StreamCreate(SampleRate, 2, decodeFlags, STREAMPROC_PUSH, nullptr));
    const HFX fx = BASS_ChannelSetFX(eq.channel, BASS_FX_BFX_PEAKEQ, 0);
    if (!fx) bassError("create tail EQ");
    // 0x180526196..52624e. DirectSound uses semitones, BASS_FX uses octaves.
    for (int i = 0; i < 12; ++i) {
        BASS_BFX_PEAKEQ band{i,
                             i == 4 || i == 5 ? 2.f : 1.f,
                             0,
                             i < 4 ? 80.f : i < 9 ? 120.f : 240.f,
                             i < 9 ? -15.f : 0.f,
                             BASS_BFX_CHANALL};
        if (!BASS_FXSetParameters(fx, &band)) bassError("set tail EQ");
    }
    eq.process(audio);
    const float gain = std::pow(10.f, -0.5f / 20);
    for (auto& sample : audio) sample *= gain;
}

struct Reader {
    Pcm samples;
    int pos;
    void copy(std::span<float> dest, bool mix = false) {
        const int frames = int(dest.size() / 2);
        const int a = std::clamp(-pos, 0, frames);
        const int b = std::clamp(int(samples.size() / 2) - pos, a, frames);
        if (!mix) {
            std::fill_n(dest.data(), a * 2, 0.f);
            std::fill(dest.begin() + b * 2, dest.end(), 0.f);
        }
        for (int i = a * 2; i < b * 2; ++i) {
            const float value = samples[pos * 2 + i] * (1.f / 32767.f);
            dest[i] = mix ? dest[i] + value : value;
        }
        pos += frames;
    }

    static DWORD CALLBACK read(HSTREAM, void* output, DWORD bytes, void* user) {
        static_cast<Reader*>(user)->copy({static_cast<float*>(output), bytes / sizeof(float)});
        return bytes;
    }
};

void add(std::span<float> mix, int frame, std::span<const float> src) {
    const int a = std::max(0, -frame * 2);
    const int b = std::min(int(src.size()), int(mix.size()) - frame * 2);
    for (int i = a; i < b; ++i) mix[frame * 2 + i] += src[i];
}

void envelope(std::span<float> audio, float start, float end) {
    const int frames = int(audio.size() / 2);
    for (int i = 0; i < frames; ++i) {
        const float gain = start + (end - start) * i / frames;
        audio[i * 2] *= gain;
        audio[i * 2 + 1] *= gain;
    }
}

// A single tempo decoder follows the complete cue pair. The bridge clock
// controls output frame counts independently of the stretch algorithm's latency.
constexpr int historyFrames = SampleRate / 5; // Same 200 ms input history as the desktop audition.
struct BridgeAudio {
    const MegamixBridge& grid;
    double nextBeatMs;

    int frame(double beat) const {
        if (beat >= 32) return frameAt(grid.timesMs.back() + (beat - 32) * nextBeatMs);
        const int i = int(beat * 4);
        return frameAt(grid.timesMs[i] + (beat - i * 0.25) * 60000 / grid.bpms[i]);
    }

    double ratio(double beat, double sourceBeatMs) const {
        return beat >= 32 ? sourceBeatMs / nextBeatMs : sourceBeatMs * grid.bpms[int(beat * 4)] / 60000;
    }

    Stereo stretch(Reader reader, double sourceBeatMs, double from, double to) const {
        const int start = frame(from);
        Stereo result((frame(to) - start) * 2);
        const double initial = ratio(from, sourceBeatMs);
        bool unchanged = to <= 32 || std::abs(sourceBeatMs / nextBeatMs - 1) < 1e-6;
        for (int i = int(from * 4); unchanged && i < 128 && i * 0.25 < to; ++i)
            unchanged = std::abs(sourceBeatMs * grid.bpms[i] / 60000 - 1) < 1e-6;
        if (unchanged) {
            reader.copy(result);
            return result;
        }
        reader.pos -= historyFrames;
        Stream source(BASS_StreamCreate(SampleRate, 2, decodeFlags, Reader::read, &reader));
        Stream tempo(BASS_FX_TempoCreate(source.channel, decodeFlags));
        double previous = 0;
        auto speed = [&](double value) {
            if (std::abs(previous - value) < 1e-8) return;
            if (!BASS_ChannelSetAttribute(tempo.channel, BASS_ATTRIB_TEMPO, float((value - 1) * 100)))
                bassError("set tempo");
            previous = value;
        };
        speed(initial);
        Stereo history(2 * size_t(std::lround(historyFrames / initial)));
        tempo.pull(history);
        for (double beat = from; beat < to;) {
            const double next = std::min(to, (std::floor(beat * 4) + 1) * 0.25);
            speed(ratio(beat, sourceBeatMs));
            tempo.pull(std::span(result).subspan(2 * (frame(beat) - start), 2 * (frame(next) - frame(beat))));
            beat = next;
        }
        return result;
    }

    void fade(std::span<float> wave, double from, double to, bool rising) const {
        const int start = frame(from);
        const auto gain = [&](double beat) { return float((rising ? beat - from : to - beat) / (to - from)); };
        for (double beat = from; beat < to;) {
            const double next = std::min(to, (std::floor(beat * 4) + 1) * 0.25);
            envelope(wave.subspan(2 * (frame(beat) - start), 2 * (frame(next) - frame(beat))), gain(beat),
                     gain(next));
            beat = next;
        }
    }
};

} // namespace

MegamixAudio::MegamixAudio(const MegamixSet& set, const MegamixTimeline& plan) {
    const auto& db = catalog();
    {
        const auto bank = decoded("songs/megamix/loops.s3v");
        const auto source = pcm(bank);
        for (size_t i = 0; i < plan.bridges.size(); ++i) {
            const int k = set.picks[i].loop;
            if (!loops_[k].empty()) continue;
            const int first = sourceFrame(db.loops[k].startMs) - historyFrames;
            const int end =
                std::min(int(source.size() / 2),
                         sourceFrame(db.loops[k].startMs + (32 + db.loops[k].post) * 60000 / db.bpm) + historyFrames);
            if (first < 0 || end <= first) throw std::runtime_error("Truncated MEGAMIX loop bank");
            loops_[k].assign(source.begin() + first * 2, source.begin() + end * 2);
        }
    }
    for (size_t i = 0; i < set.picks.size(); ++i) {
        const auto& pick = set.picks[i];
        const auto& song = pick.selection;
        const auto path = song.asset(song.music);
        auto source = std::find_if(sources_.begin(), sources_.end(), [&](const Source& s) {
            return s.path == path && s.external == song.externalMusic;
        });
        if (source == sources_.end()) {
            sources_.push_back({path, song.externalMusic, {}});
            source = sources_.end() - 1;
        }
        auto include = [&](const Card& card) {
            const auto& head = card.front();
            const auto& tail = card.back();
            const double before = std::min(0., head.pre) * 60000 / fold(head.firstBpm, db.bpm);
            const double after = std::max(0., tail.post) * 60000 / fold(tail.lastBpm, db.bpm);
            const int first = i ? std::max(0, sourceFrame(head.sourceStartMs + before) - historyFrames) : 0;
            const int end = sourceFrame(tail.sourceEndMs + std::max(after, tail.postMs)) + historyFrames;
            source->clips.push_back({first, end, {}});
        };
        const auto occurrences = std::count_if(set.picks.begin(), set.picks.end(), [&](const MegamixPick& p) {
            return p.phrase == MegamixPhrase::Main && p.selection.id == song.id;
        });
        if (pick.phrase != MegamixPhrase::Main || occurrences < 2) {
            include(plan.rounds[i].segments);
        } else {
            // The same song can switch from primary to alternate when the
            // players exchange order. Either VOX slot can then use either card.
            const auto& cards = db.find(song.id, pick.slot)->cards;
            auto remaining = occurrences;
            for (auto kind : {MegamixPhrase::Main, MegamixPhrase::Sub}) {
                for (const auto& card : cards[static_cast<size_t>(kind)]) {
                    if (!remaining) break;
                    include(card);
                    --remaining;
                }
            }
        }
    }
    for (auto& source : sources_) {
        // Union overlapping intervals before decoding each selected file once.
        auto& clips = source.clips;
        std::sort(clips.begin(), clips.end(), [](const Clip& a, const Clip& b) { return a.first < b.first; });
        size_t count = 0;
        for (auto& clip : clips) {
            if (count && clip.first <= clips[count - 1].end) {
                clips[count - 1].end = std::max(clips[count - 1].end, clip.end);
            } else {
                clips[count++] = {clip.first, clip.end, {}};
            }
        }
        clips.resize(count);
        const auto data = decoded(source.path, source.external);
        const auto samples = pcm(data);
        for (auto& clip : clips) {
            clip.end = std::min(clip.end, int(samples.size() / 2));
            if (clip.end <= clip.first) throw std::runtime_error("Truncated MEGAMIX song: " + source.path);
            clip.pcm.assign(samples.begin() + clip.first * 2, samples.begin() + clip.end * 2);
        }
    }
}

std::shared_ptr<const MegamixBlock> MegamixAudio::render(const MegamixSet& set, const MegamixTimeline& plan,
                                                         int turn) const {
    const auto& round = plan.rounds.at(turn);
    const auto& db = catalog();
    const auto clipFor = [&](int index) -> const Clip& {
        const auto& selection = set.picks[index].selection;
        const auto path = selection.asset(selection.music);
        const int frame = sourceFrame(plan.rounds[index].segments.front().sourceStartMs);
        for (const auto& source : sources_) {
            if (source.path != path || source.external != selection.externalMusic) continue;
            for (const auto& clip : source.clips)
                if (clip.first <= frame && frame < clip.end) return clip;
        }
        throw std::runtime_error("Unprepared MEGAMIX segment: " + path);
    };
    auto block = std::make_shared<MegamixBlock>();
    const auto& clip = clipFor(turn);
    const Pcm song = clip.pcm;
    const bool final = size_t(turn) == plan.bridges.size();
    const int origin = turn ? frameAt(plan.rounds[turn - 1].endMs) : 0;
    const int until = frameAt(final ? plan.durationMs : round.endMs);
    block->firstFrame = origin;
    block->final = final;
    auto& mix = block->pcm;
    mix.resize(2 * (until - origin));
    if (turn) {
        const auto& head = round.segments.front();
        const BridgeAudio bridge{plan.bridges[turn - 1], head.firstBeatMs};
        const auto& tail = plan.rounds[turn - 1].segments.back();
        if (tail.post > 0) {
            const auto& prev = clipFor(turn - 1);
            const double step = 60000 / bridge.grid.bpms.front();
            auto audio = bridge.stretch({prev.pcm, sourceFrame(tail.sourceEndMs) - prev.first}, step, 0, tail.post);
            filterTail(audio);
            if (tail.flags & 8) bridge.fade(audio, 0, tail.post, false);
            add(mix, 0, audio);
        }

        // Pull the outgoing hold separately. A new destination must not change
        // the first 16 beats just because its sweep needs a tempo decoder.
        const int k = set.picks[turn - 1].loop;
        const double loopBeatMs = 60000 / db.bpm;
        auto cue = bridge.stretch({loops_[k], historyFrames}, loopBeatMs, 0, 16);
        auto sweep = bridge.stretch({loops_[k], historyFrames + frameAt(16 * loopBeatMs)}, loopBeatMs, 16,
                                    32 + db.loops[k].post);
        cue.insert(cue.end(), sweep.begin(), sweep.end());
        // 0x1801ab35b. The cue becomes SUB as soon as the lead-in begins.
        const int sub = bridge.frame(32 + std::min(head.pre, db.loops[k].post)) - origin;
        filterTail(std::span(cue).subspan(sub * 2));
        add(mix, 0, cue);
        if (head.pre < 0) {
            const double from = 32 + head.pre;
            const double step = 60000 / bridge.grid.bpms.back();
            auto lead = bridge.stretch({song, sourceFrame(head.sourceStartMs + head.pre * step) - clip.first}, step,
                                       from, 32);
            if (head.flags & 4) bridge.fade(lead, from, 32, true);
            add(mix, bridge.frame(from) - origin, lead);
        }
    }
    for (size_t j = 0; j < round.segments.size(); ++j) {
        const auto& part = round.segments[j];
        const bool last = j + 1 == round.segments.size();
        const int at = frameAt(part.startMs) - origin, end = frameAt(part.endMs) - origin;
        const int source = sourceFrame(part.sourceStartMs) - clip.first;
        const int pre = frameAt(part.startMs + part.preMs) - origin;
        if (!turn && !j && pre > 0) {
            Reader{song, 0}.copy(std::span(mix).first(2 * std::min(pre, at)));
        }
        if ((!turn || j) && pre < at) {
            Stereo lead(2 * (at - pre));
            Reader{song, source + pre - at}.copy(lead);
            if (part.flags & 4) envelope(lead, 0, 1);
            add(mix, pre, lead);
        }
        const double nextPre = last ? 0 : round.segments[j + 1].preMs;
        const int bodyStart = std::max(at, pre);
        const int bodyEnd = frameAt(part.endMs + std::min(part.postMs, nextPre)) - origin;
        if (bodyEnd > bodyStart) {
            const auto body = std::span(mix).subspan(2 * bodyStart, 2 * (bodyEnd - bodyStart));
            Reader{song, source + bodyStart - at}.copy(body, true);
        }
        if ((!last || final) && part.postMs > nextPre) {
            const int tailEnd = frameAt(part.endMs + part.postMs) - origin;
            Stereo tail(2 * (tailEnd - bodyEnd));
            Reader{song, sourceFrame(part.sourceEndMs) - clip.first + bodyEnd - end}.copy(tail);
            filterTail(tail);
            if (part.flags & 8) envelope(tail, 1, 0);
            add(mix, bodyEnd, tail);
        }
    }
    return block;
}

} // namespace sdvx
