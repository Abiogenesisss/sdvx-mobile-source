#include "cabinet/cabinet.h"
#include "platform/android.h"
#include "crew/catalog.h"
#include "chart/automation.h"
#include "cabinet/common.h"

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_scancode.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

namespace sdvx {

using namespace cabinet_detail;

namespace {
using Json = nlohmann::json;
int64_t unixTimeMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}
// NABLA 2026101300, 1805ee380. Every predecessor must be unlocked at this difficulty or higher.
constexpr std::array ExChallengeSongs{2418, 2417, 2416, 2415, 2419, 2413};
} // namespace

void Cabinet::loadCatalogs() {
    const auto started = std::chrono::steady_clock::now();
    const auto catalog = Json::parse(readAsset("songs/library.json"));
    const auto selectionData = Json::parse(readAsset("songs/selection.json"));
    floorContests_ = selectionData.at("floor_contests").get<std::vector<std::string>>();
    const auto details = Json::parse(readAsset("songs/details.json"), nullptr, false);
    versions_.push_back(0);
    const auto externalFolders = externalMusicFolders();
    for (const auto& entry : catalog) {
        Song song{}; song.version=entry.at("version").get<int>();
        song.searchKey = entry.value("search_key", lower(entry.at("title").get<std::string>() + "\n" + entry.at("artist").get<std::string>()));
        const int id = entry.at("id").get<int>();
        const auto challenge = std::find(ExChallengeSongs.begin(), ExChallengeSongs.end(), id);
        if (challenge != ExChallengeSongs.end()) song.challenge = int(challenge - ExChallengeSongs.begin());
        const auto& meta = selectionData.at(std::to_string(id));
        // Keep progress for external songs even when their media is temporarily absent.
        if (const int mask = meta.value("blaster_mask", 0))
            blasterTargets_.emplace(id, BlasterTarget{mask, meta.at("blaster_limit")});
        song.titleKey=meta.at("title_key"); song.artistKey=meta.at("artist_key");
        song.date=meta.at("date"); song.genre=meta.at("genre"); song.contests=meta.at("contests").get<std::vector<int>>();
        song.kana=meta.at("kana"); song.beginner=meta.at("beginner");
        const auto& rows = entry.at("charts");
        const auto folder = entry.at("folder").get<std::string>();
        const auto prefix = "music/" + folder + "/";
        const bool externalFolder = externalFolders.contains(folder);
        if (!externalFolder && !std::ranges::any_of(rows, [](const auto& row) { return row.value("bundled", false); })) continue;
        const auto shared = entry.at("music").get<std::string>();
        const auto preview = entry.at("preview").get<std::string>();
        const bool generated = id == AutomationParadise2019;
        const bool arrangementInstalled = generated && hasAsset("songs/1438/arrangement.json");
        for (const auto& row : rows) {
            Chart chart;
            chart.track = {
                folder, row.at("chart"), row.at("jacket"), entry.at("title"), entry.at("artist"),
                row.at("name"), row.at("label"), row.at("effect"), row.at("illustrator"),
                id, row.at("level"), entry.at("bpm_min"), entry.at("bpm_max"), entry.at("background")
            };
            auto& track = chart.track;
            track.chartKey = lower(track.difficulty) + ".json";
            track.maxExscore = row.value("max_exscore", 0);
            const bool external = !row.value("bundled", false);
            if (external && !externalFolder) continue;
            const auto exists = external ? hasExternalAsset : hasAsset;
            if (!(generated ? arrangementInstalled : exists(track.asset(track.chart)))) continue;
            track.music = shared;
            if (!generated) {
                // Older catalogs may omit the difficulty-specific HDD arrangement.
                auto arrangement = row.value("music", track.chart.substr(0, track.chart.rfind('.')) + ".s3v");
                if (exists(track.asset(arrangement))) track.music = std::move(arrangement);
                else if (row.contains("music") || !exists(track.asset(shared))) continue;
            }
            // 1806221ac..328 searches down from the selected slot, then up.
            // A missing MXM image can share EXH even if NOV has its own art.
            const auto paddedId = folder.substr(0, folder.find('_'));
            const auto cover = "jk_" + paddedId + "_";
            chart.musicType = row.at("slot").get<int>() - 1;
            if (!exists(prefix+track.jacket)) {
                track.jacket.clear();
                const int slot = chart.musicType+1;
                for (int i=1; i<=6 && track.jacket.empty(); ++i) {
                    const auto name = cover + std::to_string(i <= slot ? slot+1-i : i);
                    for (const auto suffix : {"_b.png", ".png", "_s.png"}) {
                        if (!exists(prefix+name+suffix)) continue;
                        track.jacket = name+suffix;
                        break;
                    }
                }
                if (track.jacket.empty()) continue;
            }
            track.externalChart = track.externalMusic = track.externalPreview = external;
            track.preview = exists(prefix + preview) ? preview : "";
            chart.installed = true;
            chart.recordKey = keyFor(chart.track);
            if (details.is_object()) {
                const auto item = details.find(std::to_string(id));
                if (item != details.end()) {
                    const auto& charts = item->at("charts");
                    const auto info = charts.find(lower(chart.track.difficulty));
                    if (info != charts.end()) {
                        const auto& values = info->at("radar");
                        constexpr std::array axes{"notes", "peak", "tsumami", "tricky", "hand-trip", "one-hand"};
                        for (size_t i = 0; i < axes.size(); ++i)
                            chart.radar[i] = values.value(axes[i], 0);
                    }
                }
            }
            song.charts.push_back(std::move(chart));
        }
        if (!song.charts.empty()) {
            versions_.push_back(song.version);
            songs_.push_back(std::move(song));
        }
    }
    if (songs_.empty()) throw std::runtime_error("NABLA song library contains no playable charts");
    std::sort(versions_.begin(), versions_.end());
    versions_.erase(std::unique(versions_.begin(), versions_.end()), versions_.end());
    const auto courseSets = Json::parse(readAsset("skill_selector/courses.json"));
    for (const auto& set : courseSets) for (const auto& source : set.at("courses")) {
        skillCoursesListed_ = true;
        Course course{source.at("name"), set.at("name"), source.at("level"), source.at("nameID"),
                      set.at("id"), source.at("id"), {}, set.at("isNew").get<int>() != 0,
                      set.at("version"), source.at("type")};
        // 18034c327 and 18034c91b: track_no selects the slot. Only complete courses enter the selector.
        const auto& tracks = source.at("tracks");
        course.tracks.resize(tracks.size(), {-1, -1});
        for (const auto& item : tracks) {
            const int id = item.at("mid"), type = item.at("mty");
            const auto song = std::ranges::find_if(songs_, [id](const Song& entry) {
                return entry.charts.front().track.id == id;
            });
            if (song == songs_.end()) break;
            const auto chart = std::ranges::find(song->charts, type, &Chart::musicType);
            if (chart == song->charts.end()) break;
            course.tracks.at(item.at("no").get<size_t>()) = {int(song - songs_.begin()), int(chart - song->charts.begin())};
        }
        if (tracks.empty() || std::ranges::any_of(course.tracks, [](auto track) { return track.first < 0; })) continue;
        courses_.push_back(std::move(course));
    }
    options_.speed = 7;
    const auto customization = Json::parse(readAsset("subscreen/catalog.json"));
    const auto& cards = customization.at("cards");
    appealCard_ = int(std::find_if(cards.begin(), cards.end(), [](const Json& card) {
        return card.at("default").get<bool>();
    }) - cards.begin());
    for (const auto& card : cards) {
        const auto uv = card.at("thumbnail_uv").get<std::array<float, 4>>();
        appealCards_.push_back({card.at("id"), card.at("image"), card.at("thumbnail"), card.at("name"), card.at("illustrator"),
            {uv[0], uv[1], uv[2], uv[3]}, card.at("messages"), card.at("filter_mask")});
        visibleCards_.push_back(int(appealCards_.size()) - 1);
    }
    for (const auto& item : customization.at("bases"))
        boardBases_.push_back({item.at("id"), item.at("image"), item.at("thumbnail")});
    for (const auto& item : customization.at("stickers"))
        boardStickers_.push_back({item.at("id"), item.at("image"), item.at("thumbnail"), item.at("name"),
                                  item.at("width"), item.at("height")});
    const auto achievements = Json::parse(readAsset("subscreen/achievements.json"));
    achievementCategories_ = achievements.at("categories").get<std::vector<std::string>>();
    for (const auto& item : achievements.at("items")) achievements_.push_back({item.at("id"), item.at("category"),
        item.at("reward_type"), item.at("reward"), item.at("prerequisite"), item.at("goal"), item.at("parameter"),
        0, item.at("title"), item.at("metric")});
    // Prepare extracted crew/voice indexes on this same startup worker; the
    // first profile lookup must not enumerate their files on the render thread.
    crewFamilies();
    SDL_Log("SDVX catalogs ready: %zu songs, %.1f ms", songs_.size(),
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
}

const Cabinet::Chart& Cabinet::chart() const {
    if (arena_) return songs_[arenaRound().pick.song].charts[arena_->chart];
    if (activeCourse_) {
        const auto [songIndex, chartIndex] = courses_[*activeCourse_].tracks[track_ - 1];
        return songs_[songIndex].charts[chartIndex];
    }
    return song().charts[chartIndex_];
}

void Cabinet::refreshBlasterPass() {
    blasterPassUntil_ = blasterPassLimitDate_;
    // Asphyxia's local enabled flag gives a 36-hour limit on each profile load.
    if (blasterPassActive_ && blasterPassUntil_ == 0)
        blasterPassUntil_ = unixTimeMs() + 36LL * 60 * 60 * 1000;
}

bool Cabinet::blasterPassActive() const {
    return blasterPassActive_ && unixTimeMs() < blasterPassUntil_;
}

std::string_view Cabinet::blasterRestriction() const {
    // 18029bc3f, folder 0x9a. PASS affects rewards, not entry eligibility.
    if (lightStart()) return "ライトスタートでは選択できません。";
    if (sessionType_ == StartType::Premium) return "プレミアムタイムスタートでは選択できません。";
    if (sessionType_ == StartType::Blaster ||
        (sessionType_ == StartType::Standard && blasterEnergy_ == MaxBlasterEnergy)) return {};
    return "BLASTER ENERGYが100%または\nブラスタースタートで選択可能です。";
}

void Cabinet::loadProfile() {
    const auto profile = Json::parse(readSave("cabinet.json"), nullptr, false);
    if (!profile.is_object()) return;
    favoriteSongs_ = profile.value("favorite_songs", std::vector<int>{});
    playerName_ = profile.value("player_name", std::string("LOCAL PLAYER"));
    entryNeedsName_ = profile.value("entry_needs_name", false);
    const auto crewId = profile.value("crew_id", crewInfo(0).id);
    const auto crewStyle = profile.value("crew_style", 0);
    for (const auto& family : crewFamilies()) {
        if (family.id != crewId) continue;
        const auto match = std::ranges::find_if(family.styles, [crewStyle](int index) {
            const auto& crew = crewInfo(index);
            return crew.style == crewStyle && crew.installed;
        });
        if (match != family.styles.end()) selectedCrew_ = *match;
        break;
    }
    crewOnMain_ = selectedCrew_;
    options_.crew = selectedCrew_;
    const auto cardId = profile.value("appeal_card", appealCards_[appealCard_].id);
    const auto card = std::find_if(appealCards_.begin(), appealCards_.end(), [&](const auto& item) { return item.id == cardId; });
    if (card != appealCards_.end()) appealCard_ = int(card - appealCards_.begin());
    boardStyle_ = std::clamp(profile.value("board_style", 0), 0, 1);
    const auto baseId = profile.value("board_base", boardBases_.front().id);
    const auto base = std::find_if(boardBases_.begin(), boardBases_.end(), [&](const auto& item) { return item.id == baseId; });
    boardBase_ = base == boardBases_.end() ? 0 : int(base - boardBases_.begin());
    auto loadSticker = [&](int id, std::optional<std::array<int, 2>> position) {
        const auto sticker = std::find_if(boardStickers_.begin(), boardStickers_.end(),
                                          [&](const auto& item) { return item.id == id; });
        if (sticker == boardStickers_.end()) return;
        const auto [column, row] = position.value_or(std::array{
            (StickerColumns - sticker->columns) / 2, (StickerRows - sticker->rows) / 2});
        const PlacedSticker placement{int(sticker - boardStickers_.begin()), column, row};
        if (stickerFits(placement, placedStickers_)) placedStickers_.push_back(placement);
    };
    if (const auto stickers = profile.find("board_stickers"); stickers != profile.end()) {
        for (const auto& sticker : *stickers)
            loadSticker(sticker.at("id"), std::array<int, 2>{sticker.at("x"), sticker.at("y")});
    } else loadSticker(profile.value("board_sticker", -1), std::nullopt);
    favoriteCards_ = profile.value("favorite_cards", std::vector<int>{});
    claimedAchievements_ = profile.value("achievements", std::vector<int>{});
    earnedTitles_ = profile.value("earned_titles", std::vector<int>{});
    generatedParts_ = profile.value("generated_parts", std::vector<int>{});
    packets_ = profile.value("packets", 0);
    blocks_ = profile.value("blocks", 0);
    paseli_ = std::max(0, profile.value("paseli", DefaultPaseli));
    blasterPassActive_ = profile.value("blaster_pass_active", true);
    blasterPassLimitDate_ = profile.value("blaster_pass_limit_date", int64_t{0});
    refreshBlasterPass();
    blasterEnergy_ = std::clamp(profile.value("blaster_energy", 0), 0, MaxBlasterEnergy);
    for (const auto& row : profile.value("blaster_gate", Json::array())) {
        const auto entry = blasterTargets_.find(row.at("id").get<int>());
        if (entry == blasterTargets_.end()) continue;
        auto& target = entry->second;
        target.plays = std::clamp(row.at("plays").get<int>(), 0, target.limit);
        target.obtained = row.at("obtained").get<int>() & target.mask;
    }
    exChallengeUnlocks_ = profile.value("ex_challenge_unlocks", decltype(exChallengeUnlocks_){});
    for (auto& unlocked : exChallengeUnlocks_) unlocked = std::clamp(unlocked, 0, 4);
    skillLevel_ = std::clamp(profile.value("skill_level", 0), 0, 12);
    skillTitle_ = profile.value("skill_title", 0);
    if (skillTitle_ < 0 || skillTitle_ > 14) skillTitle_ = 0;
    clearedSkillCourses_ = profile.value("cleared_skill_courses", decltype(clearedSkillCourses_){});
    skillRecords_.clear();
    for (const auto& row : profile.value("skill_records", Json::array())) {
        const auto key = row.at("course").get<std::array<int, 3>>();
        skillRecords_[key] = {row.at("score"), row.at("ex_score"), row.at("grade"),
                              row.at("achievement"), row.at("lamp")};
    }
    // Older saves only know which course bonuses were collected.
    for (const auto& course : courses_) {
        if (std::ranges::find(clearedSkillCourses_, std::pair{course.seasonId, course.id}) != clearedSkillCourses_.end())
            skillRecords_.try_emplace(course.key(), SkillRecord{.lamp = 2});
    }
    skillFrame_ = skillFrame(skillLevel_);
    const auto stats = profile.value("play_stats", Json::object());
    playCount_ = stats.value("plays", 0);
    playDays_ = stats.value("days", 0);
    todayPlays_ = stats.value("today", 0);
    dayChain_ = stats.value("day_chain", 0);
    weekChain_ = stats.value("week_chain", 0);
    lastPlayDay_ = stats.value("last_day", int64_t(-1));
    lastPlayWeek_ = stats.value("last_week", int64_t(-1));
    const auto keys = profile.value("keys", std::vector<int>{});
    std::copy_n(keys.begin(), std::min(keys.size(), keyMap_.size()), keyMap_.begin());
    // An older profile could already assign F1 to a play button.
    if (keys.size() == Subscreen && std::find(keys.begin(), keys.end(), SDL_SCANCODE_F1) != keys.end())
        keyMap_[Subscreen] = SDL_SCANCODE_UNKNOWN;
    leftUsesX_ = profile.value("leftUsesX", false);
    reverse_ = profile.value("reverse", reverse_);
    const auto controllerKeys = profile.value("controller_keys", std::vector<int>{});
    std::copy_n(controllerKeys.begin(), std::min(controllerKeys.size(), controllerMap_.size()), controllerMap_.begin());
    controllerLeftUsesY_ = profile.value("controller_left_uses_y", false);
    controllerReverse_ = profile.value("controller_reverse", controllerReverse_);
    volume_ = std::clamp(profile.value("volume", 100) / (profile.value("options_schema", 1) < 4 ? 10 : 1), 0, 10);
    audio_.setGain(volume_ / 10.f);
    const auto nemsys = profile.value("nemsys", DefaultNemsysSkin);
    options_.nemsys = nemsys >= 0 && nemsys < NemsysSkinCount ? nemsys : DefaultNemsysSkin;
    const auto options = profile.value("options", std::vector<int>{});
    for (size_t i = 0; i < std::min<size_t>(options.size(), static_cast<size_t>(Option::AutoPlay)); ++i) {
        auto option = static_cast<Option>(i);
        int value = options[i];
        if (option == Option::Judgment && profile.value("options_schema", 1) == 1)
            value = static_cast<int>(std::lround(value / 4.));
        if (option == Option::Mirror && profile.value("options_schema", 1) < 3) value = value ? 2 : 0;
        if (option == Option::Brightness) value = std::clamp((value + 12) / 25 * 25, 50, 100);
        adjust(option, (value - optionValue(option)) / (option == Option::Brightness ? 25 : 1));
    }
    options_.fineTiming = profile.value("fine_timing", options_.fineTiming);
    options_.megamixButtons = profile.value("megamix_bt_select", true);
    options_.setTimingValue(0, profile.value("judgment_timing", options_.timingValue(0)));
    options_.setTimingValue(1, profile.value("display_timing", options_.timingValue(1)));
    const auto records = profile.value("records", Json::object());
    forceFolderCharts_.clear();
    records_.clear();
    for (const auto& [key, value] : records.items())
        records_.emplace(key, Record{value.value("score", 0), value.value("grade", ""), value.value("outcome", ""),
            value.value("force", 0), value.value("radar", std::array<int, 6>{})});
    if (!records_.empty()) {
        for (const auto& song : songs_) for (const auto& chart : song.charts) {
            const auto record = records_.find(chart.recordKey);
            if (record != records_.end() && !records.at(chart.recordKey).contains("radar"))
                record->second.radar = playerRadar(chart, record->second.score, 0, 0);
        }
    }
    songFoldersDirty_ = true;
    // Old profiles lack per-play FORCE. Keep their independent best score/lamp
    // intact; do not combine them into an achievement that was never played.
}

void Cabinet::saveProfile() const {
    Json profile = {{"keys", keyMap_}, {"leftUsesX", leftUsesX_}, {"reverse", reverse_}};
    profile["controller_keys"] = controllerMap_;
    profile["controller_left_uses_y"] = controllerLeftUsesY_;
    profile["controller_reverse"] = controllerReverse_;
    profile["crew_id"] = crewInfo(selectedCrew_).id;
    profile["crew_style"] = crewInfo(selectedCrew_).style;
    profile["favorite_songs"] = favoriteSongs_;
    profile["player_name"] = playerName_;
    profile["entry_needs_name"] = entryNeedsName_;
    profile["options_schema"] = 4;
    profile["fine_timing"] = options_.fineTiming;
    profile["megamix_bt_select"] = options_.megamixButtons;
    profile["judgment_timing"] = options_.timingValue(0);
    profile["display_timing"] = options_.timingValue(1);
    profile["volume"] = volume_;
    profile["nemsys"] = options_.nemsys;
    profile["appeal_card"] = appealCards_[appealCard_].id;
    profile["board_style"] = boardStyle_;
    profile["board_base"] = boardBases_[boardBase_].id;
    auto& stickers = profile["board_stickers"] = Json::array();
    for (const auto& sticker : placedStickers_)
        stickers.push_back({{"id", boardStickers_[sticker.index].id}, {"x", sticker.column}, {"y", sticker.row}});
    profile["favorite_cards"] = favoriteCards_;
    profile["achievements"] = claimedAchievements_;
    profile["earned_titles"] = earnedTitles_;
    profile["generated_parts"] = generatedParts_;
    profile["packets"] = packets_;
    profile["blocks"] = blocks_;
    profile["paseli"] = paseli_;
    profile["blaster_pass_active"] = blasterPassActive_;
    if (blasterPassLimitDate_ > 0) profile["blaster_pass_limit_date"] = blasterPassLimitDate_;
    profile["blaster_energy"] = blasterEnergy_;
    auto& gate = profile["blaster_gate"] = Json::array();
    for (const auto& [id, target] : blasterTargets_)
        if (target.plays > 0)
            gate.push_back({{"id", id}, {"plays", target.plays}, {"obtained", target.obtained}});
    profile["ex_challenge_unlocks"] = exChallengeUnlocks_;
    profile["skill_level"] = skillLevel_;
    profile["skill_title"] = skillTitle_;
    profile["cleared_skill_courses"] = clearedSkillCourses_;
    auto& skillRecords = profile["skill_records"] = Json::array();
    for (const auto& [key, best] : skillRecords_)
        skillRecords.push_back({{"course",key}, {"score",best.score}, {"ex_score",best.exScore},
            {"grade",best.grade}, {"achievement",best.achievement}, {"lamp",best.lamp}});
    profile["play_stats"] = {{"plays",playCount_},{"days",playDays_},{"today",todayPlays_},
        {"day_chain",dayChain_},{"week_chain",weekChain_},{"last_day",lastPlayDay_},{"last_week",lastPlayWeek_}};
    if (!cardId_.empty()) profile["card_id"] = cardId_;
    auto& options = profile["options"] = Json::array();
    // AUTO is a preview toggle for this launch.
    for (int i = 0; i < static_cast<int>(Option::AutoPlay); ++i) {
        const auto option = static_cast<Option>(i);
        if (option == Option::Judgment) options.push_back(static_cast<int>(options_.judgmentOffset / 4));
        else if (option == Option::Display) options.push_back(static_cast<int>(options_.displayOffset / 4));
        else options.push_back(optionValue(option));
    }
    auto& records = profile["records"] = Json::object();
    for (const auto& [key, value] : records_)
        records[key] = {{"score", value.score}, {"grade", value.grade}, {"outcome", value.outcome},
            {"force", value.force}, {"radar", value.radar}};
    writeSave("cabinet.json", profile.dump());
}

const Cabinet::Record& Cabinet::record(const Selection& track) const {
    static const Record unplayed;
    const auto it = records_.find(keyFor(track));
    return it == records_.end() ? unplayed : it->second;
}

std::vector<std::pair<std::string_view, int>> Cabinet::topForceCharts() const {
    std::vector<std::pair<std::string_view, int>> charts;
    charts.reserve(records_.size());
    for (const auto& [key, record] : records_)
        if (record.force > 0) charts.emplace_back(key, record.force);
    const auto count = std::min<size_t>(50, charts.size());
    std::partial_sort(charts.begin(), charts.begin() + count, charts.end(), [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    charts.resize(count);
    return charts;
}

int Cabinet::totalForce() const {
    int total = 0;
    for (const auto& [key, force] : topForceCharts()) total += force;
    return total;
}

std::array<int, 6> Cabinet::playerRadar(const Chart& chart, int score, int exScore, int maxExScore) {
    // 180238cc0 computes each axis independently from the XML radar, score and EX score.
    constexpr std::array excludedSongs{840, 1219, 1259, 1438, 1751};
    std::array<int, 6> result{};
    if (std::ranges::find(excludedSongs, chart.track.id) != excludedSongs.end()) return result;
    const int level = chart.track.level / 10;
    const int levelMultiplier = std::min(2 * (level + 30), 100);
    const int exWeight = maxExScore > 0 && exScore <= maxExScore
        ? std::max(0, 1000 - (2 << ((21 - level) / 2)) * (maxExScore - exScore)) : 0;
    for (int axis = 0; axis < int(result.size()); ++axis) {
        const int base = std::clamp(chart.radar[axis], 0, 200) * 100;
        const int normal = int(int64_t(base) * score * 3 / 40000000);
        const int ex = base * exWeight / 4000;
        result[axis] = std::min(base, normal + ex) * levelMultiplier;
    }
    return result;
}

} // namespace sdvx
