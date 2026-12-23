#version 120
// The air, at half size: haze and ground mist lit by the sun where it gets through (the shafts), the flames' halos,
// dust and fireflies. rgb light added on the way to the eye, w how much of what lies behind comes through.
varying vec2 texcoord;
#include "/lib/common.glsl"
#include "/lib/torches.glsl"
#include "/lib/trace.glsl"
#include "/lib/windows.glsl"
uniform sampler2D shadowtex0;
uniform sampler2D dc_water;
uniform sampler2D dc_water_depth;

// Forward-scattering air: bright towards the sun, 1 on average.
float phase(float c, float g) { return min((1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * c, 1.5), 3.0); }

// One glowing speck to a cell of the world, wandering in it.
float specks(vec3 dir, float far_, bool flies) {
    const float CELL = 3.0;
    vec3 eye = fract(cameraPosition / (CELL * 64.0)) * 64.0, home = floor(eye); // in cells; wraps far off, unseen
    float sum = 0.0, t = frameTimeCounter;
    int wide = flies ? 4 : 3;
    for (int x = -wide; x <= wide; x++) for (int y = -1; y <= 1; y++) for (int z = -wide; z <= wide; z++) {
        vec3 middle = (home + vec3(x, y, z) - eye + 0.5) * CELL;
        float ahead = dot(middle, dir);
        if (ahead < -2.2 || ahead > far_ + 2.2 || dot(middle, middle) - ahead * ahead > 6.8) continue; // out of reach wherever it wanders
        vec3 cell = mod(home + vec3(x, y, z), 64.0), h = hash3(cell + (flies ? 7.0 : 91.0)), k = hash3(cell + 31.0);
        if (flies && k.z > 0.75) continue;
        float pace = flies ? 0.5 : 0.18;
        vec3 at = (home + vec3(x, y, z) - eye + 0.5 + 0.42 * sin(h * 40.0 + t * pace * (0.6 + k))) * CELL;
        float along = dot(at, dir);
        if (along < 0.4 || along > far_) continue;
        float off = length(at - dir * along), size = (flies ? 0.030 : 0.006) + 0.0008 * along;
        float e = off / size;
        float blink = flies ? smoothstep(-0.2, 0.9, sin(t * (0.7 + k.x) + k.y * 40.0)) : 0.4 + 0.6 * k.x;
        sum += blink * (exp(-e * e) + (flies ? 0.05 / (1.0 + e * e * 0.06) : 0.0)) * (1.0 - smoothstep(6.0, flies ? 13.0 : 9.5, along)) * smoothstep(flies ? 0.4 : 1.5, flies ? 1.4 : 4.0, along);
    }
    return sum;
}

