#pragma once

#include <cstdint>
#include <future>
#include <string>
#include <string_view>
#include <unordered_set>

namespace sdvx {

std::string localCardState();
std::future<bool> submitLocalPin(std::string pin);
std::string normalizeSearch(std::string_view value);
int64_t localDay();
void showSubscreen(bool landscape);
int keyboardHeight();

std::string readAsset(std::string_view path);
std::unordered_set<std::string> externalMusicFolders();
bool hasAsset(std::string_view path);
std::string readExternalAsset(std::string_view path);
bool hasExternalAsset(std::string_view path);
std::string readSave(std::string_view name);
void writeSave(std::string_view name, std::string_view contents);

} // namespace sdvx
