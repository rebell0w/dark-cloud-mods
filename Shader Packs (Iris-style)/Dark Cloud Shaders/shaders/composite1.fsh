#version 120
// Puts the light together: the game's frame without its own light and fog, lit again by sun, sky, bounce and flames;
// the sky; the water; then the air in front of it all.
varying vec2 texcoord;
#include "/lib/common.glsl"
#include "/lib/normal.glsl"
#include "/lib/torches.glsl"
uniform sampler2D colortex0;
uniform sampler2D colortex1;
uniform sampler2D colortex4;
uniform sampler2D colortex5;
uniform sampler2D dc_lit;
uniform sampler2D dc_water;
uniform sampler2D dc_water_depth;
#include "/lib/trace.glsl"
#include "/lib/windows.glsl"

// A half-size buffer at this pixel, from its four texels that lie at the same distance.
vec4 half_size(sampler2D from, float z) {
    vec2 size = vec2(textureSize(from, 0)), p = texcoord * size - 0.5, f = fract(p);
    vec4 sum = vec4(0.0);
    float all = 0.0;
    for (int i = 0; i < 4; i++) {
        ivec2 o = ivec2(i & 1, i >> 1), q = clamp(ivec2(floor(p)) + o, ivec2(0), ivec2(size) - 1);
        vec2 at = (vec2(q) + 0.5) / size;
        float d = texture(dc_water, at).w > 0.5 ? texture(dc_water_depth, at).r : texture(depthtex0, at).r; // as the air pass took it
        float there = d < SKY ? -view_pos(texcoord, d).z : 1e4;
        float w = ((o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y) + 0.02) / (0.02 + abs(there - z) / z);
        sum += texelFetch(from, q, 0) * w;
        all += w;
    }
    return sum / all;
}

// The sun's visibility, its dither evened out along the surface.
float sun_seen(float z) {
    ivec2 at = ivec2(gl_FragCoord.xy), size = textureSize(colortex4, 0);
    float sum = texelFetch(colortex4, at, 0).r, all = 1.0;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
        if (x == 0 && y == 0) continue;
        ivec2 q = clamp(at + ivec2(x, y), ivec2(0), size - 1);
        float there = -view_pos(texcoord, texelFetch(depthtex0, q, 0).r).z;
        float w = 1.0 - smoothstep(0.005, 0.02, abs(there - z) / z);
        sum += texelFetch(colortex4, q, 0).r * w;
        all += w;
    }
    return sum / all;
}

vec3 torch_light(vec3 player, vec3 n) {
    vec3 sum = vec3(0.0), from = player + n * (0.03 + 0.002 * length(player));
    for (int i = 0; i < dc_light_count; i++) {
        vec3 at, colour = torch_at(i, at), to = at - player;
        float d = length(to), x = d / (hero(i) ? p_hero_radius : p_torch_radius);
        if (x >= 1.0) continue;
        vec3 l = to / max(d, 1e-3);
        float ndl = (dot(n, l) * 0.8 + 0.2) * torch_way(i, l); // a flame is no point
        if (ndl <= 0.0) continue;
#ifdef DC_RAYTRACE
        if (p_rays > 0.0 && d > 0.9 && blocked(from, l, d - 0.8)) continue;
#endif
        sum += colour * ndl * (1.0 - x * x) * (1.0 - x * x) / (1.0 + (hero(i) ? 0.07 : 0.22) * d * d);
    }
    return sum * p_torch;
}

// The beam through a window, where nothing of the room or anyone in it stands in the way.
float window_beam(vec3 player, vec3 n, vec3 to, float z) {
    float facing = dot(n, to), far_;
    if (facing <= 0.0) return 0.0;
    vec3 from = player + n * (0.03 + 0.002 * z);
    float lit = beam(from, to, far_);
    if (lit <= 0.003) return 0.0;
#ifdef DC_RAYTRACE
    if (p_rays > 0.0 && blocked(from, to, far_ - 0.12)) return 0.0;
#endif
    for (int i = 0; i < 16; i++) { // people are only on screen
        vec3 p = from + to * 2.2 * (float(i) + 0.7) / 16.0;
        vec4 v = gbufferModelView * vec4(p, 1.0), c = gbufferProjection * v;
        vec2 uv = c.xy / c.w * 0.5 + 0.5;
        if (c.w <= 0.0 || uv != clamp(uv, 0.0, 1.0)) break;
        float over = view_pos(uv, texture(depthtex0, uv).r).z - v.z;
        if (over < 0.45) lit *= 1.0 - smoothstep(0.02, 0.06, over - 0.004 * z);
    }
    return lit * facing;
}