void main() {
    // On the game's water the air ends at its surface: the game draws it without depth, and the mist under it would pile up pale.
    float depth = texture(dc_water, texcoord).w > 0.5 ? texture(dc_water_depth, texcoord).r : texture(depthtex0, texcoord).r;
    vec3 dir = view_dir(texcoord);
    float far_ = depth < SKY ? length(view_pos(texcoord, depth)) : 400.0;
    Light l = light_now();
    vec3 light = vec3(0.0);
    float through = 1.0, dither = ign_t(gl_FragCoord.xy);
    bool out_ = outdoors();
    int steps = int(p_fog_steps);
    float reach = min(far_, out_ ? 150.0 : 40.0);
    if (out_) {
        // Mist lies in the cool hours: from late night until the sun is well up, with a little at dusk.
        float morning = smoothstep(-0.35, 0.02, l.up) * (1.0 - smoothstep(0.12, 0.62, l.up));
        float dawn = dc_sun.x * (dc_sun.w > 0.5 ? -1.0 : 1.0) > 0.0 ? 1.0 : 0.2; // the sun comes up in +x
        float mist = p_mist * max(morning * dawn, 0.35 * (1.0 - l.day)) + p_mist_day * l.day + 0.009 * dc_weather.y;
        float ground = min(cameraPosition.y - 3.0, p_mist_level); // from a hilltop it lies in the valley
        float c = dot(dir, dc_sun.xyz);
        vec3 sun = l.sun * (0.35 + 0.65 * phase(c, 0.5)) * p_shafts * mix(p_air_night, 1.0, l.day);
        vec3 sky = l.sky * p_air_tint * mix(p_air_night, 1.0, l.day);
        // A sandstorm: the game's own fog colour at this hour (what it has faded the far things to), with hardly a sun to see in it.
        float storm = clamp(dc_weather.w, 0.0, 1.0);
        if (dc_fog_color.w > 0.5) sky = mix(sky, to_linear(dc_fog_color.rgb) * vec3(1.2, 0.95, 0.65), storm);
        sun *= 1.0 - 0.9 * storm;
        // Ground mist has the colour the game gives its fog at this hour, where that is the brighter.
        vec3 pale = dc_fog_color.w > 0.5 ? max(sky, to_linear(dc_fog_color.rgb) * p_mist_light) : sky;
        float last = 0.0;
        vec3 drift = vec3(frameTimeCounter * 0.25, 0.0, frameTimeCounter * 0.12);
        for (int i = 0; i < steps; i++) {
            float f = (float(i) + dither) / float(steps), at = reach * f * f, len = at - last;
            last = at;
            vec3 p = dir * at, world = p + cameraPosition;
            float low = exp(-max(world.y - ground, 0.0) / p_mist_height);
            float thick = p_air + dc_weather.w * 0.012, thin = thick;
            low *= 1.0 - 0.75 * smoothstep(20.0, 90.0, at); // far off it would stand as a wall
            if (mist > 0.0 && low > 0.01) thick += mist * low * (0.35 + 1.3 * smoothstep(0.25, 0.8, noise3(world * vec3(0.16, 0.30, 0.16) + drift)));
            vec3 s = shadow_space(p);
            float seen = max(abs(s.x), abs(s.y)) > 0.98 ? 1.0 : step(s.z * 0.1 + 0.5, textureLod(shadowtex0, shadow_warp(s.xy), 0.0).r);
            float keep = exp(-thick * len);
            light += through * (1.0 - keep) * (mix(pale, sky, thin / max(thick, 1e-6)) + sun * seen * p_air_tint);
            through *= keep;
        }
    } else {
        float thick = p_air + p_mist_day;
        // Ground mist, where a place has it: its depth under a level, along the ray.
        float h0 = 3.0, drop = -dir.y, inside = drop > 0.02 ? max(reach - h0 / drop, 0.0) : 0.0;
        through = exp(-thick * reach - p_mist_day * inside * 2.0);
        light += (1.0 - through) * (dc_fog_color.w > 0.5 ? to_linear(dc_fog_color.rgb) : l.sky * 0.1) * p_air_tint;
    }
    if (in_room() && p_shafts > 0.0 && steps > 0) {
        // The beams, in the room's dust.
        Outside o = outside_now();
        float sum = 0.0, t = frameTimeCounter;
        int each = clamp(steps / 3, 3, 12);
        for (int i = 0; i < int(dc_room.y); i++) {
            vec2 span = beam_span(i, dir, o.to, reach);
            float len = (span.y - span.x) / float(each);
            if (len <= 0.0) continue;
            for (int k = 0; k < each; k++) {
                vec3 p = dir * (span.x + len * (float(k) + 0.25 + 0.5 * dither));
                float glass, lit = pane_beam(i, p, o.to, glass);
                if (lit < 0.01) continue;
#ifdef DC_RAYTRACE
                if (p_rays > 0.0 && blocked(p, o.to, glass - 0.12)) continue;
#endif
                vec3 w = p + cameraPosition;
                sum += lit * len * (0.35 + 1.3 * noise3(w * 1.7 + vec3(t * 0.05, -t * 0.03, t * 0.04))) * exp(-0.14 * glass);
            }
        }
        light += o.sun * sum * 0.0042 * p_shafts * (0.45 + 0.55 * phase(dot(dir, o.to), 0.45));
    }
    // Each flame's halo: its light gathered along the ray, in closed form.
    float night = out_ ? mix(1.0, 0.15, l.day) : 1.0;
    for (int i = 0; i < dc_light_count; i++) {
        if (hero(i)) continue; // no flame, no halo
        vec3 at, colour = torch_at(i, at);
        float b = dot(at, dir), h = sqrt(max(dot(at, at) - b * b, 0.01));
        float sum = (atan((far_ - b) / h) + atan(b / h)) / h;
        light += colour * sum * (dc_light_color[i].w > 1.0 ? 0.004 * torch_way(i, dir) : 0.010) * p_torch_glow * night * (1.0 - smoothstep(0.2, 1.3, length(at) / 60.0));
    }
    if (p_detail > 0.0) {
        float dry = 1.0 - clamp(dc_weather.y + dc_weather.z, 0.0, 1.0);
        float flies = p_fireflies * (out_ ? 1.0 - l.day : 1.0) * dry;
        if (flies > 0.01) light += specks(dir, far_, true) * to_linear(p_firefly_tint) * flies * 2.5;
        float dust = p_dust * (out_ ? l.day * dry : 0.6);
        if (dust > 0.01) light += specks(dir, far_, false) * p_dust_tint * (out_ ? l.sun + l.sky * 0.3 : vec3(0.35)) * dust;
    }
    if (bad(light)) light = vec3(0.0);
    /* RENDERTARGETS: 5 */
    gl_FragData[0] = vec4(light, through);
}
