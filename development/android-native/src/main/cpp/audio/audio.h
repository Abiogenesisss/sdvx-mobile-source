#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace sdvx {

inline constexpr int SampleRate = 48000;

struct MegamixBlock;

class Audio {
public:
    using Dsp = void (*)(void*, float*, int, int64_t);
    Audio();
    ~Audio();
    bool prepareMusic(std::string_view path, bool loop = false, float gain = 1);
    bool prepareMusicData(std::string_view path, std::shared_ptr<const std::string> bytes,
                          bool loop = false, float gain = 1);
    bool prepareMegamix(std::shared_ptr<const MegamixBlock> intro, double durationMs);
    bool queueMegamix(std::shared_ptr<const MegamixBlock> next, double durationMs);
    void lockMusic(bool lock);
    void startMusic();
    bool playMusic(std::string_view path, bool loop = false, float gain = 1, uint64_t loopStartFrame = 0);
    void pauseMusic();
    void stopMusic();
    double positionMs() const;
    double durationMs() const;
    bool musicEnded() const;
    void setDsp(Dsp process = nullptr, void* context = nullptr);
    void sfx(std::string_view path, float gain = 1, int simultaneous = 8, double offsetMs = 0);
    void prepareSample(std::string_view path, int simultaneous = 8);
    void stopSample(std::string_view path);
    void startEffectLoop(std::string_view path, float gain, uint64_t loopStartBytes = 0);
    void stopEffectLoop();
    void setGain(float gain);
    void setNarrationEnabled(bool enabled);
    struct Voice;
    static std::shared_ptr<const Voice> prepareVoice(std::string_view path, float gain);
    void announce(const Voice& voice);
    void announce(std::string_view path, bool interrupt = true);
    void announce(std::string_view path, bool interrupt, float gain);
    void stopNarration();
    bool narrating() const;
    bool previewReady(std::string_view path, bool external);
    bool preview(std::string_view path, float gain = 1, bool loop = false, bool external = false);
    double previewPositionMs() const;
    void stopPreview(bool restoreMusic = false);
    void updatePreview();
    bool suspend(bool paused);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sdvx
