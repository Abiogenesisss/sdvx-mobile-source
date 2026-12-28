#include "cabinet/cabinet.h"
#include "platform/android.h"
#include "cabinet/rewards.h"
#include "chart/automation.h"
#include "cabinet/common.h"

#include <SDL3/SDL_stdinc.h>
#include <algorithm>
#include <cstdio>
#include <tuple>

namespace sdvx {

using namespace cabinet_detail;

namespace {
constexpr auto SongSelectMusic = "menu/audio/bgm_ver7_03_musicselect.wav";
} // namespace

std::pair<int, int> Cabinet::chartRange(const Song& entry, FolderKind kind) const {
    if (megamix_) {
        if (kind == FolderKind::BlasterGate || kind == FolderKind::ExChallenge) return {};
        return {0, entry.megamixCharts};
    }
    const int count = int(entry.charts.size());
    if (kind == FolderKind::BlasterGate) {
        if (arenaMode()) return {};
        const auto found = blasterTargets_.find(entry.charts.front().track.id);
        if (found == blasterTargets_.end()) return {};
        // 18028f5ed drops acquired targets. NABLA registers either the regular
        // difficulty ladder (NOV/ADV/EXH/MXM) or only the extra XCD slot.
        const auto& target = found->second;
        const int pending = target.mask & ~target.obtained;
        const auto eligible = [pending](const Chart& c) { return pending & (1 << c.musicType); };
        const auto first = std::ranges::find_if(entry.charts, eligible);
        const auto last = std::find_if_not(first, entry.charts.end(), eligible);
        return {int(first - entry.charts.begin()), int(last - entry.charts.begin())};
    }
    const bool challenge = kind == FolderKind::ExChallenge;
    if (entry.challenge < 0) return {0, challenge ? 0 : count};
    const int unlocked = std::min(count, exChallengeUnlocks_[entry.challenge]);
    if (!challenge) return {0, unlocked};
    if (entry.challenge == 0) return {unlocked, count};
    const int available = std::min(count, *std::min_element(exChallengeUnlocks_.begin(),
        exChallengeUnlocks_.begin() + entry.challenge));
    return {unlocked, std::max(unlocked, available)};
}

bool Cabinet::folderChartRows(FolderKind kind) {
    using enum FolderKind;
    switch (kind) {
    case Level: case LevelAll: case LevelExact:
    case Grades: case Grade: case Lamps: case Lamp: case NearGrades: case NearGrade:
    case SkillLevels: case SkillLevel: case Volforce: case ForcePotential:
    case PlayerRadar: case PlayerAxis: case Played: case EffectAxis:
        return true;
    default: return false;
    }
}

std::vector<std::pair<int, int>> Cabinet::folderRows(const SongFolder& folder) const {
    using enum FolderKind;
    std::vector<std::pair<int, int>> rows;
    if (folder.kind == MixSlot) {
        for (const auto& pick : megamix_->own) rows.emplace_back(pick.song, pick.chart);
        return rows;
    }
    const bool fixed = folderChartRows(folder.kind);
    if (folder.kind == SkillLevels || folder.kind == SkillLevel) {
        for (const auto& course : courses_)
            if (course.level > 0 && (folder.kind == SkillLevels || course.level == folder.value))
                for (const auto& [song, chart] : course.tracks) {
                    const auto [begin, end] = chartRange(songs_[song]);
                    if (chart >= begin && chart < end) rows.emplace_back(song, chart);
                }
        std::sort(rows.begin(), rows.end());
        rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
        return rows;
    }

    constexpr std::array nearTargets{10000000, 9900000, 9800000, 9700000};
    const Result potential{.outcome = "puc", .grade = "s", .score = 10000000};
    for (int s = 0; s < int(songs_.size()); ++s) {
        const auto& song = songs_[s];
        const auto [begin, end] = chartRange(song, folder.kind);
        if (begin == end) continue;
        bool included = true;
        switch (folder.kind) {
        case Kana: included = song.kana == folder.value; break;
        case Genre: included = folder.value ? (song.genre & folder.value) != 0 : song.genre == 0; break;
        case Contests: included = !song.contests.empty(); break;
        case Contest: included = std::ranges::find(song.contests, folder.value) != song.contests.end(); break;
        case Version: included = song.version == folder.value; break;
        case Date: included = song.date / 10000 == folder.value; break;
        case Favorites: included = std::ranges::find(favoriteSongs_, song.charts.front().track.id) != favoriteSongs_.end(); break;
        case Beginner: included = song.beginner; break;
        default: break;
        }
        if (!included) continue;
        if (!fixed) {
            rows.emplace_back(s, -1);
            continue;
        }
        for (int c = begin; c < end; ++c) {
            const auto& chart = song.charts[c];
            if (folder.kind == Level || folder.kind == LevelAll || folder.kind == LevelExact) {
                const int level = folder.kind == LevelExact ? chart.track.level : chart.track.level / 10;
                if (level == folder.value) rows.emplace_back(s, c);
                continue;
            }
            if (folder.kind == EffectAxis) {
                // 1803351a0 sets a bit for every axis tied for this chart's largest value.
                if (chart.radar[folder.value] == *std::ranges::max_element(chart.radar)) rows.emplace_back(s, c);
                continue;
            }
            const auto found = records_.find(chart.recordKey);
            const auto* saved = found == records_.end() ? nullptr : &found->second;
            const int grade = saved ? resultGrade(saved->grade) : 0;
            const int lamp = saved ? lampRank(saved->outcome) : 0;
            const int score = saved ? saved->score : 0;
            const auto nearGrade = [&](int target) {
                if (!saved) return false;
                if (target == 0) return (lamp == 5 && score >= 9985000) || (lamp < 5 && score >= 9995000);
                const int difference = nearTargets[target] - score;
                return difference > 0 && difference < 10000;
            };
            switch (folder.kind) {
            case Grade: included = (grade <= 10 ? grade : 0) == folder.value; break;
            case Lamp: included = (lamp == 7 ? 6 : lamp) == folder.value; break;
            case NearGrade: included = nearGrade(folder.value); break;
            case NearGrades: included = nearGrade(0) || nearGrade(1) || nearGrade(2) || nearGrade(3); break;
            case Volforce: included = saved && saved->force > 0 &&
                std::ranges::find(forceFolderCharts_, chart.recordKey, &std::pair<std::string_view, int>::first) != forceFolderCharts_.end(); break;
            case ForcePotential: included = forceFolderCharts_.size() == 50 &&
                chartForce(chart.track.level, potential) > std::max(forceFolderCharts_.back().second, saved ? saved->force : 0); break;
            case PlayerRadar:
                included = false;
                if (saved) for (int axis = 0; axis < int(playerRadarCutoffs_.size()); ++axis)
                    included |= saved->radar[axis] > 0 && saved->radar[axis] >= playerRadarCutoffs_[axis];
                break;
            case PlayerAxis:
                included = saved && saved->radar[folder.value] > 0 && saved->radar[folder.value] >= playerRadarCutoffs_[folder.value];
                break;
            case Played: included = saved != nullptr; break;
            default: included = true; break;
            }
            if (included) rows.emplace_back(s, c);
        }
    }
    return rows;
}

int Cabinet::folderIndex(FolderKind kind, int value) const {
    const auto found = std::ranges::find_if(songFolders_, [&](const auto& folder) {
        return folder.kind == kind && folder.value == value;
    });
    return found == songFolders_.end() ? -1 : int(found - songFolders_.begin());
}

void Cabinet::rebuildFolders(FolderKind group, int groupValue) {
    using enum FolderKind;
    const auto focused = songFolders_.empty() ? SongFolder{All, 0, "ALL"} : songFolders_[wheelIndex_];
    const auto active = activeFolder_ < 0 ? SongFolder{All, -1, ""} : songFolders_[activeFolder_];
    folderGroup_ = group;
    folderGroupValue_ = groupValue;
    songFoldersDirty_ = false;
    songScrollIndex_ = -1.f;
    forceFolderCharts_ = topForceCharts();
    playerRadarCutoffs_.fill(0);
    if (!records_.empty()) {
        // 1802390e0 selects the best difficulty of each song, then the top 50 per axis.
        std::array<std::vector<int>, 6> axes;
        for (const auto& song : songs_) {
            const auto [begin, end] = chartRange(song);
            std::array<int, 6> best{};
            for (int c = begin; c < end; ++c) {
                const auto record = records_.find(song.charts[c].recordKey);
                if (record != records_.end())
                    for (int axis = 0; axis < int(best.size()); ++axis)
                        best[axis] = std::max(best[axis], record->second.radar[axis]);
            }
            for (int axis = 0; axis < int(best.size()); ++axis)
                if (best[axis] > 0) axes[axis].push_back(best[axis]);
        }
        for (int axis = 0; axis < int(axes.size()); ++axis) {
            auto& values = axes[axis];
            if (values.size() >= 50) {
                std::nth_element(values.begin(), values.begin() + 49, values.end(), std::greater<int>{});
                playerRadarCutoffs_[axis] = values[49];
            }
        }
    }
    songFolders_.clear();

    constexpr std::array kana{"あ行","か行","さ行","た行","な行","は行","ま行","や行","ら行","わ行","英数字・その他"};
    constexpr std::array grades{"NO PLAY","D","C","B","A","A+","AA","AA+","AAA","AAA+","S"};
    constexpr std::array lamps{"NO MEDAL","PLAYED","COMPLETE","EXCESSIVE COMPLETE","MAXXIVE COMPLETE","UC","PUC"};
    constexpr std::array near{"ALMOST PUC","ALMOST S","ALMOST AAA+","ALMOST AAA"};
    constexpr std::array axes{"NOTES","PEAK","TSUMAMI","TRICKY","HAND-TRIP","ONE-HAND"};
    constexpr std::array versions{"","SOUND VOLTEX BOOTH","SOUND VOLTEX II -infinite infection-","SOUND VOLTEX III GRAVITY WARS",
        "SOUND VOLTEX IV HEAVENLY HAVEN","SOUND VOLTEX VIVID WAVE","SOUND VOLTEX EXCEED GEAR","SOUND VOLTEX ∇"};
    constexpr std::array skillNames{"","岳翔","流星","月衝","瞬光","天極","烈風","雷電","麗華","魔騎士","剛力羅","或帝滅斗","暴龍天"};

    const auto addChild = [&](FolderKind kind, int value, std::string name) {
        songFolders_.push_back({kind, value, std::move(name), 0, {}, true});
    };
    const auto addMain = [&](FolderKind kind, int value, std::string name, bool expandable = false) {
        const bool expanded = expandable && group == kind && groupValue == value;
        songFolders_.push_back({kind, value, std::move(name), 0, {}, false, expandable});
        if (!expanded) return;
        switch (kind) {
        case Level: {
            const auto prefix = "LEVEL " + std::to_string(value);
            addChild(LevelAll, value, prefix + " ALL");
            for (int tenth = 0; tenth < 10; tenth += value == 17 ? 5 : 1) {
                auto name = prefix;
                if (value != 17 || tenth != 0) name += "." + std::to_string(tenth);
                addChild(LevelExact, value * 10 + tenth, std::move(name));
            }
            break;
        }
        case Grades:
            for (int grade = 10; grade >= 0; --grade) addChild(Grade, grade, grades[grade]);
            break;
        case NearGrades:
            for (int i = 0; i < int(near.size()); ++i) addChild(NearGrade, i, near[i]);
            break;
        case Lamps:
            for (int lamp = 6; lamp >= 0; --lamp) addChild(Lamp, lamp, lamps[lamp]);
            break;
        case Genres:
            for (const auto& [bit, title] : std::initializer_list<std::pair<int, const char*>>{
                {1,"EXIT TUNES"},{2,"FLOOR"},{16,"BEMANI"},{4,"東方"},{8,"ボカロ"},
                {32,"SDVXオリジナル"},{64,"POPS＆アニメ"},{128,"ひなビタ♪/バンめし♪"},{0,"その他"}})
                addChild(Genre, bit, title);
            break;
        case Contests:
            for (int i = 0; i < int(floorContests_.size()); ++i) addChild(Contest, i + 1, floorContests_[i]);
            break;
        case Versions:
            for (int v : versions_)
                if (v > 0 && v < int(versions.size())) addChild(Version, v, versions[v]);
            break;
        case Dates: {
            std::vector<int> years;
            for (const auto& song : songs_) years.push_back(song.date / 10000);
            std::ranges::sort(years);
            years.erase(std::unique(years.begin(), years.end()), years.end());
            for (int year : years) addChild(Date, year, std::to_string(year) + "年");
            break;
        }
        case SkillLevels:
            for (int i = 1; i < int(skillNames.size()); ++i) {
                const auto number = i == 12 ? std::string("∞") : (i < 10 ? "0" : "") + std::to_string(i);
                addChild(SkillLevel, i, "SKILL LEVEL " + number + " " + skillNames[i]);
            }
            break;
        case EffectRadar: case PlayerRadar:
            if (kind == PlayerRadar) addChild(Played, 0, "PLAYED");
            for (int i = 0; i < int(axes.size()); ++i)
                addChild(kind == EffectRadar ? EffectAxis : PlayerAxis, i, axes[i]);
            break;
        default: break;
        }
    };

    addMain(All, 0, "ALL");
    if (megamix_) addMain(MixSlot, 0, "MIX SLOT");
    for (int i = 0; i < int(kana.size()); ++i) addMain(Kana, i, kana[i]);
    for (int level = 1; level <= 20; ++level) addMain(Level, level, "LEVEL " + std::to_string(level), level >= 17);
    addMain(Grades, 0, "スコアグレード", true);
    addMain(NearGrades, 0, "ALMOST", true);
    addMain(Lamps, 0, "クリアマーク", true);
    addMain(Genres, 0, "ジャンルから探す", true);
    addMain(Contests, 0, "コンテストから探す", true);
    addMain(Versions, 0, "バージョンから探す", true);
    addMain(Dates, 0, "配信日", true);
    addMain(SkillLevels, 0, "SKILL LEVEL", true);
    addMain(Favorites, 0, "お気に入り");
    if (!forceFolderCharts_.empty()) addMain(Volforce, 0, "VOLFORCE");
    if (forceFolderCharts_.size() == 50) addMain(ForcePotential, 0, "VOLFORCE POTENTIAL");
    addMain(EffectRadar, 0, "EFFECT RADAR", true);
    if (!records_.empty()) addMain(PlayerRadar, 0, "PLAYER RADAR", true);
    const SongFolder gate{BlasterGate, 0, "BLASTER GATE"};
    if (!blasterTargets_.empty() && !folderRows(gate).empty()) songFolders_.push_back(gate);
    const SongFolder challenge{ExChallenge, 0, "EXTRACK CHALLENGE"};
    if (exTrack() && !folderRows(challenge).empty()) songFolders_.push_back(challenge);
    addMain(Beginner, 0, "初めての方へオススメ");

    for (auto& folder : songFolders_) {
        const auto rows = folderRows(folder);
        folder.count = int(rows.size());
        if (rows.empty() || records_.empty() || folder.kind == BlasterGate) continue;

        // 18028b8e0 takes the minimum lamp and grade over the folder's charts.
        const int variants = folderChartRows(folder.kind) ? 1 : int(folder.badges.size());
        for (int difficulty = 0; difficulty < variants; ++difficulty) {
            int lamp = 7, grade = 10;
            for (const auto& [s, c] : rows) {
                const auto& song = songs_[s];
                const auto [begin, end] = chartRange(song, folder.kind);
                const auto& chart = song.charts[c < 0 ? std::clamp(difficulty, begin, end - 1) : c];
                const auto saved = records_.find(chart.recordKey);
                if (saved == records_.end()) {
                    lamp = grade = 0;
                    break;
                }
                lamp = std::min(lamp, lampRank(saved->second.outcome));
                const int rank = resultGrade(saved->second.grade);
                grade = std::min(grade, rank <= 10 ? rank : 0);
            }
            folder.badges[difficulty] = {lamp, grade};
        }
        if (variants == 1) folder.badges.fill(folder.badges.front());
    }
    activeFolder_ = folderIndex(active.kind, active.value);
    const int focus = folderIndex(focused.kind, focused.value);
    const int parent = folderIndex(group, groupValue);
    wheelIndex_ = focus >= 0 ? focus : std::max(0, parent);
}

int Cabinet::displayChart(const Song& entry) const {
    const auto [begin, end] = chartRange(entry, activeFolderKind());
    return std::clamp(exChallengeFolder() ? chartIndex_ : preferredChart_, begin, end - 1);
}

void Cabinet::rebuildSongs() {
    if (activeFolder_ < 0) return;
    const int selected = visibleSongs_.empty() ? -1 : visibleSongs_[songIndex_];
    const int selectedChart = chartIndex_;
    const auto& folder = songFolders_[activeFolder_];
    auto filtered = folderRows(folder);
    // Empty folders leave focus on the folder row. The settings preview keeps
    // its previous song until there is a new valid selection.
    if (filtered.empty() || (folder.kind == FolderKind::BlasterGate && !blasterRestriction().empty())) {
        wheelIndex_ = activeFolder_;
        activeFolder_ = -1;
        wheel_ = Wheel::Folder;
        previewAt_ = -1;
        if (page_ == Page::Songs) audio_.stopPreview(true);
        return;
    }

    if (folder.kind != FolderKind::MixSlot) std::stable_sort(filtered.begin(), filtered.end(), [&](auto a, auto b) {
        const auto& x = songs_[a.first];
        const auto& y = songs_[b.first];
        const auto& xc = x.charts[a.second < 0 ? displayChart(x) : a.second];
        const auto& yc = y.charts[b.second < 0 ? displayChart(y) : b.second];
        using enum FolderKind;
        static const Record unplayed;
        const auto recordFor = [&](const Chart& chart) -> const Record& {
            const auto found = records_.find(chart.recordKey);
            return found == records_.end() ? unplayed : found->second;
        };
        if (sort_ == 0) {
            if (folder.kind == Volforce && recordFor(xc).force != recordFor(yc).force) return recordFor(xc).force > recordFor(yc).force;
            if (folder.kind == Played && recordFor(xc).score != recordFor(yc).score) return recordFor(xc).score > recordFor(yc).score;
            if (folder.kind == PlayerAxis || folder.kind == EffectAxis) {
                const int left = folder.kind == PlayerAxis ? recordFor(xc).radar[folder.value] : xc.radar[folder.value];
                const int right = folder.kind == PlayerAxis ? recordFor(yc).radar[folder.value] : yc.radar[folder.value];
                if (left != right) return left > right;
            }
        }
        if (sort_ == 2 && x.artistKey != y.artistKey) return x.artistKey < y.artistKey;
        if (sort_ == 3 && xc.track.level != yc.track.level) return xc.track.level < yc.track.level;
        if (sort_ == 4 && x.date != y.date) return x.date > y.date;
        if (sort_ == 5) {
            const int left = lampRank(recordFor(xc).outcome), right = lampRank(recordFor(yc).outcome);
            if (left != right) return left > right;
        }
        if (sort_ == 6) {
            const int left = recordFor(xc).score, right = recordFor(yc).score;
            if (left != right) return left > right;
        }
        return std::tie(x.titleKey, x.artistKey, x.date, xc.track.level, xc.track.id) <
               std::tie(y.titleKey, y.artistKey, y.date, yc.track.level, yc.track.id);
    });
    visibleSongs_.clear();
    visibleCharts_.clear();
    for (const auto& [song, chart] : filtered) {
        visibleSongs_.push_back(song);
        visibleCharts_.push_back(chart);
    }
    const auto exact = std::ranges::find(filtered, std::pair{selected, selectedChart});
    const auto sameSong = std::ranges::find(visibleSongs_, selected);
    songIndex_ = exact != filtered.end() ? int(exact - filtered.begin())
        : sameSong != visibleSongs_.end() ? int(sameSong - visibleSongs_.begin()) : 0;
    chartIndex_ = visibleCharts_[songIndex_] < 0 ? displayChart(song()) : visibleCharts_[songIndex_];
    if (page_ == Page::Songs && (visibleSongs_[songIndex_] != selected || chartIndex_ != selectedChart)) audio_.stopPreview();
    previewAt_ = wheel_ == Wheel::Songs ? now_ + SongPreviewDelay : -1;
}

std::pair<int, int> Cabinet::songListPosition() const {
    const int songs = activeFolder_ < 0 ? 0 : int(visibleSongs_.size());
    const int index = wheel_ == Wheel::Songs ? activeFolder_ + 1 + songIndex_
        : wheelIndex_ + (activeFolder_ >= 0 && wheelIndex_ > activeFolder_ ? songs : 0);
    return {index, int(songFolders_.size()) + songs};
}

std::string Cabinet::songScrollLabel() const {
    if (page_ != Page::Songs || (transition_ && transition_->next != Page::Songs)) return {};
    if (wheel_ == Wheel::Folder) return songFolders_[wheelIndex_].name;

    const auto& current = song();
    const auto& track = chart().track;
    if (track.id == 1438 || track.id == 1259) return {};
    using enum FolderKind;
    int sort = sort_;
    if (sort == 0) {
        // The original folder supplies the fallback formatter when SORT is default.
        switch (songFolders_[activeFolder_].kind) {
        case Level: case LevelAll: case LevelExact: sort = 3; break;
        case Version: case Date: case ExChallenge: case Beginner: sort = 4; break;
        case Lamps: case Lamp: sort = 5; break;
        case Grades: case Grade: case NearGrades: case NearGrade: case Played: sort = 6; break;
        default: sort = 1; break;
        }
    }
    switch (sort) {
    case 1: case 2: {
        const auto& key = sort == 1 ? current.titleKey : current.artistKey;
        const char* start = key.data();
        size_t length = key.size();
        auto code = length == 0 ? 0 : SDL_StepUTF8(&start, &length);
        constexpr std::u32string_view voiced = U"がぎぐげござじずぜぞだぢづでどばびぶべぼぱぴぷぺぽゔ";
        constexpr std::u32string_view unvoiced = U"かきくけこさしすせそたちつてとはひふへほはひふへほう";
        constexpr std::u32string_view kana = U"あいうえおかきくけこさしすせそたちつてとなにぬねのはひふへほまみむめもやゆよらりるれろわをんぁぃぅぇぉっゃゅょ";
        if (const auto index = voiced.find(code); index != voiced.npos) code = unvoiced[index];
        if (kana.find(code) == kana.npos) return "etc.";
        char first[5]{};
        SDL_UCS4ToUTF8(code + 0x60, first);
        return first;
    }
    case 3:
        return track.level < 170 ? "Lv." + std::to_string(track.level / 10)
            : "Lv" + std::to_string(track.level / 10) + "." + std::to_string(track.level % 10);
    case 4: {
        if (current.date == 0) return {};
        char date[16];
        std::snprintf(date, sizeof(date), "%02d/%02d/%02d", current.date / 10000 % 100, current.date / 100 % 100, current.date % 100);
        return date;
    }
    case 5: {
        constexpr std::array lamps{"NO MEDAL", "PLAYED", "COMPLETE", "COMPLETE", "COMPLETE", "UC", "PUC", "PUC"};
        return lamps[lampRank(record(track).outcome)];
    }
    case 6: {
        constexpr std::array grades{"D", "C", "B", "A", "A+", "AA", "AA+", "AAA", "AAA+", "S", "NO GRADE"};
        return grades[resultGrade(record(track).grade) - 1];
    }
    default: return {};
    }
}

void Cabinet::moveSongList(int steps) {
    const auto [position, total] = songListPosition();
    const int count=activeFolder_<0?0:int(visibleSongs_.size());
    const int target=wrap(position+steps,total);
    if (target == position) return;
    if (activeFolder_>=0 && target>activeFolder_ && target<=activeFolder_+count) {
        audio_.stopPreview();
        wheel_=Wheel::Songs; songIndex_=target-activeFolder_-1; chartIndex_=visibleCharts_[songIndex_]<0?displayChart(song()):visibleCharts_[songIndex_]; previewAt_=now_+SongPreviewDelay;
    } else {
        wheel_=Wheel::Folder; wheelIndex_=target-(activeFolder_>=0 && target>activeFolder_?count:0);
        audio_.stopPreview(true); previewAt_=-1;
    }
}

void Cabinet::startSongSelectionAudio() {
    const bool previewSelected = !megamixLevels() && wheel_ == Wheel::Songs && chart().installed
        && chart().track.id != AutomationParadise2019;
    if (audio_.playMusic(SongSelectMusic, true, previewSelected ? 0.f : 1.f))
        activeMusic_ = SongSelectMusic;
    previewAt_ = previewSelected ? now_ + SongPreviewDelay : -1;
}

void Cabinet::toggleWheel(Wheel wheel) {
    if (songConfirm_ || songOverlayOutAt_>=0) return;
    songPromptPending_ = false;
    if (wheel==Wheel::Sort) {
        if (sortOpen_) { closeSongOverlay(true); return; }
        sortOpen_=true; sortFocus_=sort_; songOverlayAt_=now_; songOverlayOutAt_=-1;
        resetInput(); play(EntryOpenLow);
    } else {
        if (sortOpen_) return;
        if (wheel_==Wheel::Songs) { wheel_=Wheel::Folder; wheelIndex_=std::max(0,activeFolder_); audio_.stopPreview(true); previewAt_=-1; }
        else if (activeFolder_>=0) { wheel_=Wheel::Songs; previewAt_=now_+SongPreviewDelay; }
        play(Cursor);
    }
}

void Cabinet::closeSongOverlay(bool accept) {
    if (songOverlayOutAt_>=0) return;
    if (sortOpen_) {
        if (accept && sort_!=sortFocus_) { sort_=sortFocus_; if (activeFolder_>=0) rebuildSongs(); play(Decide); }
        play(EntryCloseLow);
    } else {
        if (accept) {
            if (!chart().installed) {
                notice("楽曲データがインストールされていません"); return;
            }
            const auto decide=chart().track.presentation("decide.wav");
            play(chart().track.id != 666 && hasAsset(decide) ? std::string_view(decide) : Decide);
        }
        songConfirmAccept_=accept;
        play(DifficultyClose);
    }
    songOverlayOutAt_=now_; resetInput();
}

void Cabinet::searchSongs() {
    searchMatches_.clear();
    const auto query = normalizeSearch(searchQuery_);
    if (!query.empty()) {
        const auto kind = blasterFolder() ? FolderKind::BlasterGate : FolderKind::All;
        for (int index = 0; index < int(songs_.size()); ++index) {
            const auto [begin, end] = chartRange(songs_[index], kind);
            if (begin < end &&
                songs_[index].searchKey.find(query) != std::string::npos) searchMatches_.push_back(index);
        }
    }
    searchFocus_ = 0;
}

void Cabinet::confirmSong() {
    songPromptPending_ = false;
    if (megamix_ && (megamixLevels() || wheel_ == Wheel::Songs)) {
        confirmMegamix();
        return;
    }
    if (wheel_==Wheel::Songs) {
        if (blasterFolder()) {
            const auto [begin, end] = chartRange(song(), FolderKind::BlasterGate);
            if (end - begin == 1) {
                play(Decide);
                go(Page::Matching);
                return;
            }
        }
        songConfirm_=true; songConfirmAccept_=false; songOverlayAt_=now_; songOverlayOutAt_=-1;
        resetInput(); play(DifficultyOpen);
    } else {
        const auto folder=songFolders_[wheelIndex_];
        if (folder.kind == FolderKind::BlasterGate && !blasterRestriction().empty()) return;
        play(Decide);
        if (folder.expandable) {
            activeFolder_ = -1;
            if (folderGroup_ == folder.kind && folderGroupValue_ == folder.value) rebuildFolders();
            else rebuildFolders(folder.kind, folder.value);
        } else if (activeFolder_==wheelIndex_) { activeFolder_=-1; }
        else {
            if (!folder.child && folderGroup_ != FolderKind::All) rebuildFolders();
            activeFolder_=wheelIndex_;
            wheel_=Wheel::Songs; rebuildSongs();
        }
    }
}

} // namespace sdvx
