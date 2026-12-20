#version 460
#extension GL_GOOGLE_include_directive : require
// Celestial Terra mod: the cloud map, a few columns a frame (gfx/celestial.cpp): the low clouds marched through as
// volumes, the high ones as sheets above them, and curtains of rain under the far ones.

#include "celestial.glsl"

layout(location = 0) out vec4 o_color;

const float kRound = 150000.0; // how fast the cloud deck falls away towards the horizon
const float kBase = 1900.0;    // the low clouds' floor over the camera (world units; Toan is about 15 tall)

// How far along d a shell h above the camera is met.
float Shell(vec3 d, float h) {
    float k = max(1.0 - d.y * d.y, 1e-5) / kRound;
    return (-d.y + sqrt(max(d.y * d.y + 2.0 * h * k, 0.0))) / k;
}
float HeightAt(vec3 p) { return p.y + dot(p.xz, p.xz) / (2.0 * kRound); }

// How far a storm's deck rises (+) or hangs (-) over a place: great rolls, and ragged bags under them.
const float kSag = 620.0;
float Sag(vec3 p) {
    vec2 q = p.xz + L.drift.xy;
    float rolls = Fbm2(q * mat2(0.8, 0.6, -0.6, 0.8) / vec2(5200.0, 2300.0) + 3.0, 2), bags = Noise2(q / 640.0 + 9.0 * rolls);
    return L.ambient_top.w * kSag * clamp(2.2 * (rolls - 0.5) + 0.5 * (bags - 0.5), -1.0, 1.0);
}

float Density(vec3 p, bool fine) {
    float top = L.light.w, at = HeightAt(p) - kBase;
    if (L.ambient_top.w > 0.0) { at -= Sag(p); } // a storm's deck hangs down in places
    if (at < 0.0 || at > top) { return 0.0; }
    float cover = Cover(p.xz + L.drift.xy, L.cloud.x);
    if (cover <= 0.0) { return 0.0; }
    float storm = L.ambient_top.w;
    float tall = top * mix(mix(0.22, 1.0, cover * cover), 0.9, 0.7 * smoothstep(0.75, 1.0, L.cloud.x)); // fuller clouds stand taller
    float h = at / tall;
    if (h > 1.0) { return 0.0; }
    float shape = smoothstep(0.0, 0.07, h) * (1.0 - smoothstep(0.45, 1.0, h));
    vec3  q = vec3(p.x + L.drift.x, at, p.z + L.drift.y);
    float billow = textureLod(u_noise, q / 3100.0, 0.0).r * 0.46 + textureLod(u_noise, q / 1130.0 + 0.37, 0.0).r * 0.34 + textureLod(u_noise, q / 460.0 + 0.71, 0.0).r * 0.2;
    float d = cover * shape - (1.0 - billow) * mix(0.86, 0.5, storm);
    if (d <= 0.0) { return 0.0; }
    if (fine) {
        float wisp = textureLod(u_noise, q / 520.0 + vec3(0.0, L.drift.z * 2e-4, 0.0), 0.0).g * 0.65 + textureLod(u_noise, q / 190.0, 0.0).g * 0.35;
        d -= (1.0 - wisp) * 0.34 * (1.0 - d);
    }
    return clamp(d * 4.2, 0.0, 1.0);
}

// Light's way through the cloud towards the sun or moon.
float Shade(vec3 p, vec3 l) {
    float through = 0.0, at = 0.0, stride = 38.0;
    for (int i = 0; i < 6; i++) {
        at += stride;
        through += Density(p + l * at, i < 2) * stride;
        stride *= 1.7;
    }
    return through;
}

float g_open = 1.0;            // what the low clouds leave open, before their haze
const float kThick = 0.0105; // how much a world unit of cloud takes

vec4 LowClouds(vec3 d, float jitter) {
    vec4  sum = vec4(0.0, 0.0, 0.0, 1.0);
    float near = Shell(d, kBase - kSag * L.ambient_top.w), far = Shell(d, kBase + L.light.w), fade = L.high_light.w;
    float steps = L.air.w * mix(1.0, 1.6, 1.0 - smoothstep(0.0, 0.35, d.y));
    far = min(far, near + 11000.0);
    float stride = (far - near) / steps, t = near + stride * jitter;
    vec3  l = normalize(vec3(L.light.x, max(L.light.y, 0.04), L.light.z));
    float c = dot(d, L.light.xyz), storm = L.ambient_top.w;
    float phase = 0.55 + 0.32 * Forward(c, 0.55) + 0.05 * min(Forward(c, 0.86), 14.0);
    float seen = 0.0, weight = 0.0;
    int   empty = 0;
    for (int i = 0; i < int(steps) && sum.a > 0.015; i++, t += stride) {
        vec3  p = d * t;
        float density = Density(p, true);
        if (density <= 0.002) { continue; }
        float h = clamp((HeightAt(p) - kBase) / L.light.w, 0.0, 1.0);
        float through = Shade(p, l) * kThick;
        // Light once scattered, and the light that has wandered: it gets deeper in and evens out.
        float direct = exp(-through) * phase * 0.8 + 0.27 * exp(-0.22 * through) + 0.09 * exp(-0.06 * through);
        float edge = 1.0 - 0.45 * exp(-density * 5.0); // thin edges towards the viewer scatter less
        vec3  ambient = mix(L.ambient_low.rgb, L.ambient_top.rgb, smoothstep(0.0, 0.9, h)) * (0.5 + 0.5 * h) * mix(1.0, 0.55, storm);
        vec3  light = L.light_color.rgb * direct * edge + ambient;
        float take = exp(-density * stride * kThick * mix(1.0, 1.4, storm));
        if (storm > 0.0) { // light comes through where the deck is drawn up, and hardly where it hangs
            light *= mix(1.0, mix(0.42, 1.75, smoothstep(-0.75, 0.8, Sag(p) / (kSag * storm))), storm);
        }
        sum.rgb += sum.a * (1.0 - take) * light;
        seen += t * sum.a * (1.0 - take);
        weight += sum.a * (1.0 - take);
        sum.a *= take;
    }
    g_open = sum.a;
    // Far clouds go into the haze: the sky's colour shows instead of them (but not the streaks behind them).
    float clear = exp(-pow(seen / max(weight, 1e-4) / fade, 1.5));
    return vec4(sum.rgb * clear, mix(1.0, sum.a, clear));
}

