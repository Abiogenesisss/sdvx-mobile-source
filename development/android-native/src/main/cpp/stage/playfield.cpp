#include "stage/internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numbers>

namespace sdvx {

using namespace stage_detail;

namespace {
constexpr float laneBottom = laneHeight * (1 + laneBackDepth);
constexpr float playfieldMaskBottom = laneHeight * (1 + playfieldMaskBackDepth);
constexpr double previewBeatMs = 60000. / 130, previewLoopMs = 16 * previewBeatMs;
constexpr std::array<float, 6> buttonX{183, 318, 452, 588, 251, 520};
// GameJudgeBombView uses its own six note-space anchors at 1808d4440.
constexpr std::array<float, 6> hitAnchors{-.267f,-.089f,.089f,.267f,-.176f,.176f};
constexpr std::array<std::string_view, 6> beamAnimations{
    "beam_01", "beam_02", "beam_03", "beam_04", "beam_02", "beam_03"
};
constexpr std::array<float, 6> beamAnchors{-.265f, -.09f, .09f, .265f, -.175f, .18f};
// TumamiRenderer (2026101300, 1804533b0): centers span 0.815 of
// the lane and the textured ribbon extends 0.0925 on either side.
// These are lane-space dimensions, before perspective projection.
constexpr float laserRadius = laneWidth * .0925f;
constexpr float laserX(float position) { return laneWidth * (.0925f + .815f * position); }
constexpr std::array<Color, 4> laserColors{{{.29f, .90f, 1}, {1, .35f, .83f}, {.48f, 1, .52f}, {1, .87f, .40f}}};

struct PlayfieldMask {
    std::array<Vec2, 20> points{};
    size_t count = 0;

    static PlayfieldMask project(const Projection& camera) {
        // The six faces at 18045120a and 1804c7e96 share these eight vertices.
        // Clip edges at the camera plane before taking the silhouette.
        std::array<Render::Projected, 8> vertices;
        for (size_t index = 0; index < vertices.size(); ++index) {
            const float x = (index & 1 ? 3.5f : -2.5f) * laneWidth;
            const float y = index & 2 ? playfieldMaskBottom : 0.f;
            const float height = index & 4 ? .01f : -.01f;
            vertices[index] = camera.project(x, y, 0, height);
        }
        std::array<Vec2, 20> projected;
        size_t projectedCount = 0;
        const auto append = [&](Render::Projected point) {
            projected[projectedCount++] = {point.x / point.w, point.y / point.w};
        };
        constexpr float nearPlane = 1.f;
        for (size_t index = 0; index < vertices.size(); ++index) {
            const auto from = vertices[index];
            if (from.w >= nearPlane) append(from);
            for (const size_t bit : {1u, 2u, 4u}) {
                if (index & bit) continue;
                const auto to = vertices[index | bit];
                if ((from.w < nearPlane) == (to.w < nearPlane)) continue;
                const float t = (nearPlane - from.w) / (to.w - from.w);
                append({std::lerp(from.x, to.x, t), std::lerp(from.y, to.y, t), nearPlane});
            }
        }
        auto input = std::span{projected}.first(projectedCount);
        std::ranges::sort(input, [](Vec2 a, Vec2 b) { return a.x == b.x ? a.y < b.y : a.x < b.x; });
        const auto unique = std::ranges::unique(input, [](Vec2 a, Vec2 b) { return a.x == b.x && a.y == b.y; });
        input = input.first(unique.begin() - input.begin());
        if (input.size() < 3) return {};
        const auto turn = [](Vec2 a, Vec2 b, Vec2 c) {
            return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        };
        std::array<Vec2, 40> hull;
        size_t count = 0;
        for (const auto point : input) {
            while (count > 1 && turn(hull[count - 2], hull[count - 1], point) <= 0) --count;
            hull[count++] = point;
        }
        const size_t upper = count;
        for (size_t index = input.size() - 1; index-- > 0;) {
            const auto point = input[index];
            while (count > upper && turn(hull[count - 2], hull[count - 1], point) <= 0) --count;
            hull[count++] = point;
        }
        PlayfieldMask mask;
        mask.count = count - 1;
        std::copy_n(hull.begin(), mask.count, mask.points.begin());
        return mask;
    }

