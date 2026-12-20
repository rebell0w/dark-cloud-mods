#version 120
// How much of the sun (or moon) each pixel sees: soft shadows that blur with the distance to what casts them, and a
// short look along the screen for what the map is too coarse for (grass, feet, pebbles).
varying vec2 texcoord;
#include "/lib/common.glsl"
#include "/lib/normal.glsl"
uniform sampler2D shadowtex0;
uniform sampler2D dc_water;
uniform sampler2D dc_water_depth;

float shadow_map(vec3 player, vec3 n, float ndl, float turn) {
    float away = length(player);
    vec3 at = player + n * (0.035 + 0.10 * (1.0 - ndl)) * (1.0 + away / 30.0);
    vec3 s = shadow_space(at);
    float z = s.z * 0.1 + 0.5 - 0.02 * SHADOW_PER_BLOCK;
    if (max(abs(s.x), abs(s.y)) > 0.98) return 1.0;
    const float per = 1.0 / shadowDistance; // clip units in a block
    int taps = max(int(p_shadow_taps), 4);
    // What stands in the way, and how far off.
    float search = 2.0 * per, sum = 0.0, found = 0.0;
    for (int i = 0; i < 6; i++) {
        float a = turn + float(i) * 2.3999632, r = sqrt((float(i) + 0.5) / 6.0);
        float d = textureLod(shadowtex0, shadow_warp(s.xy + vec2(cos(a), sin(a)) * r * search), 0.0).r;
        if (d < z - 0.1 * SHADOW_PER_BLOCK * r) { sum += z - d; found += 1.0; }
    }
    float gap = found > 0.0 ? sum / found / SHADOW_PER_BLOCK : 0.0; // blocks
    float wide = clamp(gap * p_softness, 0.025 * (1.0 + away / 25.0), 1.8) * per;
    float lit = 0.0;
    for (int i = 0; i < taps; i++) {
        float a = turn + float(i) * 2.3999632, r = sqrt((float(i) + 0.5) / float(taps));
        float d = textureLod(shadowtex0, shadow_warp(s.xy + vec2(cos(a), sin(a)) * r * wide), 0.0).r;
        lit += step(z - r * wide / per * 0.6 * SHADOW_PER_BLOCK, d);
    }
    return mix(lit / float(taps), 1.0, smoothstep(0.80, 0.98, max(abs(s.x), abs(s.y))));
}

float contact(vec3 vp, vec3 l, float dither) {
    float reach = min(0.02 * -vp.z + 0.25, 1.2);
    vec3 ray = mat3(gbufferModelView) * l * reach;
    for (int i = 0; i < 10; i++) {
        vec3 at = vp + ray * ((float(i) + dither) / 10.0);
        vec4 c = gbufferProjection * vec4(at, 1.0);
        vec2 uv = c.xy / c.w * 0.5 + 0.5;
        if (uv != clamp(uv, 0.0, 1.0)) break;
        float behind = view_pos(uv, texture(depthtex0, uv).r).z - at.z; // the surface there is nearer than the ray
        if (behind > 0.02 + 0.004 * -vp.z && behind < 0.35 + 0.01 * -vp.z) return float(i) / 10.0 * 0.5;
    }
    return 1.0;
}

void main() {
    bool wet = texture(dc_water, texcoord).w > 0.5;
    float depth = wet ? texture(dc_water_depth, texcoord).r : texture(depthtex0, texcoord).r;
    float seen = 1.0;
    if (depth < SKY && outdoors() && p_shadow_taps > 0.0) {
        vec3 vp = view_pos(texcoord, depth), player = to_player(vp);
        vec3 n = wet ? vec3(0.0, 1.0, 0.0) : world_normal(texcoord, vp);
        float ndl = dot(n, dc_sun.xyz);
        if (ndl <= 0.0) {
            // A leaf lit from behind still glows (composite1), if the sun gets to its other side.
            seen = p_leaf > 0.0 && !wet && foliage(texture(dc_albedo, texcoord).rgb) > 0.1 ? shadow_map(player, -n, -ndl, ign(gl_FragCoord.xy) * 2.0 * PI) : 0.0;
        } else {
            float dither = ign(gl_FragCoord.xy);
            seen = shadow_map(player, n, ndl, dither * 2.0 * PI);
            if (seen > 0.0 && p_detail > 0.0 && !wet && -vp.z < 60.0) seen *= mix(1.0, contact(vp, dc_sun.xyz, dither), p_contact);
        }
    }
    /* RENDERTARGETS: 4 */
    gl_FragData[0] = vec4(seen, 0.0, 0.0, 1.0);
}
