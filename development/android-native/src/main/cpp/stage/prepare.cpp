#include "stage/internal.h"
#include "chart/vox.h"
#include "chart/automation.h"
#include "audio/s3v.h"
#include "platform/android.h"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

namespace sdvx {

using namespace stage_detail;

namespace {
constexpr std::array<std::array<std::string_view, 3>, 9> commonStageMovies{{
    {"hud", "hud_main", "hud_loop"},
    {"hud_chain", "chain", "0"}, {"button_hit", "ef_btn_all", "btn_near"},
    {"beam", "beam_01", "beam_critical"}, {"beam", "beam_02", "beam_critical"},
    {"beam", "beam_03", "beam_critical"}, {"beam", "beam_04", "beam_critical"},
    {"game_nemsys", "io", "io_in"}, {"game_nemsys", "hantei_line", "0"},
}};
constexpr std::array<std::string_view, 9> commonStageImages{
    "stage/notes_BT_chip.png", "stage/notes_FX_chip.png", "stage/notes_BT_long_lp.png",
    "stage/notes_BT_long_onlp.png", "stage/notes_FX_long_lp.png", "stage/notes_FX_long_onlp.png",
    "stage/notes_FX_long_offlp.png", "stage/notes_BT_long_offlp.png", "stage/line_01_shou.png"
};
constexpr std::array<std::string_view, 3> stageDigits{"hud/num_score_", "hud/num_chain_a_", "hud/num_chain_b_"};
constexpr std::array<std::array<std::string_view, 3>, 3> commonStageEffects{{
    {"hud_chain", "eff_chain", "eff_combo_01"},
    {"button_hit", "ef_BT_long", "FX_in"}, {"button_hit", "ef_FX_long", "FX_in"},
}};
constexpr std::array<std::string_view, 2> knobLights{"io_vol_left", "io_vol_right"};
constexpr std::array<std::string_view, 4> laserHoldEffects{
    "ef_vol_l", "ef_vol_r", "ef_cursor_green", "ef_cursor_yellow"
};
constexpr std::array<std::array<std::string_view, 3>, 4> laserSlamEffects{{
    {"efhg_curve_blue", "ef_line_hg_blue", "efhg_dust_blue"},
    {"efhg_curve_red", "ef_line_hg_red", "efhg_dust_red"},
    {"efhg_curve_green", "ef_line_hg_green", "efhg_dust_green"},
    {"efhg_curve_yell", "ef_line_hg_yell", "efhg_dust_yell"}
}};

std::string songFile(const Selection& selection, std::string_view file) {
    return file.starts_with("music/") ? std::string(file) : selection.asset(file);
}

nlohmann::json loadStageChart(const Selection& selection) {
    const auto path = songFile(selection, selection.chart);
    static const auto judgment = nlohmann::json::parse(readAsset("songs/judgment.json"));
    const auto raw = selection.externalChart ? readExternalAsset(path) : readAsset(path);
    return parseVox(raw, judgment, selection.maxExscore);
}

uint32_t littleEndian(const char* bytes, int count) {
    uint32_t number = 0;
    for (int i = 0; i < count; ++i) number |= uint32_t(static_cast<unsigned char>(bytes[i])) << (8 * i);
    return number;
}

std::vector<int16_t> decodePcm(std::string_view data) {
    if (data.size() < 12 || data.compare(0, 4, "RIFF") != 0 || data.compare(8, 4, "WAVE") != 0)
        throw std::runtime_error("Invalid stage WAV");
    bool matchingFormat = false;
    for (size_t pos = 12; pos + 8 <= data.size();) {
        const auto length = littleEndian(data.data() + pos + 4, 4);
        const auto payload = pos + 8;
        if (length > data.size() - payload) break;
        const auto* bytes = data.data() + payload;
        if (data.compare(pos, 4, "fmt ") == 0 && length >= 16) {
            matchingFormat = littleEndian(bytes, 2) == 1 && littleEndian(bytes + 2, 2) == 2 &&
                littleEndian(bytes + 4, 4) == stageSampleRate && littleEndian(bytes + 14, 2) == 16;
        } else if (data.compare(pos, 4, "data") == 0 && matchingFormat && length % 4 == 0) {
            std::vector<int16_t> samples(length / 2);
            std::memcpy(samples.data(), bytes, length);
            return samples;
        }
        pos = payload + length + (length & 1);
    }
    throw std::runtime_error("Stage WAV requires 48 kHz stereo PCM");
}
} // namespace

const NemsysSkin& nemsysSkin(int id) {
    static const auto skins = [] {
        const auto catalog = nlohmann::json::parse(readAsset("game_nemsys/catalog.json"));
        std::array<NemsysSkin, NemsysSkinCount> result;
        for (const auto& row : catalog) {
            result.at(row.at("id").get<size_t>()) = {
                "game_nemsys/" + row.at("image").get<std::string>(), row.at("io").get<std::string>()};
        }
        return result;
    }();
    return skins[id];
}

struct Stage::SongData {
    nlohmann::json chart;
    std::shared_ptr<const std::string> music;
    std::vector<int16_t> dryPcm;
    std::unique_ptr<MegamixSource> mix;
    std::vector<arena::Pulse> rivals;
    std::shared_ptr<const StageScene::Source> scene;

