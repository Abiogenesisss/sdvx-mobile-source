#include "platform/android.h"
#include "assets/directory.h"
#include "assets/stage_archive.h"

#include <SDL3/SDL.h>
#include <jni.h>
#include <cstdio>
#include <filesystem>
#include <thread>
#include <utility>

namespace sdvx {

std::string localCardState() {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    env->PushLocalFrame(4);
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    auto method = env->GetMethodID(env->GetObjectClass(activity), "localCardState", "()Ljava/lang/String;");
    auto value = static_cast<jstring>(env->CallObjectMethod(activity, method));
    const char* chars = env->GetStringUTFChars(value, nullptr);
    std::string state(chars);
    env->ReleaseStringUTFChars(value, chars);
    env->PopLocalFrame(nullptr);
    return state;
}

std::future<bool> submitLocalPin(std::string pin) {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    env->PushLocalFrame(1);
    auto activity = env->NewGlobalRef(static_cast<jobject>(SDL_GetAndroidActivity()));
    env->PopLocalFrame(nullptr);
    // PBKDF2 and enrolment's disk commit must not block the SDL render thread.
    // The task owns its Activity reference and result, never Cabinet state.
    // A discarded packaged_task future does not join the worker on Back.
    std::packaged_task<bool()> check([activity, pin = std::move(pin)] {
        auto* worker = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
        worker->PushLocalFrame(2);
        auto method = worker->GetMethodID(worker->GetObjectClass(activity), "submitLocalPin", "(Ljava/lang/String;)Z");
        const bool accepted = worker->CallBooleanMethod(activity, method, worker->NewStringUTF(pin.c_str()));
        worker->PopLocalFrame(nullptr);
        worker->DeleteGlobalRef(activity);
        return accepted;
    });
    auto result = check.get_future();
    std::thread(std::move(check)).detach();
    return result;
}

void showSubscreen(bool landscape) {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    env->PushLocalFrame(2);
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    auto method = env->GetMethodID(env->GetObjectClass(activity), "showSubscreen", "(Z)V");
    env->CallVoidMethod(activity, method, jboolean(landscape));
    env->PopLocalFrame(nullptr);
}

int keyboardHeight() {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    env->PushLocalFrame(2);
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    auto method = env->GetMethodID(env->GetObjectClass(activity), "keyboardHeight", "()I");
    const int height = env->CallIntMethod(activity, method);
    env->PopLocalFrame(nullptr);
    return height;
}

std::string normalizeSearch(std::string_view value) {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    env->PushLocalFrame(4);
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    auto method = env->GetMethodID(env->GetObjectClass(activity), "normalizeSearch", "([B)[B");
    auto bytes = env->NewByteArray(value.size());
    env->SetByteArrayRegion(bytes,0,value.size(),reinterpret_cast<const jbyte*>(value.data()));
    auto result = static_cast<jbyteArray>(env->CallObjectMethod(activity, method, bytes));
    std::string text(env->GetArrayLength(result), '\0');
    env->GetByteArrayRegion(result,0,text.size(),reinterpret_cast<jbyte*>(text.data()));
    env->PopLocalFrame(nullptr);
    return text;
}

int64_t localDay() {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    env->PushLocalFrame(2);
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    auto method = env->GetMethodID(env->GetObjectClass(activity), "localDay", "()J");
    auto day = env->CallLongMethod(activity, method);
    env->PopLocalFrame(nullptr);
    return day;
}

namespace {
std::string savePath(std::string_view name) {
    static const std::string base = [] {
        char* path = SDL_GetPrefPath("local", "sdvx");
        std::string value = path ? path : "";
        SDL_free(path);
        return value;
    }();
    return base + std::string(name);
}

bool validAssetPath(std::string_view path) {
    return !path.empty() && path.front() != '/' && path.find_first_of("\\:") == std::string_view::npos &&
        path.find('\0') == std::string_view::npos && path != ".." && !path.starts_with("../") &&
        path.find("/../") == std::string_view::npos && !path.ends_with("/..");
}

const std::string& externalRoot() {
    static const std::string root = [] {
        auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
        env->PushLocalFrame(3);
        auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
        auto method = env->GetMethodID(env->GetObjectClass(activity), "resourceDirectory", "()Ljava/lang/String;");
        auto value = static_cast<jstring>(env->CallObjectMethod(activity, method));
        const char* chars = env->GetStringUTFChars(value, nullptr);
        std::string directory(chars);
        env->ReleaseStringUTFChars(value, chars);
        env->PopLocalFrame(nullptr);
        return directory;
    }();
    return root;
}

std::string readFile(SDL_IOStream* io) {
    if (!io) return {};
    size_t size = 0;
    void* data = SDL_LoadFile_IO(io, &size, true);
    if (!data) return {};
    std::string bytes(static_cast<char*>(data), size);
    SDL_free(data);
    return bytes;
}

bool assetExists(std::string_view path, bool externalOnly) {
    if (!validAssetPath(path)) return false;
    if (!externalOnly) {
        if (auto* io = SDL_IOFromFile(std::string(path).c_str(), "rb")) {
            SDL_CloseIO(io);
            return true;
        }
    }
    if (!path.starts_with("music/") && !path.starts_with("crew/")) return false;
    static AssetDirectory directory(externalRoot());
    return directory.contains(path);
}

std::string readResource(std::string_view path, bool externalOnly) {
    if (!validAssetPath(path)) return {};
    const std::string relative(path);
    if (!externalOnly) {
        if (auto* io = SDL_IOFromFile(relative.c_str(), "rb")) return readFile(io);
    }
    if ((!path.starts_with("music/") && !path.starts_with("crew/")) || externalRoot().empty()) return {};
    const auto file = externalRoot() + "/" + relative;
    if (auto* io = SDL_IOFromFile(file.c_str(), "rb")) return readFile(io);
    if (android_get_device_api_level() < 36 || !assetExists(path, true)) return {};

    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    env->PushLocalFrame(4);
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    auto method = env->GetMethodID(env->GetObjectClass(activity), "readExternalResource", "(Ljava/lang/String;)[B");
    auto bytes = static_cast<jbyteArray>(env->CallObjectMethod(activity, method, env->NewStringUTF(relative.c_str())));
    std::string data;
    if (bytes) {
        data.resize(env->GetArrayLength(bytes));
        env->GetByteArrayRegion(bytes, 0, data.size(), reinterpret_cast<jbyte*>(data.data()));
    }
    env->PopLocalFrame(nullptr);
    return data;
}
} // namespace

std::unordered_set<std::string> externalMusicFolders() {
    std::unordered_set<std::string> names;
    const auto& root = externalRoot();
    if (root.empty()) return names;
    std::error_code error;
    const std::filesystem::directory_iterator end;
    for (std::filesystem::directory_iterator it(std::filesystem::path(root) / "music", error); it != end; it.increment(error)) {
        if (it->is_directory(error)) names.insert(it->path().filename().string());
    }
    return names;
}

std::string readAsset(std::string_view path) {
    if (const auto* entry = stageArchiveEntry(path); entry && !entry->width) return readStageRange(*entry);
    return readResource(path, false);
}
bool hasAsset(std::string_view path) { return stageArchiveEntry(path) || assetExists(path, false); }
std::string readExternalAsset(std::string_view path) { return readResource(path, true); }
bool hasExternalAsset(std::string_view path) { return assetExists(path, true); }

std::string readSave(std::string_view name) { return readFile(SDL_IOFromFile(savePath(name).c_str(), "rb")); }

void writeSave(std::string_view name, std::string_view contents) {
    auto path = savePath(name);
    auto temp = path + ".tmp";
    if (SDL_SaveFile(temp.c_str(), contents.data(), contents.size())) {
        if (std::rename(temp.c_str(), path.c_str()) != 0) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Could not replace %s", path.c_str());
        }
    }
}

} // namespace sdvx
