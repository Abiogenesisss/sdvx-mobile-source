#pragma once

#include "game.h"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

namespace sdvx {

namespace cabinet_detail {
extern const std::array<int, ButtonCount> DefaultKeys;
inline constexpr double MatchTime = 10000;
inline constexpr double PaymentReceiptSkipTime = 1001, PaymentReceiptTime = 3001;
// 18030c270 enters the wait state, then waits until the counter exceeds 20.
inline constexpr double SongPreviewDelay = 22000. / 120;
inline constexpr auto EntryOpenLow = "entry_original/audio/se_02_in001_entry_low.wav";
inline constexpr auto EntryCloseLow = "entry_original/audio/se_03_out001_entry_low.wav";
inline constexpr auto DifficultyOpen = "selection_ui/audio/se_02_in003_difficulty.wav";
inline constexpr auto DifficultyClose = "selection_ui/audio/se_03_out004_difficulty.wav";
inline constexpr auto ShutterOut = "flow/se_03_out005_shutter_nabra.wav";
inline constexpr int MaxBlasterEnergy = 10000;
inline int wrap(int value, int size) { return ((value % size) + size) % size; }
inline std::string keyFor(const Selection& track) {
    // Keep existing local scores when switching the asset layout to original HDD names.
    return (track.id == 666 ? "id-666" : std::to_string(track.id == 1580 ? 666 : track.id)) + "/" + track.chartKey;
}
inline int lampRank(std::string_view outcome) {
    constexpr std::array<std::string_view, 8> lamps{"", "crash", "comp", "comp_ex", "comp_ultra", "uc", "puc", "spuc"};
    const auto found = std::find(lamps.begin(), lamps.end(), outcome);
    return found == lamps.end() ? 0 : static_cast<int>(found - lamps.begin());
}
} // namespace cabinet_detail

} // namespace sdvx
