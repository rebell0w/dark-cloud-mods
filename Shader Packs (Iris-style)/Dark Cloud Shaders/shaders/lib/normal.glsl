uniform sampler2D dc_albedo;
uniform sampler2D dc_normal;
// World normal of the shape itself, from neighbouring depths on the nearer side (no edge bending).
vec3 shape_normal(vec2 uv, vec3 vp) {
    vec2 px = 1.0 / vec2(viewWidth, viewHeight);
    vec3 l = view_pos(uv - vec2(px.x, 0.0), texture(depthtex0, uv - vec2(px.x, 0.0)).r);
    vec3 r = view_pos(uv + vec2(px.x, 0.0), texture(depthtex0, uv + vec2(px.x, 0.0)).r);
    vec3 u = view_pos(uv - vec2(0.0, px.y), texture(depthtex0, uv - vec2(0.0, px.y)).r);
    vec3 b = view_pos(uv + vec2(0.0, px.y), texture(depthtex0, uv + vec2(0.0, px.y)).r);
    vec3 dx = abs(r.z - vp.z) < abs(vp.z - l.z) ? r - vp : vp - l;
    vec3 dy = abs(b.z - vp.z) < abs(vp.z - u.z) ? b - vp : vp - u;
    vec3 nv = cross(dy, dx);
    nv = dot(nv, nv) > 0.0 ? normalize(nv) : vec3(0.0, 0.0, 1.0);
    if (dot(nv, vp) > 0.0) nv = -nv;
    return mat3(gbufferModelViewInverse) * nv;
}
// World normal: the mesh's where known, else the shape's.
vec3 world_normal(vec2 uv, vec3 vp) {
    vec4 n = texture(dc_normal, uv);
    float len = length(n.xyz);
    if (n.w > 0.5 && len > 1e-3 && len < 1e30) return n.xyz / len;
    return shape_normal(uv, vp);
}

// A sea that is the ground's own model: it would be lit as sand.
bool open_sea(vec2 uv, float depth) {
    if (p_sea <= 0.0 || !outdoors()) return false;
    vec3 vp = view_pos(uv, depth), player = to_player(vp);
    vec3 paint = texture(dc_albedo, uv).rgb; // blue: the tide (Water Remaster) takes it 0.6 up and down, past sand and low jetties
    return abs(player.y + cameraPosition.y - p_sea) < 0.85 + 0.0005 * length(player) && paint.b > 1.3 * paint.r && world_normal(uv, vp).y > 0.9;
}

// Relief: the surface's own picture read as height (its dark joints lie deep), so that light falls across it. Steps of one
// size in the world, whatever the distance; a step that leaves the surface counts for nothing.
vec3 relief(vec2 uv, vec3 player, vec3 n) {
    float far_ = length(player), step_ = 0.045, keep = p_relief * smoothstep(1.2, 3.5, far_) * (1.0 - smoothstep(14.0, 34.0, far_)); // nose to the wall it would show the pixels
    if (keep <= 0.0) return n;
    vec2 d = vec2(gbufferProjection[0][0], gbufferProjection[1][1]) * 0.5 * step_ / max(far_, 0.5);
    d = max(d, 1.0 / vec2(viewWidth, viewHeight));
    float plane = dot(n, player);
    vec3 at[4]; float h[4];
    for (int i = 0; i < 4; i++) {
        vec2 q = uv + (i < 2 ? vec2(i == 0 ? -d.x : d.x, 0.0) : vec2(0.0, i == 2 ? -d.y : d.y));
        vec3 ray = view_dir(q);
        float slant = dot(n, ray), along = abs(slant) > 0.02 ? plane / slant : -1.0;
        float seen = length(view_pos(q, texture(depthtex0, q).r));
        if (along <= 0.0 || abs(along - seen) > 0.06 + 0.02 * far_) return n;
        at[i] = ray * along;
        h[i] = sqrt(luma(texture(dc_albedo, q).rgb));
    }
    vec3 px = at[1] - at[0], py = at[3] - at[2], a = cross(py, n), b = cross(n, px);
    float det = dot(px, a);
    if (abs(det) < 1e-9) return n;
    vec3 slope = (a * (h[1] - h[0]) + b * (h[3] - h[2])) / det * keep;
    slope *= min(1.0, 1.1 / max(length(slope), 1e-4));
    return normalize(n - slope);
}
