#pragma once

namespace sdvx::shaders {

inline constexpr char glowVertex[] = R"(
            out vec2 uv;
            void main() {
                uv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
                gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
            }
        )";

inline constexpr char glowBlur[] = R"(
            precision highp float;
            in vec2 uv;
            uniform sampler2D input0, input1;
            uniform vec2 texel;
            uniform bool combine;
            layout(location=0) out vec4 output0;
            layout(location=1) out vec4 output1;

            vec3 weightedBlur(sampler2D image, vec2 direction, float coc) {
                if (coc == 0.0) return vec3(0.0);
                vec2 step = direction * texel * coc;
                vec3 rgb = vec3(0.0);
                float weight = 0.0;
                for (int i = 0; i < 4; ++i) {
                    vec4 pixel = texture(image, uv + (float(i) + 0.5) * step);
                    rgb += pixel.rgb * pixel.a;
                    weight += pixel.a * pixel.a;
                }
                return weight > 0.0 ? rgb * (coc / weight) : vec3(0.0);
            }

            void main() {
                const vec2 right = vec2(0.8660254, 0.5);
                float coc = texture(input0, uv).a;
                if (combine) {
                    // Both MRT outputs carry the same CoC.
                    vec3 vertical = weightedBlur(input0, right, coc);
                    vec3 diagonal = weightedBlur(input1, vec2(-right.x, right.y), coc);
                    output0 = vec4((vertical + diagonal) * 0.5, 1.0);
                } else {
                    vec3 vertical = weightedBlur(input0, vec2(0.0, -1.0), coc);
                    vec3 diagonal = weightedBlur(input0, right, coc);
                    output0 = vec4(clamp(vertical, 0.0, 1.0) * coc, coc);
                    output1 = vec4(clamp(diagonal + vertical, 0.0, 1.0) * coc, coc);
                }
            }
        )";

inline constexpr char glowComposite[] = R"(
            precision highp float;
            in vec2 uv;
            uniform sampler2D input0, input1, input2;
            uniform float gain;
            out vec4 outputColor;
            void main() {
                vec3 rgb = texture(input0, uv).rgb + texture(input1, uv).rgb + texture(input2, uv).rgb;
                outputColor = vec4(clamp(rgb, 0.0, 1.0) * gain, 1.0);
            }
        )";

inline constexpr char spriteVertex[] = R"(
            #if INSTANCED
            layout(location=0) in vec3 position0;
            layout(location=1) in vec3 position1;
            layout(location=2) in vec3 position2;
            layout(location=3) in vec3 position3;
            layout(location=4) in vec4 uvClip0;
            layout(location=5) in vec4 uvClip1;
            layout(location=6) in vec4 uvClip2;
            layout(location=7) in vec4 uvClip3;
            layout(location=8) in vec4 instanceMultiply;
            layout(location=9) in vec4 instanceAdd;
            flat out vec4 multiplyColor;
            flat out vec4 addColor;
            #else
            layout(location=0) in vec3 xyw;
            layout(location=1) in vec2 uv;
            layout(location=2) in vec2 clipZAndAlpha;
            #endif
            out vec2 tex;
            out float vertexAlpha;
            uniform vec2 canvasSize;
            void main() {
                #if INSTANCED
                int corner = gl_VertexID < 3 ? gl_VertexID : gl_VertexID == 3 ? 0 : gl_VertexID - 2;
                vec3 xyw = corner == 0 ? position0 : corner == 1 ? position1 : corner == 2 ? position2 : position3;
                vec4 attributes = corner == 0 ? uvClip0 : corner == 1 ? uvClip1 : corner == 2 ? uvClip2 : uvClip3;
                vec2 uv = attributes.xy;
                vec2 clipZAndAlpha = attributes.zw;
                multiplyColor = instanceMultiply;
                addColor = instanceAdd;
                #endif
                gl_Position = vec4(xyw.x * 2.0 / canvasSize.x - xyw.z, xyw.z - xyw.y * 2.0 / canvasSize.y,
                                   clipZAndAlpha.x, xyw.z);
                tex = uv;
                vertexAlpha = clipZAndAlpha.y;
            }
        )";

