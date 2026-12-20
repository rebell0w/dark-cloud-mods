#version 120
// Light from the sky and off other surfaces, at half size: rgb what comes off them, w how open the pixel is.
// Traced through the scene where the GPU can, and through what is on screen for the rest (people, leaves).
varying vec2 texcoord;
#include "/lib/common.glsl"
#include "/lib/normal.glsl"
#include "/lib/windows.glsl"
uniform sampler2D shadowtex0;
uniform sampler2D dc_frame;

vec3 surface_light(vec3 at, vec2 uv, Light l, bool on_screen) {
    if (in_room()) {
        // The patch of sun on the floor lights the room from below, and the walls pass the windows' light on.
        Outside o = outside_now();
        float far_;
        vec3 colour = on_screen ? to_linear(texture(dc_albedo, uv).rgb) : vec3(0.16, 0.13, 0.10) * p_bounce_tint;
        return (on_screen ? to_linear(texture(dc_frame, uv).rgb) : vec3(0.02)) + colour * (o.sun * 0.6 * beam(at, o.to, far_) + o.sky * 0.06);
    }
    if (!outdoors()) return on_screen ? to_linear(texture(dc_frame, uv).rgb) : l.sky * 0.15 * p_bounce_tint;
    vec3 s = shadow_space(at);
    float sun = max(abs(s.x), abs(s.y)) > 0.98 ? 1.0 : step(s.z * 0.1 + 0.5 - 0.3 * SHADOW_PER_BLOCK, textureLod(shadowtex0, shadow_warp(s.xy), 0.0).r);
    vec3 colour = on_screen ? to_linear(texture(dc_albedo, uv).rgb) : vec3(0.22, 0.21, 0.17) * p_bounce_tint;
    return colour * (l.sky * 0.7 + l.sun * sun * 0.6);
}

bool project(vec3 player, out vec2 uv, out float z) {
    vec4 v = gbufferModelView * vec4(player, 1.0), c = gbufferProjection * v;
    uv = c.xy / c.w * 0.5 + 0.5;
    z = v.z;
    return c.w > 0.0 && uv == clamp(uv, 0.0, 1.0);
}

#ifdef DC_RAYTRACE
uniform accelerationStructureEXT dc_tlas;
float trace(vec3 from, vec3 dir, float far_) {
    rayQueryEXT q;
    rayQueryInitializeEXT(q, dc_tlas, gl_RayFlagsOpaqueEXT, 0xFF, from, 0.0, dir, far_);
    while (rayQueryProceedEXT(q)) {}
    return rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT ? -1.0 : rayQueryGetIntersectionTEXT(q, true);
}
#endif

