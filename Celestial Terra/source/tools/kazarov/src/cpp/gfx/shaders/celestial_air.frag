#version 460
#extension GL_GOOGLE_include_directive : require
// Celestial Terra mod: the air between here and what is seen (gfx/celestial.cpp), over a copy of the finished world:
// distance takes on the sky's own colour, mist lies on low ground and water, the sun breaks through leaves in shafts,
// and the desert shimmers.

#include "celestial.glsl"

layout(set = 0, binding = 4) uniform sampler2D u_scene;
layout(set = 0, binding = 5) uniform sampler2D u_depth; // reverse-Z; 0 is the sky
layout(location = 0) out vec4 o_color;

vec3 WorldAt(vec2 uv, float depth) {
    vec4 h = L.clip_to_world * vec4(uv * 2.0 - 1.0, depth, 1.0);
    return h.xyz / h.w;
}

// Places without a sky of their own here (L.kind.x): Brownboo's cave (3), the Dark Heaven's storm (2).
vec3 Magic(vec3 color, vec3 p, vec3 d, float far, float jitter) {
    float time = L.mist.w, up = p.y - L.mist.x, steps = L.kind.y < 0.5 ? 6.0 : 12.0;
    if (L.kind.x > 2.5) {
        // The lake's light plays over the rock and the houses above it.
        vec2  at = p.xz / 46.0 + p.y * vec2(0.013, 0.009), bend = vec2(Noise2(at + time * 0.10), Noise2(at.yx - time * 0.08));
        float web = 1.0 - abs(2.0 * Noise2(at * 1.7 + bend * 1.6 + time * 0.05) - 1.0), second = 1.0 - abs(2.0 * Noise2(at * 2.3 - bend * 1.3 - time * 0.04) - 1.0);
        float play = pow(web * second, 4.0) * smoothstep(1.0, 14.0, up) * exp(-max(up, 0.0) / 130.0) * exp(-far / 900.0);
        color += (color * 2.2 + 0.05) * L.haze.rgb * play * L.haze.w;
        // Mist that glows low over the water, breathing slowly.
        float reach = min(far, 900.0), through = 0.0;
        for (float i = 0.0; i < steps; i++) {
            float t = reach * (i + jitter) / steps;
            vec3  q = L.eye.xyz + d * t;
            float bank = smoothstep(0.42, 0.78, textureLod(u_noise, vec3(q.x + time * 5.0, q.y * 2.5, q.z - time * 3.0) / 520.0, 0.0).r);
            through += bank * exp(-max(q.y - L.mist.x, 0.0) / L.mist.z) * reach / steps;
        }
        float glow = (1.0 - exp(-through * L.mist.y)) * (0.85 + 0.15 * sin(time * 0.7));
        return color + L.haze.rgb * glow * 0.42 * (1.0 - color);
    }
    // Veils of violet that cross the storm, and the lightning behind them.
    float through = 0.0, reach = min(far, 5000.0);
    for (float i = 0.0; i < steps; i++) {
        vec3 q = L.eye.xyz + d * reach * (i + jitter) / steps;
        through += smoothstep(0.5, 0.85, textureLod(u_noise, vec3(q.x + time * 160.0, q.y * 1.6 - time * 30.0, q.z) / 4200.0, 0.0).r) / steps;
    }
    float beside = 0.5 + 0.5 * dot(d, vec3(L.flash.x, 0.0, L.flash.z)), bolt = L.flash.y * pow(beside, 5.0);
    color += L.haze.rgb * through * L.haze.w * (1.0 - color);
    return color + (color * 1.8 + vec3(0.10, 0.10, 0.17)) * bolt * (0.35 + through * 1.6) * smoothstep(600.0, 2600.0, far);
}

