// Celestial Terra mod: what its shaders share: the look (gfx/celestial.hpp SkyLook), noise, the sky's colours and
// where a direction lies on the cloud map.

const int kAcross = 17, kUp = 24;

struct Look {
    mat4 clip_to_world;
    mat4 world_to_clip;
    vec4 eye, sun, sun_color, light, light_color, ambient_top, ambient_low, cloud, drift, high_light;
    vec4 moon[2], moon_light[2];
    vec4 stars, star_turn[3], aurora, halo, flash, comet, comet_tail;
    vec4 meteor[8], meteor_tail[8];
    vec4 lights, mist, haze, air, terra, kind;
    vec4 colors[kAcross * kUp];
};
layout(set = 0, binding = 0, std430) readonly buffer Looks { Look looks[]; };
layout(set = 0, binding = 1) uniform sampler2D u_before; // the cloud map before and the one after: colour (its
layout(set = 0, binding = 2) uniform sampler2D u_after;  // square root) and how much of the sky behind shows
layout(set = 0, binding = 3) uniform sampler3D u_noise;  // r: billows, g: wisps
layout(push_constant) uniform Push { uint u_look; float u_width, u_height; };
#define L looks[u_look]

const float kPi = 3.14159265;

#include "celestial_cover.glsl"

vec3 Hash3(ivec3 p) {
    uint h = HashBits(uvec3(p));
    return vec3(h & 1023u, (h >> 10) & 1023u, (h >> 20) & 1023u) / 1023.0;
}

float Noise3(vec3 p) {
    ivec3 i = ivec3(floor(p));
    vec3  f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float v = 0.0;
    for (int k = 0; k < 8; k++) {
        ivec3 c = ivec3(k & 1, (k >> 1) & 1, k >> 2);
        vec3  w = mix(1.0 - f, f, vec3(c));
        v += w.x * w.y * w.z * Hash3(i + c).x;
    }
    return v;
}
const mat3 kTurn3 = mat3(0.0, 0.8, 0.6, -0.8, 0.36, -0.48, -0.6, -0.48, 0.64);
float Fbm3(vec3 p, int octaves) {
    float v = 0.0, a = 0.5;
    for (int i = 0; i < octaves; i++) { v += a * Noise3(p); p = kTurn3 * p * 2.03 + 3.7; a *= 0.5; }
    return v / (1.0 - pow(0.5, float(octaves)));
}

// The cloud map: round across, up from a little under the horizon, finer low down where one looks.
const float kMapLow = -0.04;
vec2 MapPlace(vec3 d) {
    float e = max((asin(clamp(d.y, -1.0, 1.0)) - kMapLow) / (0.5 * kPi - kMapLow), 0.0);
    return vec2(atan(d.x, d.z) / (2.0 * kPi) + 0.5, (-0.35 + sqrt(0.1225 + 2.6 * e)) / 1.3);
}
vec3 MapDirection(vec2 uv) {
    float e = mix(kMapLow, 0.5 * kPi, uv.y * (0.35 + 0.65 * uv.y)), a = (uv.x - 0.5) * 2.0 * kPi;
    return vec3(sin(a) * cos(e), sin(e), cos(a) * cos(e));
}

// A map read with a cubic's smoothness in four taps.
vec4 MapCubic(sampler2D map, vec2 uv) {
    vec2 size = vec2(textureSize(map, 0)), at = uv * size - 0.5, i = floor(at), f = at - i;
    vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0, w1 = (4.0 + f * f * (3.0 * f - 6.0)) / 6.0, w3 = f * f * f / 6.0, w2 = 1.0 - w0 - w1 - w3;
    vec2 s0 = w0 + w1, s1 = w2 + w3, p0 = (i - 0.5 + w1 / s0) / size, p1 = (i + 1.5 + w3 / s1) / size;
    return (textureLod(map, vec2(p0.x, p0.y), 0.0) * s0.x + textureLod(map, vec2(p1.x, p0.y), 0.0) * s1.x) * s0.y +
           (textureLod(map, vec2(p0.x, p1.y), 0.0) * s0.x + textureLod(map, vec2(p1.x, p1.y), 0.0) * s1.x) * s1.y;
}
vec4 Clouds(vec3 d) {
    vec2 uv = MapPlace(d);
    vec4 c = mix(MapCubic(u_before, uv), MapCubic(u_after, uv), L.eye.w);
    return vec4(c.rgb * c.rgb, c.a);
}
float CloudsClear(vec3 d) { return textureLod(u_after, MapPlace(d), 0.0).a; }

// The sky's own colour, smooth between the colours of the look.
vec3 SkyAt(vec3 d) {
    float up = sqrt(clamp(asin(clamp(d.y, 0.0, 1.0)) / (0.5 * kPi), 0.0, 1.0)) * float(kUp - 1);
    vec2  flat_ = normalize(d.xz + vec2(1e-5, 0.0)), sun = normalize(L.sun.xz + vec2(1e-5, 0.0));
    float across = sqrt(acos(clamp(dot(flat_, sun), -1.0, 1.0)) / kPi) * float(kAcross - 1);
    ivec2 i = ivec2(floor(vec2(across, up)));
    vec2  f = vec2(across, up) - vec2(i);
    vec4  wx = vec4((1.0 - f.x) * (1.0 - f.x) * (1.0 - f.x), 4.0 + f.x * f.x * (3.0 * f.x - 6.0), 1.0 + 3.0 * f.x * (1.0 + f.x * (1.0 - f.x)), f.x * f.x * f.x) / 6.0;
    vec4  wy = vec4((1.0 - f.y) * (1.0 - f.y) * (1.0 - f.y), 4.0 + f.y * f.y * (3.0 * f.y - 6.0), 1.0 + 3.0 * f.y * (1.0 + f.y * (1.0 - f.y)), f.y * f.y * f.y) / 6.0;
    vec3 sky = vec3(0.0);
    for (int y = 0; y < 4; y++) {
        int row = clamp(i.y + y - 1, 0, kUp - 1) * kAcross;
        for (int x = 0; x < 4; x++) {
            int c = abs(i.x + x - 1);
            c = c > kAcross - 1 ? 2 * (kAcross - 1) - c : c;
            sky += wx[x] * wy[y] * L.colors[row + c].rgb;
        }
    }
    return sky;
}

// Light scattered forward: 1 all round when g is 0.
float Forward(float c, float g) { return (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * c, 1e-4), 1.5); }

// The brightest light rolls off instead of clipping; then to the screen's own scale.
vec3 ToScreenColor(vec3 c) {
    c = mix(c, 0.7 + 0.3 * (1.0 - exp(-(c - 0.7) / 0.3)), step(0.7, c));
    return pow(max(c, 0.0), vec3(1.0 / 2.2));
}
float Dither(vec2 at) { return fract(52.9829189 * fract(dot(at, vec2(0.06711056, 0.00583715)))) - 0.5; }