void main() {
    float depth = texture(depthtex0, texcoord).r;
    vec4 found = vec4(0.0, 0.0, 0.0, 1.0);
    if (depth < SKY) {
        vec3 vp = view_pos(texcoord, depth), player = to_player(vp), n = world_normal(texcoord, vp);
        vec3 t = normalize(cross(abs(n.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0), n)), b = cross(n, t);
        vec3 from = player + n * (0.03 + 0.002 * length(player));
        Light l = light_now();
        float u1 = ign_t(gl_FragCoord.xy), u2 = ign_t(gl_FragCoord.yx + 47.0);
        // On screen: points in the half ball over the surface that something hides.
        int taps = int(p_screen_taps);
        float reach = min(0.6 + 0.06 * -vp.z, 2.5), hidden = 0.0;
        vec3 near_light = vec3(0.0);
        for (int i = 0; i < taps; i++) {
            float f = (float(i) + u1) / float(taps), a = (float(i) + u2) * 2.3999632, s = sqrt(f);
            vec3 dir = t * cos(a) * s + b * sin(a) * s + n * sqrt(1.0 - f);
            vec2 uv; float z;
            float r = fract(u2 + float(i) * 0.618034);
            if (!project(player + dir * reach * mix(0.08, 1.0, r * r), uv, z)) continue;
            vec3 hit = view_pos(uv, texture(depthtex0, uv).r);
            float over = hit.z - z;
            if (over > 0.02 + 0.003 * -vp.z) {
                float close = smoothstep(1.0, 0.0, (over - reach) / reach);
                hidden += close;
                near_light += close * surface_light(to_player(hit), uv, l, true);
            }
        }
        float open_near = taps > 0 ? 1.0 - hidden / float(taps) : 1.0;
        near_light /= max(float(taps), 1.0);
        found = vec4(near_light, open_near);
#ifdef DC_RAYTRACE
        int rays = int(p_rays);
        if (rays > 0) {
            float far_ = outdoors() ? 14.0 : 7.0, shut = 0.0;
            vec3 light = vec3(0.0);
            for (int i = 0; i < rays; i++) {
                float f = fract(u1 + float(i) * 0.754878), a = fract(u2 + float(i) * 0.569840) * 2.0 * PI, s = sqrt(f);
                vec3 dir = normalize(t * cos(a) * s + b * sin(a) * s + n * sqrt(1.0 - f));
                float d = trace(from, dir, far_);
                if (d < 0.0) continue;
                float w = outdoors() ? 1.0 - smoothstep(0.6, 1.0, d / far_) : (1.0 - d / far_) * (1.0 - d / far_);
                vec3 at = from + dir * d;
                vec2 uv; float z;
                bool seen = project(at, uv, z);
                seen = seen && abs(view_pos(uv, texture(depthtex0, uv).r).z - z) < 0.15 + 0.02 * -z;
                shut += w;
                light += w * surface_light(at - dir * 0.1, uv, l, seen);
            }
            found = vec4(light / float(rays), 1.0 - shut / float(rays));
            // People and leaves are not in the traced scene: what the screen knows of them still darkens.
            found.w *= mix(1.0, open_near, 0.55);
        }
#endif
        if (in_room()) {
            // The windows: of all the panes one is picked for a ray, the more it gives the more often.
            Outside o = outside_now();
            vec3 sum = vec3(0.0);
            int picks = max(int(p_rays), 1);
            for (int k = 0; k < picks; k++) {
                float all = 0.0, kept = 0.0, far_ = 0.0, u = fract(u1 + 0.618034 * float(k) + 0.31), v = fract(u2 + 0.754878 * float(k));
                vec3 to = vec3(0.0, 1.0, 0.0);
                vec2 on = vec2(fract(u1 * 7.13 + float(k) * 0.5), fract(u2 * 5.71 + float(k) * 0.37));
                for (int i = 0; i < int(dc_room.y); i++) {
                    vec3 way; float d, e = pane_light(i, from, n, on, way, d);
                    if (e <= 0.0) continue;
                    all += e;
                    if (u * all < e) { u = u * all / e; kept = e; to = way; far_ = d; }
                    else u = (u * all - e) / max(all - e, 1e-6);
                }
                if (kept <= 0.0) continue;
#ifdef DC_RAYTRACE
                if (p_rays > 0.0) { float d = trace(from, to, far_ - 0.12); if (d >= 0.0) continue; }
#endif
                sum += all * o.sky;
            }
            found.rgb += sum / float(picks);
        }
        if (outdoors() && p_detail > 0.0 && n.y > 0.5 && -vp.z < 45.0) {
            // Whoever stands here keeps some sky off the ground, or people would float where no sun draws their shadow.
            float under = 0.0;
            for (int i = 0; i < 3; i++) {
                float a = (float(i) + u2) * 2.3999632, lean = 0.6 * sqrt((float(i) + u1) / 3.0);
                for (int k = 0; k < 8; k++) {
                    float up = 0.4 + 1.3 * (float(k) + u1) / 8.0; // from above the grass to a head's height
                    vec2 uv; float z;
                    if (!project(player + vec3(cos(a) * lean, 1.0, sin(a) * lean) * up, uv, z)) break;
                    float over = view_pos(uv, texture(depthtex0, uv).r).z - z;
                    if (over > 0.03 + 0.003 * -vp.z && over < 0.5) { under += 1.0 - 0.5 * float(k) / 8.0; break; }
                }
            }
            found.w *= 1.0 - min(p_contact * under * 0.5, 0.75);
        }
        if (bad(found.rgb) || isnan(found.w)) found = vec4(0.0, 0.0, 0.0, 1.0);
        found.rgb = min(found.rgb, vec3(4.0));
    }
    /* RENDERTARGETS: 1 */
    gl_FragData[0] = found;
}
