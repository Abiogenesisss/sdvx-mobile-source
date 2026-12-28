#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

struct SDL_Window;
namespace Rml { class Context; }

namespace sdvx {

inline constexpr float Width = 1080;
inline constexpr float Height = 1920;

struct Vec2 { float x, y; };
struct Rect {
    float x, y, w, h;
    bool operator==(const Rect&) const = default;
};
struct Color {
    float r, g, b, a = 1;
    bool operator==(const Color&) const = default;
};
inline constexpr Color White{1, 1, 1, 1};
inline constexpr Color Transparent{0, 0, 0, 0};
inline constexpr Color ScoreLeadingZero{.28f, .28f, .28f, 1};
enum class Blend { Alpha, Add, Multiply };
enum class AfpTextures { None, Timeline, Clip };
enum class TextAlign { Left, Center, Right };
enum class TextFont { Body, Display, MaruGothicW4, Digital, TestMode, Korean, MaruGothicW4Fixed };
struct ImageBinding {
    std::string path;
    Rect sourceRect{};
    Rect targetRect{};
    Color tint = White;
    Color add = Transparent;
    ImageBinding() = default;
    ImageBinding(std::string value, Rect region = {}, Rect target = {}) : path(std::move(value)), sourceRect(region), targetRect(target) {}
    ImageBinding(const char* value, Rect region = {}) : path(value), sourceRect(region) {}
};
using Bindings = std::unordered_map<std::string, ImageBinding>;

class Render {
public:
    explicit Render(SDL_Window* window);
    ~Render();
    void resetGraphics();
    void begin();
    void end();
    void flush();
    void pushTransform(const std::array<float, 6>& affine);
    void popTransform();
    void setLandscape(bool landscape);
    bool displayReady(bool landscape) const;
    void captureImage(std::string_view name, int width, int height, const std::function<void()>& draw);
    void prepareStageLayer();
    void captureStageLayer(std::string_view name, const std::function<void()>& draw);
    void filterStageLayer(std::string_view source, std::string_view destination, const std::function<void()>& effect);
    void prepareCanvasCopy(std::string_view name);
    void copyCanvas(std::string_view name);
    void prepareTunnelNoise();
    void drawTunnelNoise(std::span<const std::byte> rows, int seed, const std::function<void()>& draw);
    void stagePostEffect(float chromatic, float radial, float distortion, bool crt);
    void stagePostEffect(float chromatic, float radial, float distortion, bool crt,
                         Vec2 center, float seconds, float scanline, float darkEdge);
    void stagePostEffect(float chromatic, float radial, float distortion, bool crt,
                         Vec2 center, float seconds, float scanline, float darkEdge, Vec2 offset);
    void stageColorConversion(int mode, float strength);
    void prepareStageColorConversion();
    void prepareStagePostEffect();
    void convertStageColor(std::string_view source, std::string_view destination, int mode, float strength);
    void stageNoise(std::span<const std::byte> rows, int seed);
    void stageLuminous(float strength, float renderMax, float renderAdd);
    Vec2 logical(float x, float y) const;
    void rect(Rect rect, Color color);
    void polygon(std::span<const Vec2> vertices, Color color, Blend blend = Blend::Alpha);
    void line(Vec2 a, Vec2 b, float width, Color color);
    Vec2 imageSize(std::string_view path);
    void queueImage(std::string_view path, bool stage = false);
    void image(std::string_view path, Rect bounds, Color color = White, Blend blend = Blend::Alpha);
    void quad(std::string_view path, const std::array<Vec2, 4>& corners, Color multiply = White,
              Color add = Transparent, Blend blend = Blend::Alpha, Rect uv = {0, 0, 1, 1});
    struct Projected { float x, y, w; };
    using ColorMatrix = std::array<float, 20>;
    struct TunnelVertex { Projected position; Vec2 uv; float alpha; };
    void tunnelMesh(std::string_view path, std::span<const TunnelVertex> triangles, float opacity);
    void projected(std::string_view path, const std::array<Projected, 4>& corners, Color multiply = White,
                   Color add = Transparent, Blend blend = Blend::Alpha,
                   std::span<const std::vector<Vec2>> masks = {}, Rect uv = {0, 0, 1, 1}, bool nearest = false,
                   std::array<float, 3> hsl = {});
    void projected(std::string_view path, const std::array<Projected, 4>& corners, Color multiply,
                   Color add, Blend blend, std::span<const std::vector<Vec2>> masks, Rect uv, bool nearest,
                   std::array<float, 3> hsl, const ColorMatrix* filter);
    void projectedStrip(std::string_view path, const std::array<Projected, 4>& strip, Rect uv,
                        Color color, Blend blend, bool glow = false, std::span<const Vec2> mask = {});
    void setPlayfieldMask(std::optional<std::span<const Vec2>> mask);
    void prepareLaserGlow();
    void finishLaserGlow();
    static const char* fontFamily(TextFont font);
    float textWidth(std::string_view value, float size, TextFont font);
    void text(std::string_view value, float x, float baseline, float size, Color color = White,
              TextAlign align = TextAlign::Left, float maxWidth = 0, TextFont font = TextFont::Body,
              int outlineWidth = 0, Color outlineColor = Transparent);
    void pushClip(Rect bounds);
    void popClip();
    Rect clipBounds() const;
    bool afp(std::string_view folder, std::string_view animation, std::string_view clip,
             double ms, bool loop = false, Rect bounds = {0, 0, Width, Height},
             const Bindings& bindings = {});
    bool afpOnPlane(std::string_view folder, std::string_view animation, std::string_view clip,
                    double ms, Rect source, const std::array<Projected, 3>& plane,
                    bool loop = false, float opacity = 1);
    double afpDuration(std::string_view folder, std::string_view animation, std::string_view clip);
    Vec2 afpSize(std::string_view folder, std::string_view animation, std::string_view clip);
    struct AfpAnchor { Vec2 position; float opacity; };
    AfpAnchor afpAnchor(std::string_view folder, std::string_view animation, std::string_view clip,
                        std::string_view instance);
    void prefetchAfp(std::string_view folder, std::string_view animation, std::string_view clip, bool textures = false);
    void prefetchAfp(std::string_view folder, std::string_view animation, std::string_view clip, AfpTextures textures);
    void queueAfp(std::string_view folder, std::string_view animation, std::string_view clip);
    void queueStageAfp(std::string_view folder, std::string_view animation, std::string_view clip);
    bool stageImagesReady() const;
    void prepareStageImages();
    void releaseStageImages();
    void releaseStageData();
    void queueAfpData(std::span<const std::string_view> folders, std::string_view extra = {});
    bool afpDataReady();
    Rml::Context* ui();
    void drawUi(bool changed);

private:
    void drawStageColorConversion(unsigned int texture, int mode, float strength);
    unsigned int stagePostSource();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sdvx
