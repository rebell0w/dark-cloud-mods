#version 120
// Wet ground: puddles that fill with the rain and mirror what stands round them, a sheen on the stone between, and
// damp floors underground that catch the flames.
varying vec2 texcoord;
#include "/lib/common.glsl"
#include "/lib/normal.glsl"
#include "/lib/torches.glsl"
#include "/lib/trace.glsl"
uniform sampler2D colortex0;
uniform sampler2D colortex11;
uniform sampler2D dc_water;

// Rings where drops land: one to a cell, each at its own time. The slope they give the water.
vec2 ripples(vec2 w, float t) {
    vec2 sum = vec2(0.0);
    for (int k = 0; k < 2; k++) {
        vec2 g = w * 1.7 + float(k) * vec2(0.5, 0.37), cell = floor(g);
        float turn = t * 1.3 + hash1(vec3(cell, float(k))), age = fract(turn);
        vec2 at = fract(g) - 0.5 - (hash3(vec3(cell, floor(turn) + float(k) * 9.0)).xy - 0.5) * 0.4;
        float d = length(at), ring = d - age * 0.32;
        sum += at / max(d, 1e-3) * sin(ring * 70.0) * exp(-ring * ring * 900.0) * (1.0 - age);
    }
    return sum;
}

// What a ray from here meets on the screen: rgb, and how sure (0: it left the picture, or passed behind something).
vec4 mirrored(vec3 vp, vec3 dir, float dither, float rough) {
    int steps = int(p_reflect);
    float far_ = 45.0, last = 0.0;
    for (int i = 0; i < steps; i++) {
        float f = (float(i) + 0.6 + 0.3 * dither) / float(steps), at = 0.05 + far_ * f * f * f;
        vec4 c = gbufferProjection * vec4(vp + dir * at, 1.0);
        vec2 uv = c.xy / c.w * 0.5 + 0.5;
        if (c.w <= 0.0 || uv != clamp(uv, 0.0, 1.0)) break;
        float ray = vp.z + dir.z * at, over = view_pos(uv, texture(depthtex0, uv).r).z - ray;
        if (over > 0.0) {
            float lo = last, hi = at; // close in on the surface
            for (int k = 0; k < 5; k++) {
                float mid = (lo + hi) * 0.5;
                c = gbufferProjection * vec4(vp + dir * mid, 1.0);
                uv = c.xy / c.w * 0.5 + 0.5;
                over = view_pos(uv, texture(depthtex0, uv).r).z - (vp.z + dir.z * mid);
                if (over > 0.0) hi = mid; else lo = mid;
            }
            // Passing behind something is no hit, nor is a face turned the way the ray goes.
            vec4 theirs = texture(dc_normal, uv);
            if (abs(over) > 0.06 + 0.5 * (hi - lo) + 0.015 * hi || (theirs.w > 0.5 && dot(mat3(gbufferModelView) * theirs.xyz, dir) > 0.05)) { last = at; continue; }
            vec2 edge = min(uv, 1.0 - uv);
            // Rough wet ground draws lights out towards the eye.
            vec3 sum = vec3(0.0);
            for (int k = 0; k < 7; k++) sum += min(texture(colortex0, clamp(uv + vec2(0.0, (float(k) - 3.0 + dither - 0.5) * 0.016 * rough * min(hi * 0.25, 1.0)), 0.0, 1.0)).rgb, vec3(4.0));
            return vec4(sum / 7.0, smoothstep(0.0, 0.08, min(edge.x, edge.y)));
        }
        last = at;
    }
    return vec4(0.0);
}

