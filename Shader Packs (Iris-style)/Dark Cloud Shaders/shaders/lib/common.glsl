// Terra: shared by every pass. Distances are the engine's "blocks" (10 game units; Toan is about 1.8 tall), the world
// is camera-relative ("player") with y up. Light is worked out in linear light; the game's numbers are display ones.

const int shadowMapResolution = 4096;
const float shadowDistance = 160.0;
const float PI = 3.14159265;
const bool colortex2Clear = false;
const bool colortex3Clear = false;
const bool colortex11Clear = false;

uniform sampler2D depthtex0;

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
vec3 to_linear(vec3 c) { return pow(max(c, 0.0), vec3(2.2)); }
vec3 to_display(vec3 c) { return pow(max(c, 0.0), vec3(5.0 / 11.0)); }
bool bad(vec3 c) { return any(isnan(c)) || any(isinf(c)); }

// Interleaved gradient noise, moved on each frame where something gathers the frames up.
float ign(vec2 px) { return fract(52.9829189 * fract(dot(px, vec2(0.06711056, 0.00583715)))); }
float ign_t(vec2 px) { return ign(px + 5.588238 * float(frameCounter % 64)); }

vec3 hash3(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.xxy + p.yxx) * p.zyx);
}
float hash1(vec3 p) { return hash3(p).x; }

float noise3(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash1(i), hash1(i + vec3(1, 0, 0)), f.x), mix(hash1(i + vec3(0, 1, 0)), hash1(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(hash1(i + vec3(0, 0, 1)), hash1(i + vec3(1, 0, 1)), f.x), mix(hash1(i + vec3(0, 1, 1)), hash1(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}

const float SKY = 0.999999;

vec3 view_pos(vec2 uv, float depth) {
    vec4 v = gbufferProjectionInverse * vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    return v.xyz / v.w;
}
vec3 to_player(vec3 v) { return (gbufferModelViewInverse * vec4(v, 1.0)).xyz; }
vec3 view_dir(vec2 uv) { return normalize(mat3(gbufferModelViewInverse) * view_pos(uv, 0.9)); }

// Grass and leaves, told by the colour of the surface: the game has no materials.
float foliage(vec3 albedo) { return smoothstep(0.15, 0.35, (albedo.g - albedo.b) / max(albedo.g, 0.02)) * smoothstep(0.84, 0.96, albedo.g / max(albedo.r, 0.02)); }

bool outdoors() { return eyeBrightness.y > 0 && p_cave < 0.5; }

// The game's light here, in linear light: what only the sky lights, and what its sun (or moon) adds. A face turned to
// the sun comes out as the game lit it, so its mood through the day stays; shadows fall to what it gives the shade.
struct Light {
    vec3  sun, sky, full; // full: the game's own sunlit level, what painted surfaces were painted for
    float up;             // the real sun's height, -1 to 1
    float day, low;       // 1 by day; 1 with the sun or moon near the horizon
};

Light light_now() {
    Light l;
    vec3 ambient = dc_ambient.w > 0.5 ? dc_ambient.rgb : vec3(0.55), key = dc_key.w > 0.5 ? dc_key.rgb : vec3(0.45);
    l.full = to_linear(min(ambient + key, vec3(1.5)));
    l.sky = to_linear(min(ambient, vec3(1.2)));
    l.sun = max(l.full - l.sky, 0.0);
    l.up = normalize(mat3(gbufferModelViewInverse) * sunPosition).y;
    l.day = smoothstep(-0.05, 0.10, l.up);
    l.low = 1.0 - smoothstep(0.10, 0.70, abs(l.up));
    // The sun leaves as it sets and the moon comes after; what they do not give directly the sky still does.
    float shine = smoothstep(0.015, 0.16, abs(l.up)) * (1.0 - 0.9 * clamp(dc_weather.x, 0.0, 1.0));
    l.sky += l.sun * 0.35 * (1.0 - shine);
    l.sun *= shine;
    vec3 day_tint = mix(p_sun_tint, p_golden, l.low * l.low * (3.0 - 2.0 * l.low));
    l.sun *= mix(p_moon_tint * p_moon, day_tint * p_sun, l.day);
    l.sky *= p_ambient_tint * p_ambient * mix(p_night_ambient, 1.0, l.day);
    return l;
}

// ---- the shadow map, warped as the engine's shadow pass warps it (kz_shadow.vert)
const float SHADOW_BIAS = 1.0 - 25.6 / shadowDistance;
const float SHADOW_PER_BLOCK = 0.00078125; // map depth over one block (a box 256 deep, a tenth of the range)

vec3 shadow_space(vec3 player) { return (shadowProjection * (shadowModelView * vec4(player, 1.0))).xyz; }
vec2 shadow_warp(vec2 s) { return s / (length(s) * SHADOW_BIAS + 1.0 - SHADOW_BIAS) * 0.5 + 0.5; }