    std::unique_ptr<StageChart> makeChart(const PlayOptions& options) const {
        return std::make_unique<StageChart>(chart, options.mirror, options.excessive, options.ars, options.autoPlay,
                                            options.permissiveRate, options.randomMode, options.randomSeed, options.ultra);
    }
};

Stage::Preparation Stage::prepareTrack(const Selection& selection, PlayOptions options, std::shared_ptr<const SongData> song) {
    if (song) return {song, options, song->makeChart(options)};
    auto data = prepareSong(selection);
    if (data->mix && options.systemVoice) data->mix->prepareVoices(options.crew);
    auto chart = data->makeChart(options);
    if (selection.arena) {
        // Keep the submitted chart for the three AI seats when the human
        // changes difficulty. Only this case needs a second VOX timeline.
        const auto& round = *selection.arena;
        const auto& cpu = round.opponents;
        auto timeline = cpu.chart == selection.chart ? chart->scoreTimeline()
            : StageChart(loadStageChart(cpu), false, false, false).scoreTimeline();
        data->rivals = arena::simulate(timeline, cpu.level, round.seed);
    }
    return {std::move(data), options, std::move(chart)};
}

std::shared_ptr<Stage::SongData> Stage::prepareSong(const Selection& selection) {
    auto song = std::make_shared<SongData>();
    if (selection.megamix) {
        const auto& set = *selection.megamix;
        song->mix = std::make_unique<MegamixSource>(set);
        song->chart = song->mix->charts.prepare(set, song->mix->timeline);
        song->scene = StageScene::load(selection);
        return song;
    }
    if (selection.id == AutomationParadise2019) {
        std::string wave;
        prepareAutomationParadise(selection, song->chart, wave, song->dryPcm, SDL_rand_bits());
        song->music = std::make_shared<const std::string>(std::move(wave));
        song->scene = StageScene::load(selection);
        return song;
    }
    song->chart = loadStageChart(selection);
    const auto path = selection.asset(selection.music);
    auto bytes = selection.externalMusic ? readExternalAsset(path) : readAsset(path);
    if (path.ends_with(".s3v")) {
        bytes = decodeS3vWave(bytes, stageSampleRate);
        if (bytes.empty()) throw std::runtime_error("Unable to decode stage S3V: " + path);
    }
    song->music = std::make_shared<const std::string>(std::move(bytes));
    song->dryPcm = decodePcm(*song->music);
    song->scene = StageScene::load(selection);
    return song;
}

void Stage::queueGraphics(Render& render, const Selection& selection) {
    const std::array<std::string_view, 9> folders{"hud", "hud_chain", "button_hit", "beam",
        "stage_buttons", "game_nemsys", "laser_effect", "laser_notice", "stage_ready"};
    render.queueAfpData(folders, selection.arena ? "arena/hud" : "");
    if (selection.megamix) {
        constexpr std::array<std::string_view, 3> extra{"megamix/hud", "megamix/pad", "megamix/result"};
        render.queueAfpData(extra);
        for (const auto& pick : selection.megamix->picks)
            render.queueImage(pick.selection.asset(pick.selection.jacket), true);
    }
    render.queueImage(touchNoteFace, true);
    render.queueImage(touchFxFace, true);
    for (const auto path : commonStageImages) render.queueImage(path, true);
    for (int digit = 0; digit < 10; ++digit) {
        const auto suffix = std::to_string(digit) + ".png";
        for (const auto stem : stageDigits) render.queueImage(std::string(stem) + suffix, true);
    }
}

void Stage::queuePreparedImages(Render& render, const SongData& song) {
    render.queueStageAfp("stage_ready", "ready", song.mix ? "megamix_out" : "matching_out");
    for (const auto& [folder, name, clip] : commonStageMovies) render.queueStageAfp(folder, name, clip);
    for (const auto& [folder, name, clip] : commonStageEffects) render.queueStageAfp(folder, name, clip);
    StageScene::queueSourceImages(render, *song.scene);
}

Stage::Impl::Impl(Render& graphics, Audio& sound, Selection track, PlayOptions settings, PlayerCard profileCard,
                  int best, std::shared_ptr<const SongData> data, bool defer, std::unique_ptr<StageChart> prepared)
    : render(graphics), audio(sound), selection(std::move(track)), options(settings),
      playChart(prepared ? std::move(prepared) : data->makeChart(options)),
      song(std::move(data)),
      jacket(songFile(selection, selection.jacket)),
      title(selection.title + " / " + selection.artist),
      player(std::move(profileCard)), previousBest(best),
      deferTextures(defer), scene(render, selection, *song->scene, defer) {
    if (selection.megamix)
        megamix = std::make_unique<MegamixStage>(*selection.megamix, *song->mix, *playChart);
    options.speed = std::clamp(options.speed, .5, 12.0);
    options.sCritical |= options.autoPlay;
    hitAt.fill(-1);
    feedbackAt.fill(-1);
    static constexpr std::string_view hidden[] = {
        "shape_hud_main_shape32, untextured", "shape_hud_main_shape108, untextured",
        "shape_hud_main_shape141, untextured", "shape_hud_main_shape159, untextured",
        "shape_hud_main_shape162, untextured", "shape_hud_main_shape165, untextured",
        "shape_hud_main_shape168, untextured", "shape_hud_main_shape171, untextured",
        "shape_hud_main_shape174, untextured", "shape_hud_main_shape63, untextured",
        "pt_option_win", "pt_result_icon_none", "pt_result_icon_puc", "blpass_base", "blpass_ef",
        "gauge_effective_stagemain"
    };
    for (auto name : hidden) hudBindings.emplace(name, "");
    if (selection.arena) hudBindings.emplace("gamehud_top_logo", "");
    const int tracks = options.courseTracks ? options.courseTracks : selection.arena ? 4 : 3;
    const auto trackArt = options.practiceUntil > 0 ? "06" : options.trackNumber > tracks ? "05"
        : options.trackNumber == tracks ? "04" : options.trackNumber == 3 ? "03" : options.trackNumber == 2 ? "02" : "01";
    hudBindings["hud_track_06"] = "hud/hud_track_" + std::string(trackArt) + ".png";
    hudBindings["jk_1580_5_ss"] = jacket;
    gaugeBindings.emplace("shape_gauge_effective_stagemain_shape9, untextured", "");
    gaugeBindings.emplace("shape_gauge_excessive_stagemain_shape9, untextured", "");
    gaugeBindings.emplace("shape_gauge_permissive_stagemain_shape9, untextured", "");
    gaugeBindings.emplace("shape_gauge_ultra_stagemain_shape9, untextured", "");
    readyDuration = render.afpDuration("stage_ready", "ready", megamix ? "megamix_out" : "matching_out");
    if (megamix) {
        // 180417be2..417f22: the turn notice starts at READY frame 720.
        turnAt = readyDuration;
        readyDuration += megamixTurnDisplayMs + render.afpDuration("megamix/hud", "lot_turn", "out") + megamixSyncMs;
    }
    scene.queueInitial(playChart->cues);
    configureArt();
    prepareChartGraphics();
    queueSceneGraphics();
}

void Stage::Impl::configureArt() {
    for (int side = 0; side < 2; ++side) {
        const int material = std::clamp(side == 0 ? options.leftColor : options.rightColor, 0, 3);
        const std::string stem = "stage/notes_AD_0" + std::to_string(material);
        auto& art = laserArt[side];
        art.ribbon = {stem + "_h_lp.png", stem + "_h_on.png", stem + "_h_off.png"};
        art.head = stem + (side == 0 ? "_stL.png" : "_stR.png");
        art.holdEffect = laserHoldEffects[material];
        art.slamEffects = laserSlamEffects[material];
    }
    console = &prepareNemsys(options.nemsys);
}

// A MEGAMIX reorder keeps the completed prefix and its cue indices.
// Cache the new note bounds, slam neighbours and future scene sounds.
void Stage::Impl::prepareChartGraphics() {
    auto& chart = *playChart;
    noteTailMax.clear();
    laserGeometry.clear();
    sceneSounds.clear();
    noteTailMax.reserve(chart.notes.size());
    double furthestTail = 0;
    for (const auto& note : chart.notes) {
        furthestTail = std::max(furthestTail, note.end);
        noteTailMax.push_back(furthestTail);
    }
    // Slam endpoints depend on the chart's scroll mode and neighbours, so
    // calculate them once. Keep the original cross-lane draw order.
    std::vector<size_t> nextOnSide(chart.lasers.size());
    std::array next{chart.lasers.size(), chart.lasers.size()};
    laserSuffixStart.resize(chart.lasers.size());
    double earliestStart = std::numeric_limits<double>::infinity();
    for (size_t i = chart.lasers.size(); i-- > 0;) {
        nextOnSide[i] = std::exchange(next[chart.lasers[i].side], i);
        // VOX segments are stored by end time. A long segment on the
        // other side can start earlier than the current segment.
        earliestStart = std::min(earliestStart, chart.lasers[i].start.time);
        laserSuffixStart[i] = earliestStart;
    }
    std::array<double, 2> trimmedUntil{};
    furthestTail = 0;
    laserGeometry.reserve(chart.lasers.size());
    for (size_t i = 0; i < chart.lasers.size(); ++i) {
        const auto& laser = chart.lasers[i];
        auto& trim = trimmedUntil[laser.side];
        if (laser.start.startsPhrase) trim = 0;
        LaserGeometry geometry{trim, laser.end.time, laser.end.time, 0, laser.end.position};
        if (laser.slam()) {
            const auto scroll = chart.scrollPosition(laser.start.time, options.constantSpeed);
            // TumamiNote 180475c80: max(20 scroll units, the next 50 ms).
            const auto length = std::max(20.0, chart.scrollPosition(laser.start.time + 50, options.constantSpeed) - scroll);
            geometry.slamEnd = chart.scrollTime(scroll + length, options.constantSpeed);
            const auto following = nextOnSide[i];
            const bool terminal = following == chart.lasers.size() || chart.lasers[following].start.startsPhrase;
            for (size_t j = following; j < chart.lasers.size(); j = nextOnSide[j]) {
                const auto& segment = chart.lasers[j];
                if (segment.start.startsPhrase || segment.start.time > geometry.slamEnd) break;
                if (segment.slam()) { geometry.slamEnd = segment.start.time; break; }
            }
            for (size_t j = following; j < chart.lasers.size(); j = nextOnSide[j]) {
                const auto& segment = chart.lasers[j];
                if (segment.start.startsPhrase || segment.start.time > geometry.slamEnd) break;
                if (!segment.slam()) geometry.afterSlam = segment.positionAt(chart.tickAt(geometry.slamEnd));
                if (segment.end.time >= geometry.slamEnd) break;
            }
            trim = geometry.slamEnd;
            // A same-tick phrase tail extends at least 100 ms.
            geometry.tailEnd = terminal ? std::max(geometry.slamEnd, laser.start.time + 100) : geometry.slamEnd;
        }
        geometry.furthestTail = furthestTail = std::max(furthestTail, geometry.tailEnd);
        laserGeometry.push_back(geometry);
    }
    for (const auto& cue : chart.cues) {
        const std::string_view name = cue.name;
        if (name == "ChromaticAbberationStrength" || name == "ChromaticAberrationStrength"
            || name == "RadicalBlurStrength" || name == "CrtMonitorEffectActive" || name == "RandomShakenone")
            render.prepareStagePostEffect();
        else if (name == "ColorConversionStrength")
            render.prepareStageColorConversion();
    }
    for (auto& cue : chart.cues) {
        if (cue.name != "SpecialN" || cue.parameters.size() < 2) continue;
        const auto& target = cue.parameters[0];
        if (target == "SE" || (target == "SE2" && cue.parameters.size() >= 4
            && cue.parameters[2] == "PLAY_IIDX_AREA_BIG")) {
            auto path = "stage/sound/" + cue.parameters[1] + ".wav";
            const float gain = target == "SE" ? 1.f : std::stof(cue.parameters[3].substr(1));
            audio.prepareSample(path, 1);
            sceneSounds.push_back({cue.time, std::move(path), gain});
        }
        if (target != "NEMSYS" || cue.parameters.size() < 3) continue;
        // The second integer restores the stage's initial skin instead of using the ID.
        int id = options.nemsys;
        if (cue.parameters[2] != "i1") {
            const std::string_view value = cue.parameters[1];
            if (!value.starts_with('i')) continue;
            const auto [end, error] = std::from_chars(value.data() + 1, value.data() + value.size(), id);
            if (error != std::errc{} || end != value.data() + value.size() || id < 0 || id >= NemsysSkinCount) continue;
        }
        cue.nemsys = id;
        prepareNemsys(id);
    }
    if (options.valkyrieEffect && !chart.lasers.empty()) render.prepareLaserGlow();
    if (std::ranges::any_of(chart.lasers, &StageLaser::slam))
        audio.prepareSample("stage/sound/virtical_shot.wav", 1);
    static const auto sampler = nlohmann::json::parse(readAsset("stage/sound/general_sampler.json"));
    std::array<bool, lastFxSample - firstFxSample + 1> usedSamples{};
    for (const auto& note : chart.notes)
        if (note.sample >= firstFxSample && note.sample <= lastFxSample)
            usedSamples[note.sample - firstFxSample] = true;
    for (int slot = firstFxSample; slot <= lastFxSample; ++slot) {
        const float db = sampler.at(slot).at("s3v_gain_db");
        fxSampleGains[slot - firstFxSample] = std::pow(10.f, db / 20.f);
        if (usedSamples[slot - firstFxSample]) audio.prepareSample("stage/sound/" + std::to_string(slot) + ".wav", 1);
    }
}

const Stage::Impl::NemsysView& Stage::Impl::prepareNemsys(int id) {
    auto [entry, inserted] = nemsysViews.try_emplace(id);
    auto& view = entry->second;
    if (!inserted) return view;
    const auto& skin = nemsysSkin(id);
    view.art.emplace("io_main_i_eeb", skin.image);
    const std::string suffix = skin.io == "v" ? "" : "_" + skin.io;
    if (!suffix.empty()) {
        const std::string judge = skin.io == "i" ? "ii" : skin.io;
        view.art.emplace("io_front_v", "game_nemsys/io_front" + suffix + ".png");
        view.art.emplace("hantei_line_v", "game_nemsys/hantei_line_" + judge + ".png");
        view.art.emplace("hantei_kikai_ef_v", "game_nemsys/hantei_kikai_ef_" + judge + ".png");
    }
    for (size_t i = 0; i < lights.size(); ++i) view.buttons[i] = std::string(lights[i]) + suffix;
    for (size_t i = 0; i < knobLights.size(); ++i) view.knobs[i] = std::string(knobLights[i]) + suffix;
    return view;
}

void Stage::Impl::queueSceneGraphics() {
    const auto& chart = *playChart;
    const auto image = [&](std::string_view path) {
        if (deferTextures) render.queueImage(path, true);
        else render.imageSize(path);
    };
    const auto movie = [&](std::string_view folder, std::string_view name, std::string_view clip) {
        if (deferTextures) render.queueStageAfp(folder, name, clip);
        else render.prefetchAfp(folder, name, clip, AfpTextures::Clip);
    };
    // Late encounter hits and releases use the same stage residency as the initial effects.
    scene.queueGraphics(chart.cues);
    if (megamix) megamix->prepare(render, audio, player, deferTextures);
    movie("stage_ready", "ready", megamix ? "megamix_out" : "matching_out");
    for (const auto& [folder, name, clip] : commonStageMovies) movie(folder, name, clip);
    if (options.exScore && !megamix) movie("hud", "hud_main", "hud_loop_ex");
    movie("hud", "hud_time", "music_start");
    movie("hud", "small_1_stagemain", "0");
    movie("hud", options.permissiveRate >= 0 ? "gauge_permissive_stagemain"
        : options.ultra ? "gauge_ultra_stagemain"
        : options.excessive ? "gauge_excessive_stagemain" : "gauge_effective_stagemain", "0_per");
    for (const auto& [_, binding] : hudBindings)
        if (!binding.path.empty() && !binding.path.starts_with("runtime/")) image(binding.path);
    if (options.permissiveRate >= 0) image("hud/gauge_permissiv.png");
    else if (options.ultra) image(options.ars ? "hud/gauge_ultra_ars.png" : "hud/gauge_ultra.png");
    else if (options.excessive) image("cabinet/gauge_excessive.png");
    for (const auto& [folder, name, clip] : commonStageEffects) movie(folder, name, clip);
    if (options.valkyrieEffect) movie("button_hit", "lane_effect", "0");
    for (const auto& [_, view] : nemsysViews) {
        for (const auto& entry : view.art) if (!entry.second.path.empty()) image(entry.second.path);
        for (const auto& name : view.buttons) movie("stage_buttons", name, "btn_hit");
        for (const auto& name : view.knobs) movie("stage_buttons", name, "vol_hit_in");
    }
    for (const auto path : commonStageImages) image(path);
    for (int digit = 0; digit < 10; ++digit) {
        const auto suffix = std::to_string(digit) + ".png";
        for (const auto stem : stageDigits) image(std::string(stem) + suffix);
        if (previousBest > 0 || selection.arena) image("hud/num_score_small_" + suffix);
    }
    if (selection.arena) {
        movie("arena/hud", "gauge_effective_rival", "0_per");
        for (int i = 1; i <= 4; ++i) image("arena/hud/ranking_no_0" + std::to_string(i) + ".png");
        image("megamix/psd_crew_cpu.png");
        image("subscreen/cards/ap_07_0001.png");
    }
    if (chart.lasers.empty()) return;
    const bool slams = std::ranges::any_of(chart.lasers, &StageLaser::slam);
    for (size_t side = 0; side < laserArt.size(); ++side) {
        const auto& art = laserArt[side];
        for (const auto& path : art.ribbon) image(path);
        image(art.head);
        image(cursorTexture[side]);
        movie("laser_notice", notices[side], "0");
        movie("laser_effect", laserCriticalEffects[side], "0");
        movie("laser_effect", laserReleaseEffects[side], "0");
        for (const auto name : laserCornerEffects[side]) movie("laser_effect", name, "0");
        movie("laser_effect", art.holdEffect, art.holdEffect.starts_with("ef_vol_") ? "loop" : "0");
        if (slams)
            for (const auto name : art.slamEffects) movie("laser_effect", name, "0");
    }
}

arena::Live Stage::Impl::standings(double clock) const {
    const auto& cpu = song->rivals;
    return arena::live(cpu, clock, playChart->score(), playChart->exScore(),
                       selection.arena->ultimate);
}

Stage::Stage(Render& render, Audio& audio, Selection selection, PlayOptions options, PlayerCard player,
             int previousBest, std::shared_ptr<const SongData> song, bool deferTextures,
             std::unique_ptr<StageChart> chart)
    : impl_(std::make_unique<Impl>(render, audio, std::move(selection), options, std::move(player),
                                  previousBest, std::move(song), deferTextures, std::move(chart))) {
    if (!deferTextures) prepareAudio();
}

void Stage::prepareAudio() {
    auto& s = *impl_;
    const bool ready = s.song->mix
        ? s.audio.prepareMegamix(s.song->mix->intro, s.song->mix->timeline.durationMs)
        : s.audio.prepareMusicData(s.selection.asset(s.selection.music), s.song->music);
    if (!ready) throw std::runtime_error("Unable to prepare stage music");
    s.audio.setDsp([](void* context, float* samples, int frames, int64_t first) {
        static_cast<Stage*>(context)->processAudio(samples, frames, first);
    }, this);
    s.musicPrepared = true;
}

Stage::~Stage() {
    if (impl_->deferTextures) impl_->render.releaseStageImages();
    if (!impl_->musicPrepared) return;
    impl_->audio.setDsp();
    impl_->audio.stopMusic();
}

bool Stage::applyPreparedOptions(PlayOptions options, std::unique_ptr<StageChart> chart) {
    auto& s = *impl_;
    const auto& old = s.options;
    // Only the options passed to SongData::makeChart require new judgments.
    if (!chart && (old.mirror != options.mirror || old.excessive != options.excessive ||
        old.ars != options.ars || old.autoPlay != options.autoPlay || old.permissiveRate != options.permissiveRate ||
        old.randomMode != options.randomMode || old.randomSeed != options.randomSeed || old.ultra != options.ultra))
        return false;
    const bool artChanged = old.leftColor != options.leftColor || old.rightColor != options.rightColor ||
        old.nemsys != options.nemsys || old.valkyrieEffect != options.valkyrieEffect ||
        old.excessive != options.excessive || old.ultra != options.ultra || old.ars != options.ars;
    const bool geometryChanged = chart || old.constantSpeed != options.constantSpeed ||
        old.nemsys != options.nemsys || old.valkyrieEffect != options.valkyrieEffect;
    options.speed = std::clamp(options.speed, .5, 12.);
    options.sCritical |= options.autoPlay;
    s.options = options;
    if (chart) s.playChart = std::move(chart);
    if (artChanged) s.configureArt();
    if (geometryChanged) s.prepareChartGraphics();
    if (artChanged) s.queueSceneGraphics();
    return true;
}

bool Stage::prepareGraphics(bool takeMusic) {
    const bool sceneReady = impl_->scene.prepareGraphics();
    if (!sceneReady || !impl_->render.stageImagesReady())
        return false;
    if (takeMusic && !impl_->musicPrepared) prepareAudio();
    return true;
}

void Stage::processAudio(float* samples, int frames, int64_t firstFrame) {
    auto& s = *impl_;
    if (s.megamix) s.megamix->processAudio(*s.playChart, samples, frames, firstFrame);
    else s.playChart->processAudio(samples, frames, firstFrame, s.song->dryPcm);
}

void Stage::releaseGraphics() {
    impl_->scene.releaseGraphics();
}

void Stage::restoreGraphics() {
    if (impl_->options.valkyrieEffect && !impl_->playChart->lasers.empty()) impl_->render.prepareLaserGlow();
    impl_->scene.restoreGraphics();
    impl_->queueSceneGraphics();
}

} // namespace sdvx