vec3 sky(vec3 c, vec3 dir, Light l) {
    c *= p_sky_tint * p_sky;
    float clear = 1.0 - clamp(dc_weather.x, 0.0, 1.0);
    c *= mix(vec3(1.0), vec3(0.72, 0.88, 1.06), p_sky_deep * 2.0 * l.day * smoothstep(0.05, 0.8, dir.y));
    vec3 sun = normalize(mat3(gbufferModelViewInverse) * sunPosition);
    float s = max(dot(dir, sun), 0.0), m = max(dot(dir, -sun), 0.0);
    float up = smoothstep(-0.12, 0.02, sun.y), band = exp(-abs(dir.y) * 5.0);
    c += p_sun_glow * clear * up * mix(p_sun_tint, p_golden, l.low) * (0.10 * pow(s, 8.0) + 0.30 * pow(s, 90.0)) * (0.4 + 0.9 * l.low);
    vec2 flat_ = normalize(dir.xz + 1e-5), to = normalize(sun.xz + 1e-5);
    float dusk = smoothstep(-0.22, 0.02, sun.y) * (1.0 - smoothstep(0.10, 0.50, sun.y));
    c += p_horizon * clear * dusk * band * p_golden * (0.10 + 0.22 * pow(max(dot(flat_, to) * 0.5 + 0.5, 0.0), 3.0));
    // The evening deepens overhead while the west still burns.
    c *= mix(vec3(1.0), vec3(0.50, 0.50, 0.80), 0.8 * dusk * clear * smoothstep(0.08, 0.75, dir.y));
    float night = 1.0 - smoothstep(-0.18, 0.0, sun.y);
    c += p_moon_glow * clear * night * p_moon_tint * (0.020 * pow(m, 12.0) + 0.06 * pow(m, 200.0));
    if (p_stars * night > 0.01 && dir.y > -0.05) {
        float dark = night * clear * (1.0 - smoothstep(0.02, 0.25, luma(c))) * smoothstep(-0.05, 0.25, dir.y);
        // The band across the sky, and stars on a turned grid of the sphere.
        vec3 d = normalize(vec3(dir.x * 0.8 + dir.y * 0.6, dir.y * 0.8 - dir.x * 0.6, dir.z));
        float milk = exp(-d.y * d.y * 14.0) * (0.35 + 0.9 * noise3(d * 5.0)) * smoothstep(0.2, 0.8, noise3(d * 13.0 + 4.0) * 0.6 + noise3(d * 31.0) * 0.4);
        c += p_stars * dark * milk * vec3(0.030, 0.030, 0.055);
        for (int k = 0; k < 2; k++) {
            float grid = k == 0 ? 90.0 : 210.0;
            vec3 g = d * grid, cell = floor(g), h = hash3(cell + float(k) * 17.0);
            float off = length(fract(g) - 0.5 - (h - 0.5) * 0.5), keep = step(k == 0 ? 0.985 : 0.965 - 0.05 * milk, h.x);
            float twinkle = 0.75 + 0.25 * sin(frameTimeCounter * (1.0 + 3.0 * h.y) + h.z * 60.0);
            c += p_stars * dark * keep * twinkle * (1.0 - smoothstep(0.0, 0.30, off)) * mix(vec3(0.7, 0.8, 1.2), vec3(1.2, 1.0, 0.75), h.z) * (k == 0 ? 0.9 : 0.35);
        }
    }
    return c;
}