inline constexpr char spriteFragment[] = R"(
            precision highp float;
            in vec2 tex;
            in float vertexAlpha;
            uniform sampler2D image;
            #if INSTANCED
            flat in vec4 multiplyColor;
            flat in vec4 addColor;
            #else
            uniform vec4 multiplyColor;
            uniform vec4 addColor;
            #endif
            uniform bool premultiplied;
            uniform bool glow;
            uniform vec3 hslShift;
            uniform bool matrixEnabled;
            uniform vec4 matrixRows[4];
            uniform vec4 matrixBias;
            layout(location=0) out vec4 outputColor;
            layout(location=1) out vec4 outputGlow;
            #if COLOR_EFFECTS
            vec3 shiftHsl(vec3 rgb) {
                float high = max(max(rgb.r, rgb.g), rgb.b);
                float low = min(min(rgb.r, rgb.g), rgb.b);
                float light = (high + low) * 0.5;
                float range = high - low;
                float hue = 0.0;
                float saturation = 0.0;
                if (range > 0.0) {
                    saturation = range / (1.0 - abs(2.0 * light - 1.0));
                    hue = (high == rgb.r ? (rgb.g - rgb.b) / range :
                           high == rgb.g ? 2.0 + (rgb.b - rgb.r) / range : 4.0 + (rgb.r - rgb.g) / range) / 6.0;
                }
                hue = fract(hue + hslShift.x);
                saturation = clamp(saturation + hslShift.y, 0.0, 1.0);
                light = clamp(light + hslShift.z, 0.0, 1.0);
                vec3 channels = clamp(abs(fract(hue + vec3(0.0, 2.0/3.0, 1.0/3.0)) * 6.0 - 3.0) - 1.0, 0.0, 1.0);
                return light + (channels - 0.5) * (1.0 - abs(2.0 * light - 1.0)) * saturation;
            }
            #endif
            void main() {
                vec4 pixel = texture(image, tex);
                if (premultiplied) pixel.rgb = pixel.a > 0.0 ? pixel.rgb / pixel.a : vec3(0.0);
                #if COLOR_EFFECTS
                if (matrixEnabled) {
                    pixel = vec4(dot(matrixRows[0], pixel), dot(matrixRows[1], pixel),
                                 dot(matrixRows[2], pixel), dot(matrixRows[3], pixel)) + matrixBias;
                    pixel = clamp(pixel, 0.0, 1.0);
                }
                #endif
                vec4 color = clamp(pixel * multiplyColor + addColor, 0.0, 1.0);
                color.a *= vertexAlpha;
                if (color.a == 0.0 || (glow && color.a < 0.01)) discard;
                #if COLOR_EFFECTS
                if (any(notEqual(hslShift, vec3(0.0)))) color.rgb = shiftHsl(color.rgb);
                #endif
                outputColor = vec4(color.rgb * color.a, color.a);
                outputGlow = glow ? outputColor : vec4(0.0);
            }
        )";

inline constexpr char tunnelVertex[] = R"(
        out vec2 uv;
        void main() {
            uv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
            gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
        }
    )";

inline constexpr char tunnelFragment[] = R"(
        precision highp float;
        in vec2 uv;
        uniform sampler2D tunnel;
        uniform sampler2D rows;
        uniform int seed;
        out vec4 color;
        void main() {
            vec2 p = vec2(uv.x, 1.0 - uv.y);
            float random = fract(sin(dot(p, vec2(12.9898, 78.233)) + float(seed)) * 43758.5453);
            vec3 row = texture(rows, vec2(p.y, 0.5)).rgb;
            float jitter = (row.g + row.b * 0.01) * (random <= 0.5 ? random : -random);
            color = texture(tunnel, vec2(fract(p.x - row.r + jitter), uv.y));
        }
    )";