void main() {
    vec4 c = texture(colortex0, texcoord);
    float depth = texture(depthtex0, texcoord).r;
    bool out_ = outdoors();
    float wet = out_ ? p_wet * texelFetch(colortex11, ivec2(0), 0).b : p_damp;
    if (wet > 0.01 && depth < SKY && c.a < 90.0 && texture(dc_water, texcoord).w < 0.5 && !open_sea(texcoord, depth)) {
        vec3 vp = view_pos(texcoord, depth), player = to_player(vp), n = world_normal(texcoord, vp), dir = normalize(player);
        vec3 albedo = texture(dc_albedo, texcoord).rgb, world = player + cameraPosition;
        // Level by its light and by its shape: trees on upright cards are lit as if they lay flat.
        float flat_ = smoothstep(0.75, 0.97, n.y);
        if (flat_ > 0.0) flat_ *= smoothstep(0.55, 0.85, shape_normal(texcoord, vp).y);
        // Grass and leaves hold no water, and earth drinks most of it: stone shines.
        float earth = smoothstep(0.25, 0.50, (albedo.r - albedo.b) / max(albedo.r, 0.02));
        wet *= flat_ * (1.0 - foliage(albedo)) * (1.0 - smoothstep(50.0, 90.0, c.a));
#ifdef DC_RAYTRACE
        if (out_ && wet > 0.01 && p_rays > 0.0 && blocked(player + n * 0.1, normalize(vec3(0.12, 1.0, 0.05)), 25.0)) wet *= 0.15; // dry under a roof
#endif
        if (wet > 0.01) {
            float low = noise3(world * vec3(0.22, 0.05, 0.22)) * 0.65 + noise3(world * vec3(0.9, 0.1, 0.9) + 7.0) * 0.35 - luma(albedo) * 0.18;
            float pool = out_ ? smoothstep(0.62 - 0.17 * wet, 0.70 - 0.12 * wet, low) * smoothstep(0.97, 0.995, n.y) : 0.35 * smoothstep(0.35, 0.6, low);
            if (out_) pool *= 1.0 - 0.5 * earth;
            vec2 slope = (vec2(noise3(world * 5.0), noise3(world * 5.0 + 31.0)) - 0.5) * mix(0.07, 0.0, pool);
            if (out_ && c.a < 30.0) slope += ripples(world.xz, frameTimeCounter) * 0.22 * pool * clamp(dc_weather.y * 1.5, 0.0, 1.0) * (1.0 - smoothstep(12.0, 30.0, c.a));
            vec3 m = normalize(n + vec3(slope.x, 0.0, slope.y)), r = reflect(dir, m);
            r.y = max(r.y, 0.02);
            r = normalize(r);
            float face = clamp(1.0 - dot(-dir, m), 0.0, 1.0), strength = (0.04 + 0.96 * face * face * face * face * face) * mix(out_ ? 0.45 - 0.25 * earth : 0.45, 1.0, pool) * wet;
            vec4 seen = mirrored(vp + mat3(gbufferModelView) * n * 0.03, normalize(mat3(gbufferModelView) * r), ign(gl_FragCoord.xy), 1.0 - pool);
            Light l = light_now();
            vec3 sky = out_ ? mix(dc_fog_color.w > 0.5 ? to_linear(dc_fog_color.rgb) : l.sky, l.sky, 0.5) * p_sky_tint : vec3(0.0);
#ifdef DC_RAYTRACE
            if (out_ && seen.w < 0.99 && p_rays > 0.0 && blocked(player + n * 0.05, r, 60.0)) sky *= 0.35;
#endif
            vec3 shine = mix(sky, seen.rgb, seen.w);
            c.rgb *= 1.0 - 0.45 * pool * wet; // water darkens what it covers
            c.rgb = mix(c.rgb, shine, strength);
            // The flames themselves, drawn out along the wet.
            for (int i = 0; i < dc_light_count; i++) {
                vec3 at, colour = torch_at(i, at), to = at - player;
                float d = length(to), x = d / (p_torch_radius * 1.6);
                if (x >= 1.0) continue;
                float s = pow(max(dot(r, to / max(d, 1e-3)), 0.0), mix(28.0, 260.0, pool)) * (1.0 - x * x) / (1.0 + 0.04 * d * d);
                s *= torch_way(i, to / max(d, 1e-3));
                if (s < 0.004) continue;
#ifdef DC_RAYTRACE
                if (p_rays > 0.0 && d > 0.9 && blocked(player + n * 0.05, to / d, d - 0.8)) continue;
#endif
                c.rgb += colour * s * wet * (out_ ? mix(1.0, 0.2, l.day) : 1.0) * mix(0.35, 1.2, pool) * (0.25 + 0.75 * face) * p_torch * 2.0;
            }
        }
        if (bad(c.rgb)) c.rgb = texture(colortex0, texcoord).rgb;
    }
    if (p_debug > 7.5) c.rgb = to_linear(vec3(texelFetch(colortex11, ivec2(0), 0).b));
    /* RENDERTARGETS: 0 */
    gl_FragData[0] = c;
}