void main() {
    vec3 display = texture(colortex0, texcoord).rgb, c = to_linear(display), before = c;
    float depth = texture(depthtex0, texcoord).r;
    bool out_ = outdoors(), wet = texture(dc_water, texcoord).w > 0.5, world = depth < SKY || wet;
    vec3 dir = view_dir(texcoord), dbg = vec3(0.0);
    Light l = light_now();
    float z = 1e4;
    vec2 haze = world ? vec2(1.0) : mix(vec2(0.35, 0.45), vec2(1.0), clamp(dc_weather.w, 0.0, 1.0)); // how much of the air dims and lights what lies behind it
    // The open sea keeps its own look first, wet or not (a Water Remaster sheet there writes its own depth).
    bool sea = depth < SKY && open_sea(texcoord, depth);
    if (wet && !sea) {
        // The game's water (Water Remaster) is already lit and mirrors the sky: shadows lie on it, and the sun sparkles.
        vec3 vp = view_pos(texcoord, texture(dc_water_depth, texcoord).r), player = to_player(vp);
        z = -vp.z;
        if (out_) {
            float seen = texture(colortex4, texcoord).r;
            float shine = luma(l.sun) / max(luma(l.sun + l.sky), 1e-3);
            c *= 1.0 - p_water_shadow * 0.6 * shine * (1.0 - seen);
            vec2 w = player.xz + cameraPosition.xz;
            float t = frameTimeCounter;
            vec2 slope = vec2(noise3(vec3(w * 2.3 + t * 0.5, t * 0.9)) - 0.5, noise3(vec3(w * 2.3 - t * 0.4 + 40.0, t * 0.9)) - 0.5)
                       + 0.6 * vec2(noise3(vec3(w * 6.1 - t, t * 1.3)) - 0.5, noise3(vec3(w * 6.1 + t * 0.8 + 70.0, t * 1.3)) - 0.5);
            vec3 n = normalize(vec3(slope.x * 0.55, 1.0, slope.y * 0.55));
            float s = pow(max(dot(reflect(dir, n), dc_sun.xyz), 0.0), 420.0);
            c += p_glints * seen * s * (l.sun / max(luma(l.sun), 0.05)) * mix(0.9, 2.2, l.day) * step(0.01, luma(l.sun));
        }
    } else if (sea) {
        z = -view_pos(texcoord, depth).z;
        float grey = clamp(dc_weather.x, 0.0, 1.0);
        haze = vec2(mix(0.12, 1.0, grey)); // the mist is the streets' own, which stand well above it; rain is everywhere
        c = mix(c, vec3(luma(c)) * vec3(0.92, 1.0, 1.10), 0.6 * grey); // it has the sky's colour
    } else if (depth < SKY) {
        vec3 vp = view_pos(texcoord, depth), player = to_player(vp), n = world_normal(texcoord, vp);
        z = -vp.z;
        vec4 lit = texture(dc_lit, texcoord);
        bool game_lit = luma(lit.rgb) > 0.02;
        // Take the game's fog off, light the surface, put the fog back (as much as the look keeps).
        float clear = clamp(lit.w, 0.0, 1.0);
        // Where the engine matched no surface (a thin far edge, a swaying blade) the fog comes from the distance, or the spot stands out of it dark.
        if (dc_fog_color.w > 0.5 && luma(lit.rgb) == 0.0 && texture(dc_normal, texcoord).w < 0.5) clear = clamp(min(max(dc_fog.x + dc_fog.y / (10.0 * z), dc_fog.z), dc_fog.w) / 255.0, 0.0, 1.0);
        vec3 fog = dc_fog_color.rgb, bare = clear > 0.04 && clear < 0.999 ? max((display - (1.0 - clear) * fog) / clear, 0.0) : display;
        vec4 around = p_shade > 0.0 ? half_size(colortex1, z) : vec4(0.0, 0.0, 0.0, 1.0);
        float open_ = pow(clamp(around.w, 0.0, 1.0), 1.5 * p_shade);
        vec3 was = to_linear(max(lit.rgb, vec3(0.16))), light;
        if (out_) {
            if (!game_lit) was = l.full;
            float ndl = dot(n, dc_sun.xyz), seen = sun_seen(z);
            float facing = smoothstep(0.0, 0.35, ndl) * mix(1.0, max(ndl, 0.0), 0.35); // the game's towns are lit broadly
            light = l.sun * mix(1.0, seen, p_shadow) * facing;
            // Sun through grass and leaves, seen looking towards it.
            if (p_leaf > 0.0 && seen > 0.0) light += l.sun * seen * foliage(texture(dc_albedo, texcoord).rgb) * p_leaf * vec3(1.10, 1.15, 0.50) * (0.10 + 1.3 * pow(max(dot(dir, dc_sun.xyz), 0.0), 5.0));
            light += l.sky * open_ * (0.88 + 0.12 * n.y);
            light += around.rgb * p_bounce * 2.5;
            light /= was;
            // After dark a surface brighter than anything the moon could light is a lamp or a lit window.
            light = mix(light, max(light, vec3(1.35)), smoothstep(0.6, 1.2, luma(to_linear(bare)) / (luma(l.full) + 0.03)) * (1.0 - l.day));
            light = mix(light, vec3(1.0), clamp(dc_weather.w, 0.0, 1.0)); // the game has laid its own sand over the surface already
            light = mix(vec3(1.0), light, smoothstep(0.12, 0.35, clear)); // thick fog: what shows is the fog, not the surface
            if (p_debug > 0.5) dbg = p_debug < 1.5 ? vec3(seen) : p_debug < 2.5 ? vec3(open_) : p_debug < 3.5 ? around.rgb * 2.0 : p_debug < 4.5 ? n * 0.5 + 0.5 : p_debug < 5.5 ? lit.rgb * 0.7 : light * 0.4;
        } else {
            light = p_indoor_tint * p_indoor * open_ * (1.0 - p_far_dark * smoothstep(5.0, 24.0, z)); // what no light reaches falls back into the dark
            if (in_room()) {
                // Daylight falls on what the wall is made of, not on how dark the game left it; the glass itself already shines.
                Outside o = outside_now();
                vec3 day = around.rgb * p_bounce + o.sun * window_beam(player, n, o.to, z);
                if (game_lit) light += day / was;
            } else light += around.rgb * p_bounce * 0.8;
            if (p_debug > 0.5) dbg = p_debug < 2.5 ? vec3(open_) : p_debug < 3.5 ? around.rgb * 2.0 : p_debug < 4.5 ? n * 0.5 + 0.5 : p_debug < 5.5 || !in_room() ? lit.rgb * 0.7 : vec3(window_beam(player, n, outside_now().to, z), around.g, dc_room.x / 24.0);
        }
        vec3 surface = to_linear(bare);
        c = surface * light;
        if (dc_light_count > 0) {
            vec3 colour = surface / (game_lit || out_ ? was : vec3(max(luma(surface) * 1.5, 0.25)));
            if (!out_) colour = mix(vec3(luma(colour)), colour, 0.78); // stained wood and moss: their colour was painted for the dark
            // By day flames are lost in the sun; where the game painted firelight already, only fill in round it.
            c += min(colour, vec3(out_ || in_room() ? 1.0 : 0.6)) * torch_light(player, relief(texcoord, player, n)) * (out_ ? mix(1.0, 0.2, l.day) : mix(1.0, 0.35, smoothstep(0.1, 0.6, luma(c)))) * mix(1.0, open_, 0.6);
        }
        c = to_linear(mix(to_display(c), fog * (out_ ? mix(vec3(1.0), p_air_tint, 0.5) : vec3(1.0)), (1.0 - clear) * mix(p_game_fog, 1.0, clamp(dc_weather.x, 0.0, 1.0)))); // mixed as the game mixes it; bad weather's fog stays whole
    } else if (out_) {
        c = sky(c, dir, l);
    }
    if (p_fog_steps > 0.0) {
        vec4 air = half_size(colortex5, z);
        c = c * mix(1.0, air.w, haze.x) + air.rgb * haze.y;
    }
    if (p_debug > 0.5) c = to_linear(p_debug > 6.5 ? half_size(colortex5, z).rgb * 2.0 : dbg);
    if (bad(c)) c = before;
    /* RENDERTARGETS: 0 */
    gl_FragData[0] = vec4(min(c, vec3(24.0)), min(z, 1e4));
}