inline constexpr char postVertex[] = R"(
            precision highp float;
            out vec2 uv;
            uniform vec3 crtAnimation;
            flat out vec4 vhs;
            flat out vec2 vhsOffset;
            float random(vec2 point) {
                return fract(sin(dot(point, vec2(12.9898, 78.233))) * 43758.5453);
            }
            void main() {
                uv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
                gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
                // The phase and drift are constant across the full-screen pass.
                float time = crtAnimation.x;
                float phase = floor(time);
                float length = 0.2 + 1.3 * random(vec2(phase, 1));
                float progress = fract(time);
                float held = clamp(1.0 - progress / max(length, 0.2), 0.0, 1.0);
                float signal = held * random(vec2(phase, 2)) +
                    clamp(0.04 * random(vec2(phase, 3)) - 0.02, 0.0, 1.0);
                float drift = progress * signal * 4.0 + signal;
                float waviness = (random(vec2(phase, 4)) * 0.04 - 0.02) * 0.05;
                vhs = vec4(signal, drift, waviness, min(30.0 * random(vec2(phase, 7)), 10.0));
                vhsOffset = vec2(2.0 * random(vec2(phase, 5)) - 1.0,
                                 0.2 * random(vec2(phase, 6)) - 0.1) * signal;
            }
        )";

inline constexpr char postFragment[] = R"(
            precision highp float;
            in vec2 uv;
            flat in vec4 vhs;
            flat in vec2 vhsOffset;
            uniform sampler2D scene;
            uniform vec4 effect;
            uniform vec2 blurCenter;
            uniform vec2 shakeOffset;
            uniform vec3 crtAnimation;
            out vec4 color;
            float random(vec2 point) {
                return fract(sin(dot(point, vec2(12.9898, 78.233))) * 43758.5453);
            }
            vec4 separated(vec2 p) {
                vec2 delta = p - 0.5;
                vec4 raw = texture(scene, p);
                if (effect.x != 0.0) {
                    raw.r = texture(scene, p - delta * 2.0 * effect.x).r;
                    raw.g = texture(scene, p - delta * effect.x).g;
                }
                return raw;
            }
            void main() {
                vec2 p = uv - shakeOffset;
                if (any(lessThan(p, vec2(0.0))) || any(greaterThan(p, vec2(1.0)))) {
                    color = vec4(0.0);
                    return;
                }
                float vignet = length(p - 0.5);
                if (effect.w != 0.0) {
                    vec2 centered = p - 0.5;
                    centered /= 1.0 - vignet * effect.z;
                    if (max(abs(centered.x), abs(centered.y)) > 0.5) {
                        color = vec4(0.0, 0.0, 0.0, 1.0);
                        return;
                    }
                    p = centered + 0.5;
                }
                vec2 center = blurCenter;
                vec2 delta = p - center;
                vec4 outputColor = separated(p);
                if (effect.y != 0.0) {
                    float distanceToCenter = length(delta);
                    for (int j = 1; j < 6; ++j)
                        outputColor += separated(center + delta * (1.0 - effect.y * float(j) / 6.0 * distanceToCenter));
                    outputColor /= 6.0;
                }
                if (effect.w != 0.0) {
                    // 180393070 / 180393760 choose short-lived random VHS offsets.
                    // Keep the same duration and uniform ranges on the chart clock.
                    float time = crtAnimation.x;
                    float signal = vhs.x;
                    float waveFrequency = 100.0;
                    vec2 samplePosition = vec2(p.x, 1.0 - p.y);
                    samplePosition.x += sin(samplePosition.y * waveFrequency + vhs.y * 20.0) * vhs.z;
                    samplePosition += vhsOffset;
                    float rowNoise = random(vec2(floor(samplePosition.y * 500.0) + time)) - 0.5;
                    samplePosition.x += rowNoise * clamp(signal * 0.5, 0.0, 1.0);
                    samplePosition = fract(samplePosition);
                    vec2 sampleUv = vec2(samplePosition.x, 1.0 - samplePosition.y);
                    vec3 rgb = vec3(texture(scene, sampleUv).r,
                                    texture(scene, sampleUv - vec2(0.002, 0.0)).g,
                                    texture(scene, sampleUv - vec2(0.004, 0.0)).b);
                    float alpha = texture(scene, sampleUv - vec2(0.003, 0.0)).a;
                    if (random(vec2(rowNoise + time)) < clamp(signal * 0.7, 0.0, 1.0)) {
                        vec2 centered = vec2(p.x - 0.5, 0.5 - p.y) + vec2(123.0 + time, 0.0);
                        rgb = vec3(random(centered), random(centered + vec2(0.0, 1.0)),
                                   random(centered + vec2(0.0, 2.0)));
                        alpha = 1.0;
                    }
                    float stripe = fract(gl_FragCoord.x / 3.0);
                    rgb *= vec3(stripe > 0.3333 ? 1.0 : 0.0,
                                stripe < 0.3333 || stripe > 0.6666 ? 1.0 : 0.0,
                                stripe < 0.6666 ? 1.0 : 0.0);
                    float scan = sin(time * 10.0 + (0.5 - p.y) * 500.0) * 0.5 + 0.5;
                    rgb *= mix(1.0, 0.5 + clamp(scan + 0.5, 0.0, 1.0) * 0.5, crtAnimation.y);
                    float tailLength = vhs.w;
                    float tail = clamp((fract(0.5 - p.y + time) - 1.0 + tailLength) / clamp(tailLength, 0.0001, 1.0), 0.0, 1.0);
                    rgb *= mix(1.0, tail, crtAnimation.y);
                    rgb *= mix(1.0, 1.0 - vignet * 1.3, crtAnimation.z);
                    outputColor = vec4(rgb, alpha);
                }
                color = outputColor;
            }
        )";