    std::span<const Vec2> polygon() const { return std::span{points}.first(count); }
};

void drawLaneSurface(Render& render, const Projection& projection, Color tint, Color background, float offset = 0) {
    // The separate LANECLEARCOL quad uses the stationary geometry at 1804ca050.
    const float first = std::max(0.f, offset), last = std::min(laneBottom, laneBottom + offset);
    const float band = std::clamp(laneHeight + offset, first, std::max(first, last));
    const Color rearTint{tint.r * .9f, tint.g * .9f, tint.b * .9f, tint.a};
    for (int half : {-1, 1}) {
        const float left = half < 0 ? 0.f : laneWidth / 2;
        const float right = left + laneWidth / 2;
        const float u = half < 0 ? 0.f : .5f;
        if (background.a > 0) {
            // During camera cues the rear edge can cross the camera plane.
            // Keep homogeneous coordinates so it clips with the lane texture.
            render.projected({}, projection.quad(left, right, 0, laneBottom, half), background);
        }
        if (first < band)
            render.projected("stage/lane.png", projection.quad(left, right, first, band, half),
                tint, Transparent, Blend::Alpha, {}, {u, (first - offset) / laneBottom, .5f, (band - first) / laneBottom});
        if (band < last)
            render.projected("stage/lane.png", projection.quad(left, right, band, last, half),
                rearTint, Transparent, Blend::Alpha, {}, {u, (band - offset) / laneBottom, .5f, (last - band) / laneBottom});
    }
}

void drawLaneNote(Render& render, const Projection& projection, int button, std::string_view texture,
                  float top, float bottom) {
    const float first = std::max(0.f, top), last = std::min(laneHeight, bottom);
    if (last <= first) return;
    const float half = button >= 4 ? 130 : 65, x = buttonX[button];
    const int side = button < 2 || button == 4 ? -1 : 1;
    render.projected(texture, projection.quad(x - half, x + half, first, last, side),
        White, Transparent,
        Blend::Alpha, {}, {0, (first - top) / (bottom - top), 1, (last - first) / (bottom - top)});
}

void drawLaneMeasure(Render& render, const Projection& projection, float y, double speed) {
    // 18044f8a0 draws a speed-dependent glow on XZ and a .008-high line in XY.
    constexpr auto texture = "stage/line_01_shou.png";
    const float glowDepth = .005f + .03f * static_cast<float>(std::max(0., (speed - 1) / 9));
    for (int half : {-1, 1}) {
        const float left = half < 0 ? 0.f : laneWidth / 2;
        const float right = left + laneWidth / 2;
        const float inset = laneWidth * .02f;
        render.projected(texture, projection.quad(left + (half < 0 ? inset : 0),
            right - (half > 0 ? inset : 0), y - glowDepth * laneHeight, y + .0004f * laneHeight, half),
            White, Transparent, Blend::Add, {}, {half < 0 ? .1f : .3f, .7f, .2f, .1f});
        render.projected(texture, {
            projection.project(left, y, half, .008f), projection.project(right, y, half, .008f),
            projection.project(right, y, half), projection.project(left, y, half)
        }, White, Transparent, Blend::Add, {}, {half < 0 ? 0.f : .5f, 0, .5f, 1});
    }
}

std::string_view beamLabel(int result, bool sCritical) {
    if (result < 2 || result > 8) return {};
    if (result == 2 || result == 8) return "beam_near";
    // GameLaneView 1804c9370 maps the inner windows to CRITICAL in normal mode.
    if (sCritical && (result == 4 || result == 6)) return "beam_s_critical";
    return "beam_critical";
}

std::string_view buttonHitLabel(int result, bool sCritical) {
    if (result == 2 || result == 8) return "btn_near";
    if (result == 4 || result == 6) return sCritical ? "btn_scritical" : "btn_critical";
    if (result == 3 || result == 5 || result == 7) return "btn_critical";
    return "btn_error";
}
} // namespace

void Stage::Impl::drawPlayfield(double now, double time, const Projection& projection) {
    // 1804cccaf registers the output of GameSceneRenderer at priority 55.
    // Note, laser and beam priorities are local to that renderer.
    const bool ready = phase == Phase::Ready;
    // 1804c8730 passes the same -1.25 * LaneY / 1024 Z translation to
    // 1804c9c10 for the textured board and the lane_effect AFP.
    const float offset = ready ? 0.f : laneHeight * (1.25f * laneY.at(time) / 1024);
    drawLaneSurface(render, projection, laneColor, laneClearColor, offset);
    if (ready) return;
    const auto mask = PlayfieldMask::project(projection);
    render.setPlayfieldMask(mask.polygon());
    drawLane(projection, time, now, PlayfieldLayer::LaserUnderlay);
    const float far = laneHeight * (1 - .275f) + offset;
    const float near = laneHeight * (1 + .075f) + offset;
    // GameLaneView 1804c9920 applies LANECOL to the board and lane_effect.
    // Alpha-driven disappearances must fade the attached light with it.
    if (options.valkyrieEffect && laneColor.a > 0 && far < playfieldMaskBottom && near > 0) {
        for (int half : {-1, 1}) {
            const float left = half < 0 ? 0.f : laneWidth / 2;
            const float right = left + laneWidth / 2;
            render.afpOnPlane("button_hit", "lane_effect", "0", now - startedAt,
                {half < 0 ? 0.f : 384.f, 0, 384, 1500},
                {projection.project(left, far, half), projection.project(right, far, half),
                 projection.project(left, near, half)}, true, .9f * laneColor.a);
        }
    }
    drawLane(projection, time, now, PlayfieldLayer::LaneEffects);
    render.setPlayfieldMask(std::nullopt);
    drawLane(projection, time, now, PlayfieldLayer::FxHolds);
    drawLane(projection, time, now, PlayfieldLayer::FxHoldEffects);
    drawLane(projection, time, now, PlayfieldLayer::BtHoldEffects);
    drawLane(projection, time, now, PlayfieldLayer::Notes);
    render.setPlayfieldMask(mask.polygon());
    drawLane(projection, time, now, PlayfieldLayer::Lasers);
    render.setPlayfieldMask(std::nullopt);
}

void Stage::Impl::drawLane(const Projection& projection, double drawTime, double now, PlayfieldLayer layer) {
    const auto& chart = *playChart;
    if (layer == PlayfieldLayer::Lasers) {
        const Color tint{1, 1, 1, options.valkyrieEffect ? .75f : .95f};
        for (const auto& strip : laserStrips)
            render.projectedStrip(strip.path, strip.points, strip.uv, tint, Blend::Add, strip.glow);
        render.finishLaserGlow();
        return;
    }
    // HudSpeed (180444ff0) displays the target speed / 100. DrawRangeEx
    // (18014de40) uses 3640 - 240 scroll units in front of the clock.
    const auto speed = options.speed * 100 / chart.scrollBpm(options.constantSpeed);
    const auto origin = chart.scrollPosition(drawTime, options.constantSpeed);
    const auto span = 3400 / speed;
    const auto visibleUntil = chart.scrollTime(origin + span, options.constantSpeed);
    // 18045120a and 1804c7e96 set the local masks to z=1 through z=-.05.
    const auto laserNear = chart.scrollTime(origin - playfieldMaskBackDepth * span, options.constantSpeed);
    const auto noteY = [&](double ms) {
        return static_cast<float>((1 - (chart.scrollPosition(ms, options.constantSpeed) - origin) / span) * laneHeight);
    };
    if (layer == PlayfieldLayer::LaserUnderlay) {
        std::array<Projection, 2> laserProjections{projection, projection};
        for (int side = 0; side < 2; ++side) {
            if (laserPitch[side]) laserProjections[side] = {
                laserPitch[side]->at(drawTime), projection.radius, projection.shift, projection.cosine, projection.sine};
        }
        const Color shadowTint{0, 0, 0, options.valkyrieEffect ? .75f : .95f};
        laserStrips.clear();
        const auto first = std::ranges::lower_bound(laserGeometry, laserNear, {}, &LaserGeometry::furthestTail);
        const auto last = std::ranges::upper_bound(laserSuffixStart, visibleUntil) - laserSuffixStart.begin();
        for (auto index = first - laserGeometry.begin(); index < last; ++index) {
            const auto& laser = chart.lasers[index];
            if (laser.start.time > visibleUntil) continue;
            const auto& [trimStart, slamEnd, tailEnd, furthestTail, afterSlam] = laserGeometry[index];
            const bool slam = laser.slam();
            const double from = std::max({laserNear, laser.start.time, trimStart});
            const double to = std::min(visibleUntil, laser.end.time);
            if (slam ? tailEnd <= laserNear : from > to) continue;
            const auto& art = laserArt[laser.side];
            const auto& laserProjection = laserProjections[laser.side];
            const auto drawMesh = [&](const std::array<Vec2, 4>& strip, std::string_view texture = {}, Rect uv = {0,.4f,1,.2f}) {
                // TumamiNote uses the shared chart X axis through Morphing2.
                std::array<Render::Projected, 4> points;
                for (size_t i = 0; i < points.size(); ++i)
                    points[i] = laserProjection.project(strip[i].x, strip[i].y, 0, .01f);
                // Group 48 draws the black _h_off underlay. Groups 32
                // and 31 draw the laser color with the same mask.
                const bool body = texture.empty();
                const int state = body ? chart.laserMaterial(laser) : 0;
                render.projectedStrip(body ? laserArt[1].ribbon[2] : texture, points, uv, shadowTint, Blend::Alpha);
                laserStrips.push_back({points, body ? art.ribbon[state] : texture, uv,
                                       options.valkyrieEffect && body && state != 2});
            };
            if (laser.start.phraseHead && from == laser.start.time) {
                const float position = laser.start.position;
                const float x = laserX(position), y = noteY(from);
                constexpr float headLength = laneHeight * .1f;
                const float height = std::min(headLength, playfieldMaskBottom - y);
                if (height > 0) {
                    drawMesh({{{x-laserRadius,y},{x+laserRadius,y},{x-laserRadius,y+height},{x+laserRadius,y+height}}},
                        art.head, {0, .1f, 1, .9f * height / headLength});
                }
            }
            if (slam) {
                const float shift = laser.direction() > 0 ? -laneWidth * .001f : 0;
                const float a = laserX(laser.start.position) + shift;
                const float b = laserX(laser.end.position) + shift;
                const float c = laserX(afterSlam) + shift;
                const float nearY = noteY(laser.start.time), farY = noteY(slamEnd);
                const float r = laser.direction() < 0 ? laserRadius : -laserRadius;
                // 1804533b0 emits two corner triangles and the joining strip.
                // Rotating and stretching one rectangle loses these joins.
                if (slamEnd > laserNear) {
                    drawMesh({{{a+r,farY},{a+r,farY},{a-r,nearY},{a+r,nearY}}});
                    drawMesh({{{c-r,farY},{c+r,farY},{b-r,nearY},{b-r,nearY}}});
                    drawMesh({{{c+r,farY},{b-r,nearY},{a+r,farY},{a-r,nearY}}});
                }
                const auto tailFrom = std::max(slamEnd, laserNear);
                const auto tailTo = std::min(tailEnd, visibleUntil);
                if (tailFrom < tailTo) {
                    const float x = laserX(laser.end.position);
                    drawMesh({{{x-laserRadius,noteY(tailTo)},{x+laserRadius,noteY(tailTo)},
                               {x-laserRadius,noteY(tailFrom)},{x+laserRadius,noteY(tailFrom)}}});
                }
                continue;
            }
            const float fromY = noteY(from), toY = noteY(to);
            if (fromY - toY < .25f) continue;
            const auto near = laser.positionAt(chart.tickAt(from));
            const auto far = laser.positionAt(chart.tickAt(to));
            drawMesh({{{laserX(far)-laserRadius,toY},{laserX(far)+laserRadius,toY},
                       {laserX(near)-laserRadius,fromY},{laserX(near)+laserRadius,fromY}}});
        }
        return;
    }
    if (layer == PlayfieldLayer::LaneEffects) {
        for (size_t i = 0; i < beamAnimations.size(); ++i) {
            const double elapsed = now - feedbackAt[i];
            const auto label = beamLabel(chart.feedback(i), options.sCritical);
            const auto animation = beamAnimations[i];
            if (feedbackAt[i] < 0 || label.empty() || elapsed >= render.afpDuration("beam", animation, label)) continue;
            const bool fx = i >= 4;
            const int half = i < 2 || i == 4 ? -1 : 1;
            // GameLaneView 1804c5fb0 crops each beam in a quarter-scale AFP
            // atlas, then places its quad in XZ (1804d6600). 1804c8730
            // updates its split offset and sets the near depth to -.1.
            const int slot = static_cast<int>(i) + 1;
            const int cropStart = ((fx ? 426 : 21) - 135 * slot) / 4;
            const int cropEnd = (135 * slot - (fx ? 1060 : 655)) / 4;
            const float depth = fx ? .5f : 1.f;
            const Rect crop{-4.f * cropStart, 0, 768.f + 4 * (cropStart + cropEnd), 1500};
            const float x = (.5f + beamAnchors[i]) * laneWidth;
            const float radius = laneWidth * (fx ? .35f : .175f) * .5f;
            const float far = laneHeight * (1 - depth + laneBackDepth);
            render.afpOnPlane("beam", animation, label, elapsed, crop, {
                projection.project(x - radius, far, half),
                projection.project(x + radius, far, half),
                projection.project(x - radius, laneBottom, half)
            }, false, fx ? .4f : 1.f);
        }
        for (auto bar = std::lower_bound(chart.barLines.begin(), chart.barLines.end(), drawTime);
             bar != chart.barLines.end() && *bar <= visibleUntil; ++bar)
            drawLaneMeasure(render, projection, noteY(*bar), options.speed);
        return;
    }
    if (layer == PlayfieldLayer::FxHolds || layer == PlayfieldLayer::Notes) {
        const auto firstNote = std::lower_bound(noteTailMax.begin(), noteTailMax.end(), drawTime - 100) - noteTailMax.begin();
        const double judgeTime = stageJudgeTime(clock, options.judgmentOffset);
        const float noteHalfDepth = laneHeight * (scene.extendedNoteDepth() ? .012f : .008f);
        for (size_t i = firstNote; i < chart.notes.size(); ++i) {
            const auto& note = chart.notes[i];
            if (note.start > visibleUntil) break;
            if (note.judged || note.end < drawTime - 100) continue;
            const bool fx = note.button >= 4;
            if ((fx && note.longNote) != (layer == PlayfieldLayer::FxHolds)) continue;
            const float y = noteY(note.start);
            const float top = note.longNote ? noteY(note.end) : y - noteHalfDepth, bottom = y + noteHalfDepth;
            auto texture = fx ? "stage/notes_FX_chip.png" : "stage/notes_BT_chip.png";
            if (note.longNote) {
                // 1804b08d0 alternates lp and onlp during contact, with separate offlp art after a miss or release.
                const auto pulse = static_cast<int64_t>(now) / (fx ? 50 : 75);
                if (note.active && (pulse & 1) == 0)
                    texture = fx ? "stage/notes_FX_long_onlp.png" : "stage/notes_BT_long_onlp.png";
                else if (!note.active && judgeTime >= note.start)
                    texture = fx ? "stage/notes_FX_long_offlp.png" : "stage/notes_BT_long_offlp.png";
                else
                    texture = fx ? "stage/notes_FX_long_lp.png" : "stage/notes_BT_long_lp.png";
            }
            drawLaneNote(render, projection, note.button, texture, top, bottom);
        }
        return;
    }
    // LaneView registers FX ground AFP at local p37 and BT ground AFP at p35.
    {
        for (size_t i = 0; i < holdEffects.size(); ++i) {
            const auto& hold = holdEffects[i];
            const bool held = hold.started >= 0;
            const double started = held ? hold.started : hold.released;
            if (started < 0) continue;
            const bool fx = i >= 4;
            if (fx != (layer == PlayfieldLayer::FxHoldEffects)) continue;
            const auto animation = fx ? "ef_FX_long" : "ef_BT_long";
            const auto intro = render.afpDuration("button_hit", animation, "FX_in");
            const double elapsed = now - started;
            const bool loop = held && elapsed >= intro;
            const auto clip = loop ? "FX_loop" : held ? "FX_in" : "FX_out";
            const double time = loop ? elapsed - intro : elapsed;
            if (!held && time >= render.afpDuration("button_hit", animation, clip)) continue;

            // 1804c5fb0 / 1804c8730 give the held effects their own XZ quads across the judge line.
            const float x = (.5f + beamAnchors[i]) * laneWidth;
            const float radius = laneWidth * (fx ? .35f : .145f) * .5f;
            const float origin = fx ? -.09f : -.045f;
            const float depth = fx ? .30f : .15f;
            const float near = laneHeight * (1 - origin);
            const float far = laneHeight * (1 - origin - depth);
            const int half = i < 2 || i == 4 ? -1 : 1;
            const auto size = render.afpSize("button_hit", animation, clip);
            render.afpOnPlane("button_hit", animation, clip, time, {0, 0, size.x, size.y}, {
                projection.project(x - radius, far, half),
                projection.project(x + radius, far, half),
                projection.project(x - radius, near, half)
            }, loop);
        }
    }
}

Color Stage::Impl::color(int side) const {
    const auto index = side == 0 ? options.leftColor : options.rightColor;
    return index == side ? White : laserColors[std::clamp(index, 0, 3)];
}

void Stage::Impl::drawConsole(double now, const Projection& projection, double drawTime, ConsoleLayer layer) {
    const auto& chart = *playChart;
    const auto c = projection.cosine, s = projection.sine;
    constexpr Rect controls{-60, consoleY + 150, 1200, 600};
    std::array<double, 2> noticeElapsed{-1, -1};
    const bool playing = phase != Phase::Ready;
    const bool drawControls = layer == ConsoleLayer::ButtonsAndKnobs;
    const bool drawLaserHits = layer == ConsoleLayer::LaserHits;
    if (playing && (drawControls || drawLaserHits)) {
        const auto first = std::lower_bound(chart.laserStarts.begin(), chart.laserStarts.end(), drawTime,
            [](const auto& notice, double time) { return notice.second < time; });
        const double lead = drawTime + laserNoticeLeadMs;
        for (auto it = first; it != chart.laserStarts.end() && it->second <= lead; ++it) {
            const auto [side, time] = *it;
            if (noticeElapsed[side] < 0) noticeElapsed[side] = lead - time;
        }
    }
    render.pushTransform({c,-s,Width*.5f*(1-c)+rotationY*s,
                          s,c,rotationY*(1-c)-Width*.5f*s});
    constexpr Rect consoleBounds{-360, consoleY, 1800, 900};
    const double elapsed = lastFrame < 0 ? 0 : now - startedAt;
    if (layer == ConsoleLayer::JudgeLine)
        render.afp("game_nemsys", "hantei_line", "0", elapsed, false, consoleBounds, console->art);
    if (layer == ConsoleLayer::Body)
        render.afp("game_nemsys", "io", "io_in", 0, false, consoleBounds, console->art);
    if (drawControls) {
        for (int i = 0; i < 6; ++i) {
            const auto& animation = console->buttons[i];
            if (hitAt[i] >= 0 && now - hitAt[i] < render.afpDuration("stage_buttons", animation, "btn_hit")) {
                render.afp("stage_buttons", animation, "btn_hit", now - hitAt[i], false, controls);
            } else if (buttons[i] || (options.autoPlay && chart.holding(i))) {
                render.afp("stage_buttons", animation, "btn_push", 0, false, controls);
            }
        }
    }
    if (playing && drawControls) {
        // The NEMSYS view (18043a570, 18043b230) has its own two AFPs.
        // Keep the control light in console space as the laser moves.
        for (int side = 0; side < 2; ++side) {
            const auto& fx = laserFx[side];
            const auto& animation = console->knobs[side];
            const double start = fx.heldAt >= 0 ? fx.heldAt : fx.turnedAt;
            const double elapsed = now - start;
            const double enter = render.afpDuration("stage_buttons", animation, "vol_hit_in");
            if (start >= 0 && elapsed < enter) {
                render.afp("stage_buttons", animation, "vol_hit_in", elapsed, false, controls);
            } else if (fx.heldAt >= 0) {
                render.afp("stage_buttons", animation, "vol_loop", elapsed - enter, true, controls);
            } else if (noticeElapsed[side] >= 0) {
                render.afp("stage_buttons", animation, "vol_notice", noticeElapsed[side], true, controls);
            }
        }
    }
    if (playing && layer == ConsoleLayer::ButtonHits) {
        const Projection flat{projection.pitch, projection.radius, projection.shift, 1, 0};
        const auto in = options.sCritical ? "btnS_in" : "btn_in";
        const auto loop = options.sCritical ? "btnS_loop" : "btn_loop";
        const auto out = options.sCritical ? "btnS_out" : "btn_out";
        const auto inMs = render.afpDuration("button_hit", "ef_btn_all", in);
        for (int i = 0; i < 6; ++i) {
            const auto& hold = holdEffects[i];
            auto clip = buttonHitLabel(chart.feedback(i), options.sCritical);
            double started = feedbackAt[i];
            bool looping = false;
            if (hold.started >= 0) {
                looping = now - hold.started >= inMs;
                clip = looping ? loop : in;
                started = hold.started + (looping ? inMs : 0);
            } else if (hold.released >= 0 && hold.released >= started) {
                clip = out;
                started = hold.released;
            }
            const double elapsed = now - started;
            if (started < 0 || (!looping && elapsed >= render.afpDuration("button_hit", "ef_btn_all", clip))) continue;
            const auto anchor = flat.point((.5f + hitAnchors[i]) * laneWidth, laneHeight, hitAnchors[i] < 0 ? -1 : 1);
            render.afp("button_hit", "ef_btn_all", clip, elapsed, looping,
                       {anchor.x - 360, anchor.y - 200, 720, 400});
        }
    }
    render.popTransform();
    if (!playing) return;
    if (drawLaserHits || layer == ConsoleLayer::LaserCursor) {
        const double judgmentTime = (options.autoPlay ? clock : stageJudgeTime(clock, options.judgmentOffset) - 12)
            + (phase == Phase::Ending ? now - phaseAt : 0);
        for (int side = 0; side < 2; ++side) {
            const auto cursor = chart.cursorForDraw(side, drawTime);
            const auto& fx = laserFx[side];
            const auto effect = [&](std::string_view name, std::string_view clip, double elapsed, float at, bool loop) {
                if (elapsed < 0 || (!loop && elapsed >= render.afpDuration("laser_effect", name, clip))) return;
                const auto anchor = projection.point(laserX(at), laneHeight, 0);
                const auto size = render.afpSize("laser_effect", name, clip);
                constexpr float scale = .65f;
                render.afp("laser_effect", name, clip, elapsed, loop,
                    {anchor.x - size.x * scale / 2, anchor.y - size.y * scale / 2, size.x * scale, size.y * scale});
            };
            const auto hold = laserArt[side].holdEffect;
            if (drawLaserHits && cursor && fx.heldAt >= 0)
                effect(hold, hold.starts_with("ef_vol_") ? "loop" : "0", now - fx.heldAt, *cursor, true);
            const auto& exit = chart.laserExit(side);
            if (drawLaserHits && exit.time >= 0)
                effect(laserReleaseEffects[side], "0", judgmentTime - exit.time, exit.position, false);
            const auto& corner = chart.laserCorner(side);
            if (drawLaserHits && corner.time >= 0) {
                const auto name = laserCornerEffects[side][corner.direction + 1];
                const double elapsed = judgmentTime - corner.time;
                if (elapsed >= 0 && elapsed < render.afpDuration("laser_effect", name, "0")) {
                    const auto anchor = projection.point(laserX(corner.position), laneHeight, 0);
                    const auto size = render.afpSize("laser_effect", name, "0");
                    const float x = anchor.x - c * size.x / 2 + s * size.y / 2;
                    const float y = anchor.y - s * size.x / 2 - c * size.y / 2;
                    render.afpOnPlane("laser_effect", name, "0", elapsed, {0, 0, size.x, size.y},
                        {{{x, y, 1}, {x + c * size.x, y + s * size.x, 1}, {x - s * size.y, y + c * size.y, 1}}});
                }
            }
            if (drawLaserHits && fx.turn) {
                // GameJudgeTumamiBombView dispatches these HG layers together.
                // 180435710 supplies their pivots. 180436bb0 moves the curve
                // and dust over 0.4 s using the two original interpolators.
                constexpr std::array<Vec2, 3> pivots{{{215,520}, {750,920}, {214,522}}};
                const double elapsed = std::max(0., now - fx.turnedAt);
                const float phase = static_cast<float>(std::min(elapsed / 400., 1.));
                const float radians = phase * std::numbers::pi_v<float> / 2;
                const float start = fx.turn->start.position;
                const float direction = static_cast<float>(fx.turn->direction());
                const std::array positions{
                    start + direction * 2 * fx.turn->range() * std::sin(radians),
                    .5f,
                    std::lerp(start, fx.turn->end.position, 1 - std::cos(radians))
                };
                const float flip = -direction;
                for (size_t index = 0; index < pivots.size(); ++index) {
                    const auto name = laserArt[side].slamEffects[index];
                    if (elapsed >= render.afpDuration("laser_effect", name, "0")) continue;
                    const auto anchor = projection.point(laserX(positions[index]), laneHeight, 0);
                    const auto size = render.afpSize("laser_effect", name, "0");
                    const auto corner = [&](float x, float y) {
                        x = (x - pivots[index].x) * flip;
                        y -= pivots[index].y;
                        return Render::Projected{anchor.x + c*x - s*y, anchor.y + s*x + c*y, 1};
                    };
                    render.afpOnPlane("laser_effect", name, "0", elapsed, {0, 0, size.x, size.y},
                                      {corner(0, 0), corner(size.x, 0), corner(0, size.y)});
                }
            }
            if (!cursor || drawLaserHits) continue;
            const auto p = projection.point(laserX(*cursor), laneHeight, 0);
            // Event 7 toggles visibility. The AFP instance advances while hidden.
            if (fx.heldAt >= 0) {
                const auto name = laserCriticalEffects[side];
                const auto size = render.afpSize("laser_effect", name, "0");
                const float x = p.x - c * size.x / 2 + s * size.y / 2;
                const float y = p.y - s * size.x / 2 - c * size.y / 2;
                render.afpOnPlane("laser_effect", name, "0", now - startedAt, {0, 0, size.x, size.y},
                    {{{x, y, 1}, {x + c * size.x, y + s * size.x, 1}, {x - s * size.y, y + c * size.y, 1}}}, true);
            }
            const auto size = render.imageSize(cursorTexture[side]);
            const auto width = 76 * size.x / std::max(1.f, size.y);
            render.image(cursorTexture[side], {p.x - width / 2, p.y - 52, width, 76}, color(side));
        }
    }
    if (!drawLaserHits) return;
    for (int side = 0; side < 2; ++side) {
        const double elapsed = noticeElapsed[side];
        if (elapsed < 0) continue;
        const auto duration = render.afpDuration("laser_notice", notices[side], "0");
        render.afp("laser_notice", notices[side], "0", std::min(elapsed, std::max(0.0, duration - .01)));
    }
}

void Stage::Impl::drawTouchButtons() {
    constexpr float textureSize = 1254;
    constexpr Rect notePixels{134, 131, 987, 991}, fxPixels{32, 456, 1191, 353};
    // Keep the approved FX face and clip the residual checkerboard outside its outline.
    constexpr std::array fxOutline{Vec2{104, 458}, Vec2{1220, 458}, Vec2{1220, 744},
                                   Vec2{1157, 807}, Vec2{33, 807}, Vec2{33, 528}};
    for (int button = BTA; button <= FXR; ++button) {
        const bool fx = button >= FXL;
        const bool mirrored = fx ? button == FXR : button < BTC;
        const bool pressed = buttons[button];
        const float inset = pressed ? 8.f : 4.f;
        const auto key = touchKeys[button];
        const Rect face{key.x + inset, key.y + inset, key.w - 2 * inset, key.h - 2 * inset};
        const auto pixels = fx ? fxPixels : notePixels;
        const Rect uv{(pixels.x + (mirrored ? pixels.w : 0.f)) / textureSize, pixels.y / textureSize,
                      (mirrored ? -pixels.w : pixels.w) / textureSize, pixels.h / textureSize};
        const Color tint = pressed ? Color{.8f, .8f, .8f} : White;
        const float right = face.x + face.w, bottom = face.y + face.h;
        if (!fx) {
            render.quad(touchNoteFace, {Vec2{face.x, face.y}, Vec2{right, face.y},
                                       Vec2{right, bottom}, Vec2{face.x, bottom}},
                        tint, Transparent, Blend::Alpha, uv);
            continue;
        }
        auto outline = fxOutline;
        for (auto& point : outline) {
            const float x = (point.x - pixels.x) / pixels.w;
            point = {face.x + (mirrored ? 1.f - x : x) * face.w,
                     face.y + (point.y - pixels.y) / pixels.h * face.h};
        }
        render.projectedStrip(touchFxFace, {Render::Projected{face.x, face.y, 1}, Render::Projected{right, face.y, 1},
                                           Render::Projected{face.x, bottom, 1}, Render::Projected{right, bottom, 1}},
                              uv, tint, Blend::Alpha, false, outline);
    }
}

void LanePreview::update(double positionMs) {
    if (previousPosition - positionMs > previewLoopMs / 2) ++cycles;
    previousPosition = positionMs;
    timeMs = cycles * previewLoopMs + positionMs;
}

void LanePreview::press(int button, double now, double inputAt, const PlayOptions& options) {
    const double time = stageJudgeTime(timeMs - std::max(0.0, now - inputAt), options.judgmentOffset);
    const int beat = static_cast<int>(std::lround((time / previewBeatMs - button) / 4)) * 4 + button;
    if (beat < 0 || hits[button].beat == beat) return;
    const double offset = beat * previewBeatMs - time;
    const float delta = static_cast<float>(-offset / 1000);
    // The 180384550 generator feeds the original BT chip class (1804b2240).
    constexpr std::array<std::pair<float, int>, 8> windows{{
        {-.2333333343f, 1}, {-.1333333254f, 2}, {-.0416666642f, 3}, {-.0208333321f, 4},
        {0, 6}, {.0208333358f, 7}, {.0416666679f, 8}, {.1333333403f, 10}
    }};
    int judgment = 0;
    for (const auto& [from, result] : windows) {
        if (delta < from) break;
        judgment = result;
    }
    if (judgment > 0 && judgment != judgmentMiss) hits[button] = {beat, judgment, inputAt, offset};
}

void LanePreview::draw(Render& render, double now, const PlayOptions& options,
                       const std::array<bool, ButtonCount>& held) const {
    const Projection projection{defaultPitch, defaultRadius, 0, 1, 0};
    drawLaneSurface(render, projection, White, {0, 0, 0, 1});
    const double time = stageDrawTime(timeMs, options.displayOffset);
    const double span = 42500. / options.speed;
    const auto depth = [=](int beat) { return static_cast<float>((1 - (beat * previewBeatMs - time) / span) * laneHeight); };
    const int first = std::max(0, static_cast<int>(std::floor(time / previewBeatMs)));
    const int last = static_cast<int>(std::ceil((time + span) / previewBeatMs));
    // 180384550 generates one BT object per beat, in A–D order, and a line every four beats.
    for (int beat = first; beat <= last; ++beat) {
        const float y = depth(beat);
        const int button = beat % 4;
        if (hits[button].beat != beat)
            drawLaneNote(render, projection, button, "stage/notes_BT_chip.png", y - 13, y + 13);
        if (button == 0 && y >= 0 && y <= laneHeight) drawLaneMeasure(render, projection, y, options.speed);
    }
    const auto& skin = nemsysSkin(options.nemsys);
    Bindings art{{"io_main_i_eeb", skin.image}};
    const std::string suffix = skin.io == "v" ? "" : "_" + skin.io;
    if (!suffix.empty()) {
        art.emplace("io_front_v", "game_nemsys/io_front" + suffix + ".png");
        art.emplace("hantei_line_v", "game_nemsys/hantei_line_" + (skin.io == "i" ? "ii" : skin.io) + ".png");
    }
    constexpr Rect console{-360, consoleY, 1800, 900};
    render.afp("game_nemsys", "hantei_line", "0", 0, false, console, art);
    render.afp("game_nemsys", "io", "io_in", 0, false, console, art);
    const Hit* recent = nullptr;
    for (int button = BTA; button <= BTD; ++button) {
        const auto& hit = hits[button];
        const double elapsed = now - hit.at;
        if (hit.at >= 0 && elapsed < render.afpDuration("stage_buttons", std::string(lights[button]) + suffix, "btn_hit"))
            render.afp("stage_buttons", std::string(lights[button]) + suffix, "btn_hit", elapsed, false,
                       {-60, consoleY + 150, 1200, 600});
        else if (held[button])
            render.afp("stage_buttons", std::string(lights[button]) + suffix, "btn_push", 0, false,
                       {-60, consoleY + 150, 1200, 600});
        const auto clip = buttonHitLabel(hit.judgment, options.sCritical);
        if (hit.at >= 0 && elapsed < render.afpDuration("button_hit", "ef_btn_all", clip)) {
            const auto anchor = projection.point((.5f + hitAnchors[button]) * laneWidth, laneHeight, button < 2 ? -1 : 1);
            render.afp("button_hit", "ef_btn_all", clip, elapsed, false, {anchor.x - 360, anchor.y - 200, 720, 400});
        }
        if (hit.at >= 0 && elapsed < 750 && (!recent || hit.at > recent->at)) recent = &hit;
    }
    if (recent && options.timingPosition != 4) {
        const int result = recent->judgment;
        const bool near = result == 2 || result == 8;
        const bool critical = result == 3 || result == 7;
        const auto shows = [&](int style) { return style == 3 || (style > 0 && near) || (style == 2 && critical); };
        const bool direction = shows(options.cueStyle), value = shows(options.timingMsStyle);
        const bool early = recent->offset > 0;
        constexpr std::array<float, 4> offsets{0, 228, -489, -264};
        const float y = 1063 + offsets[options.timingPosition];
        const Color color = options.timingColor ? (early ? Color{1, .4f, .6f, 1} : Color{.4f, .6f, 1, 1}) : White;
        if (direction) render.text(early ? "EARLY" : "LATE", value ? 450 : 540, y, 26, color,
                                   TextAlign::Center, 0, TextFont::Display);
        if (value) {
            char text[24];
            std::snprintf(text, sizeof(text), "%+.1fms", recent->offset);
            render.text(text, direction ? 630 : 540, y, 26, color, TextAlign::Center, 0, TextFont::Display);
        }
    }
}

} // namespace sdvx