// Cirrus: combed streaks with hooks. Ripples: a mackerel sky.
void HighClouds(vec3 d, inout vec4 sum) {
    if (d.y < -0.02 || sum.a < 0.02) { return; }
    float turn = L.terra.z; // the wind up there
    vec2  flat_ = mat2(cos(turn), sin(turn), -sin(turn), cos(turn)) * d.xz;
    float c = dot(d, L.light.xyz);
    float lit = 0.75 + 0.25 * Forward(c, 0.5) + 0.04 * min(Forward(c, 0.88), 16.0);
    if (L.cloud.z > 0.01) {
        float t = Shell(d, 5200.0);
        vec2  p = flat_ * t + L.drift.zw * 0.8;
        float cells = Fbm2(p * mat2(0.94, 0.34, -0.34, 0.94) / vec2(620.0, 360.0) + 0.8 * Noise2(p / 1500.0), 4);
        float field = smoothstep(0.42, 0.75, Fbm2(p / 9000.0 + 11.0, 3) + 0.25 * (L.cloud.z - 0.5));
        float a = smoothstep(0.42, 0.72, cells) * field * L.cloud.z * 0.62 * g_open * exp(-pow(t / (L.high_light.w * 1.7), 1.5));
        sum.rgb += sum.a * a * (L.high_light.rgb * lit * 0.85 + L.ambient_top.rgb * 0.35);
        sum.a *= 1.0 - a;
    }
    if (L.cloud.y > 0.01) {
        float t = Shell(d, 8800.0);
        vec2  p = (flat_ * t + L.drift.zw) * mat2(0.87, 0.5, -0.5, 0.87);
        vec2  warp = vec2(Fbm2(p / 9000.0, 2), Fbm2(p / 9000.0 + 19.0, 2)) - 0.5;
        vec2  q = p + warp * vec2(3600.0, 950.0);
        float strand = Fbm2(q / vec2(5200.0, 620.0), 5), fine = Fbm2((q + 900.0 * warp.yx) / vec2(1700.0, 170.0) + 5.0, 4);
        float field = smoothstep(0.36, 0.7, Fbm2(p / 14000.0 + 3.0, 3) + 0.22 * (L.cloud.y - 0.4));
        float a = smoothstep(0.38, 0.86, strand) * (0.45 + 0.75 * fine) * field * min(L.cloud.y * 1.35, 1.0) * 0.6 * exp(-pow(t / (L.high_light.w * 2.4), 1.5));
        a = clamp(a, 0.0, 0.85) * g_open;
        sum.rgb += sum.a * a * (L.high_light.rgb * lit + L.ambient_top.rgb * 0.25);
        sum.a *= 1.0 - a;
    }
}

// Far showers: slanting grey curtains under the deck, where the clouds above them are thick.
void RainCurtains(vec3 d, inout vec4 sum) {
    float rain = L.ambient_low.w;
    if (rain < 0.01 || d.y > 0.3) { return; }
    float clear = 1.0;
    for (int i = 0; i < 3; i++) {
        float away = 5200.0 + 4200.0 * float(i);
        vec3  p = d * (away / max(length(d.xz), 0.1));
        float h = HeightAt(p) / kBase;
        if (h > 1.0) { continue; }
        vec2  under = p.xz + L.drift.xy + vec2(700.0, 260.0) * (1.0 - h);
        float shower = smoothstep(0.55, 0.95, Noise2(under / 3400.0 + 57.0)) * smoothstep(0.2, 0.7, Cover(under, L.cloud.x));
        float streaks = 0.55 + 0.45 * Noise2(vec2(atan(d.x, d.z) * 190.0 + h * 5.0 + float(i) * 13.0, h * 1.6));
        clear *= 1.0 - 0.75 * rain * shower * streaks * smoothstep(-0.25, 0.25, h) * exp(-away / L.high_light.w * 0.8);
    }
    vec3 grey = L.ambient_low.rgb * 0.62 + L.light_color.rgb * 0.1;
    sum.rgb = sum.rgb * clear + grey * (1.0 - clear);
    sum.a *= clear;
}

void main() {
    vec3 d = MapDirection(gl_FragCoord.xy / vec2(u_width, u_height));
    vec4 sum = vec4(0.0, 0.0, 0.0, 1.0);
    if (L.cloud.x > 0.0) { sum = LowClouds(d, Dither(gl_FragCoord.xy) + 0.5); }
    HighClouds(d, sum);
    RainCurtains(d, sum);
    o_color = vec4(sqrt(clamp(sum.rgb, 0.0, 1.0)), sum.a) + (Dither(gl_FragCoord.yx + 17.0)) / 255.0;
}