inline constexpr char conversionVertex[] = R"(
            out vec2 uv;
            void main() {
                uv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
                gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
            }
        )";

inline constexpr char conversionFragment[] = R"(
            precision highp float;
            in vec2 uv;
            uniform sampler2D scene;
            uniform int mode;
            uniform float strength;
            out vec4 color;
            void main() {
                vec4 raw = texture(scene, uv);
                vec3 rgb = raw.a > 0.0 ? raw.rgb / raw.a : vec3(0.0);
                float low = min(rgb.r, min(rgb.g, rgb.b));
                float high = max(rgb.r, max(rgb.g, rgb.b));
                vec3 converted;
                if (mode == 4) {
                    float chroma = high - low;
                    float hue = 0.0;
                    if (chroma >= 1.0 / 256.0) {
                        if (high == rgb.r) hue = (rgb.g - rgb.b) / chroma;
                        else if (high == rgb.g) hue = 2.0 + (rgb.b - rgb.r) / chroma;
                        else hue = 4.0 + (rgb.r - rgb.g) / chroma;
                        vec3 sector = mod(hue + strength / 60.0 + vec3(2.0, 0.0, -2.0), 6.0);
                        converted = low + chroma * clamp(min(sector, 4.0 - sector), 0.0, 1.0);
                    } else {
                        converted = vec3((high + low) * 0.5);
                    }
                } else {
                    if (mode == 0) converted = vec3(dot(rgb, vec3(0.298912, 0.586611, 0.114478)));
                    else if (mode == 1) converted = vec3(dot(rgb, vec3(0.393, 0.769, 0.189)),
                                                         dot(rgb, vec3(0.349, 0.686, 0.168)),
                                                         dot(rgb, vec3(0.272, 0.534, 0.131)));
                    else if (mode == 2) converted = 1.0 - rgb;
                    else converted = rgb + (1.0 - low - high);
                    converted = mix(rgb, converted, strength * 0.01);
                }
                color = vec4(clamp(converted, 0.0, 1.0) * raw.a, raw.a);
            }
        )";

} // namespace sdvx::shaders