void main() {
    vec2  size = vec2(u_width, u_height), uv = gl_FragCoord.xy / size;
    float depth = textureLod(u_depth, uv, 0.0).r, jitter = Dither(gl_FragCoord.xy) + 0.5;
    vec3  to = WorldAt(uv, max(depth, 1e-7)) - L.eye.xyz;
    float far = length(to);
    vec3  d = to / far;
    if (depth <= 0.0) { far = 6000.0; }
    if (L.air.y > 0.0) { // hot air over the sand
        float shake = L.air.y * smoothstep(350.0, 1600.0, far) * smoothstep(0.16, 0.0, abs(d.y));
        vec2  bent = uv + shake * 0.0016 * vec2(sin(uv.y * 310.0 + L.mist.w * 5.0 + 3.0 * Noise2(vec2(uv.x * 14.0, L.mist.w))), 0.6 * sin(uv.x * 120.0 + uv.y * 190.0 - L.mist.w * 4.0));
        if (textureLod(u_depth, bent, 0.0).r <= depth + 1e-5) { uv = bent; } // never a near thing's edge
    }
    vec3  color = textureLod(u_scene, uv, 0.0).rgb;
    if (L.kind.x > 1.5 && L.kind.x < 3.5) {
        o_color = vec4(Magic(color, L.eye.xyz + d * far, d, far, jitter) + Dither(gl_FragCoord.xy + 31.0) / 255.0, 1.0);
        return;
    }
    float c = dot(d, L.sun.xyz);
    vec3  level = normalize(vec3(d.x, 0.035, d.z)), sky = SkyAt(level);
    float closed = smoothstep(0.5, 0.85, L.cloud.x);
    if (closed > 0.0) { // a closed sky is its clouds' colour
        vec4 cloud = Clouds(normalize(vec3(d.x, max(d.y, 0.06), d.z)));
        sky = mix(sky, sky * cloud.a + cloud.rgb, closed);
    }
    if (L.terra.y > 0.0 && depth > 0.0 && abs(L.eye.y + to.y - L.terra.x) < 2.0) { // the open sea under the sun or the brighter moon
        vec2  at = L.eye.xz + to.xz, tilt = L.light.xz - d.xz;
        tilt /= max(L.light.y - d.y, 0.02); // how far a wave must lean to throw the light this way
        vec2  run = L.mist.w * vec2(0.7, 0.4), back = L.mist.w * vec2(0.5, 0.8);
        float wide = Noise2(at / vec2(34.0, 52.0) + run) * Noise2(at.yx / vec2(47.0, 29.0) - back);
        float fine = Noise2(at / vec2(7.0, 11.0) + run * 1.8) * Noise2(at.yx / vec2(10.0, 6.0) - back * 1.8);
        float spark = smoothstep(0.22, 0.6, mix(fine, wide, smoothstep(250.0, 1100.0, far))) * 2.2; // small ripples near, waves far
        spark = mix(spark, 0.75, smoothstep(2000.0, 9000.0, far));
        float path = exp(-dot(tilt, tilt) / 0.045) * spark * (1.0 - closed) * CloudsClear(L.light.xyz) * smoothstep(0.0, 0.05, L.light.y);
        color += ToScreenColor(L.light_color.rgb * 0.5) * path * L.terra.y * (1.0 - color);
    }
    if (L.kind.x > 3.5) { // under a shader pack the sea's light is all
        o_color = vec4(color, 1.0);
        return;
    }
    vec3  scattered = L.sun_color.rgb * (0.02 * Forward(c, 0.7) + 0.006 * min(Forward(c, 0.9), 60.0)) * (1.0 - closed) * (1.0 - 0.9 * L.cloud.w);
    // The distance.
    if (depth > 0.0 && L.haze.w > 0.0) {
        float a = 1.0 - exp(-max(far - 150.0, 0.0) * L.haze.w);
        a = max(a, 0.7 * (1.0 - exp(-max(far - 1500.0, 0.0) / 7000.0)) * exp(-max(L.eye.y + to.y, 0.0) / 350.0)); // the open sea and low land go into the sky far out, hills less the higher they are
        color = mix(color, ToScreenColor(mix(sky, sky * L.haze.rgb * 1.6, (0.5 - 0.5 * closed) * (1.0 - L.cloud.w)) + scattered), a * 0.85);
    }
    // The mist, deepest by the ground, in drifting banks.
    if (L.mist.y > 0.0) {
        float reach = min(far, 1500.0), through = 0.0, steps = L.kind.y < 0.5 ? 5.0 : 10.0;
        for (float i = 0.0; i < steps; i++) {
            float at = (i + jitter) / steps, t = reach * at * at;
            vec3  p = L.eye.xyz + d * t;
            float bank = textureLod(u_noise, vec3(p.x + L.mist.w * 7.0, p.y * 2.0, p.z + L.mist.w * 4.0) / 900.0, 0.0).r;
            bank = smoothstep(0.35, 0.8, bank) * 1.5 + 0.25;
            through += exp(-max(p.y - L.mist.x, 0.0) / L.mist.z) * bank * 2.0 * at * reach / steps;
        }
        float a = (1.0 - exp(-through * L.mist.y)) * (depth <= 0.0 ? smoothstep(0.1, -0.02, d.y) : 1.0);
        vec3  white = sky * 0.85 + L.ambient_top.rgb * 0.25 + scattered * 1.5;
        color = mix(color, ToScreenColor(white), min(a, 0.82));
    }
    // Shafts of sun: light past the edges of what stands before the sky, drawn out from the sun.
    if (L.air.x > 0.0) {
        vec4 at = L.world_to_clip * vec4(L.sun.xyz, 0.0);
        if (at.w > 0.0) {
            vec2  sun = at.xy / at.w * 0.5 + 0.5, way = sun - uv;
            float edge = max(abs(sun.x - 0.5), abs(sun.y - 0.5)), shown = 1.0 - smoothstep(0.55, 0.95, edge), open = 0.0;
            if (shown > 0.0) {
                for (int i = 0; i < 20; i++) {
                    vec2 q = uv + way * (float(i) + jitter) / 20.0 * 0.92;
                    open += step(textureLod(u_depth, q, 0.0).r, 0.0) * step(abs(q.x - 0.5), 0.5) * step(abs(q.y - 0.5), 0.5) * (0.35 + 0.65 * float(i) / 20.0);
                }
                way.x *= size.x / size.y;
                vec3 shaft = pow(L.sun_color.rgb, vec3(1.0 / 2.2)) * min(L.air.x, 0.6) * shown * open / 13.0 * exp(-length(way) * 3.2) * (depth > 0.0 ? 1.0 : 0.12) * CloudsClear(L.sun.xyz);
                color += shaft * 0.55 * (1.0 - color); // laid over as light, never a flood
            }
        }
    }
    o_color = vec4(color + Dither(gl_FragCoord.xy + 31.0) / 255.0, 1.0);
}
