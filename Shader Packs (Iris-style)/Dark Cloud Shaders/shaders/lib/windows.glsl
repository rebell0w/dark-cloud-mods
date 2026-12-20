// A room's windows: daylight or the moon through each pane, and the sun's own beam through those that face it.
// The game says where the panes are and what the clock is outside (dc_room, dc_windows); needs common.glsl first.
struct Outside {
    vec3 sun, sky, to; // the beam, the sky's light from the panes, the way to the sun
};

bool in_room() { return dc_room.x >= 0.0 && dc_room.y > 0.5; }

Outside outside_now() {
    Outside o;
    float turn = (dc_room.x - 6.0) / 12.0 * PI, up = sin(turn);
    float day = smoothstep(-0.10, 0.12, up), high = abs(up), low = 1.0 - smoothstep(0.35, 0.85, high);
    float clear = 1.0 - clamp(dc_weather.x, 0.0, 1.0);
    float slope = mix(0.38, 0.95, high); // never so steep that the beam only lands on the sill
    o.to = normalize(vec3(dc_room.z, slope, dc_room.w));
    o.sun = mix(p_moon_tint * 0.10, mix(p_sun_tint, p_golden, low) * 13.0, day) * smoothstep(0.02, 0.2, high) * clear;
    // The sky stays red in the glass until late in the evening, as the rooms' own evening windows do.
    float dusk = max(day, dc_room.x > 12.0 ? 1.0 - smoothstep(18.5, 23.0, dc_room.x) : 0.0);
    vec3 sky = mix(vec3(0.80, 0.94, 1.12), vec3(1.25, 0.78, 0.55), low * clear);
    o.sky = mix(p_moon_tint * 0.12, sky * 6.0, dusk) * mix(1.0, 0.55, 1.0 - clear);
    o.sun *= p_window_sun;
    // A room with a single small window has it opened wider, as the eye does.
    float glass = 0.0;
    for (int i = 0; i < int(dc_room.y); i++) glass += 4.0 * dc_windows[i * 2].w * dc_windows[i * 2 + 1].w;
    o.sky *= p_window * clamp(sqrt(5.0 / max(glass, 0.1)), 1.0, 2.4);
    return o;
}

void pane(int i, out vec3 at, out vec3 facing, out vec2 half_, out vec3 right, out vec3 up) {
    at = dc_windows[i * 2].xyz;
    facing = dc_windows[i * 2 + 1].xyz;
    half_ = vec2(dc_windows[i * 2].w, dc_windows[i * 2 + 1].w);
    right = normalize(cross(vec3(0.0, 1.0, 0.0), facing));
    up = cross(facing, right);
}

// How much of the beam gets to this point through a pane, with its bars; how far the glass is.
float pane_beam(int i, vec3 player, vec3 to, out float far_) {
    vec3 at, facing, right, up; vec2 half_;
    pane(i, at, facing, half_, right, up);
    float through = dot(to, facing);
    far_ = through > -0.05 ? 0.0 : dot(at - player, facing) / through;
    if (far_ <= 0.02) return 0.0;
    vec3 q = player + to * far_ - at;
    vec2 p = vec2(dot(q, right), dot(q, up));
    float soft = 0.010 + 0.016 * far_; // the sun is no point
    vec2 edge = smoothstep(half_ + soft, half_ - soft, abs(p));
    float lit = edge.x * edge.y;
    if (lit <= 0.0) return 0.0;
    // Two sashes of small panes, as the towns' windows are.
    const float BAR = 0.022;
    vec2 cell = half_ * vec2(0.5, 2.0 / 3.0), d = abs(fract(p / cell + vec2(0.0, 0.5) + 0.5) - 0.5) * cell;
    vec2 bar = 1.0 - smoothstep(vec2(BAR - soft * 0.6), vec2(BAR + soft), d);
    bar = 1.0 - 0.9 * min(BAR / soft, 1.0) * bar;
    return lit * bar.x * bar.y * smoothstep(0.05, 0.35, -through);
}
float beam(vec3 player, vec3 to, out float far_) {
    float most = 0.0, d;
    far_ = 0.0;
    for (int i = 0; i < int(dc_room.y); i++) {
        float lit = pane_beam(i, player, to, d);
        if (lit > most) { most = lit; far_ = d; }
    }
    return most;
}

// Where a look along dir from the eye goes through a pane's beam: from x to y, empty when y <= x.
vec2 beam_span(int i, vec3 dir, vec3 to, float far_) {
    vec3 at, facing, right, up; vec2 half_;
    pane(i, at, facing, half_, right, up);
    float through = dot(to, facing);
    vec2 span = vec2(0.0, through > -0.05 ? 0.0 : far_);
    // Carried along the sun onto the glass, a point of the look moves over it evenly.
    float t0 = dot(at, facing) / through, t1 = -dot(dir, facing) / through;
    vec3 from = to * t0 - at, step_ = dir + to * t1;
    vec2 p = vec2(dot(from, right), dot(from, up)), v = vec2(dot(step_, right), dot(step_, up)), wide = half_ + 0.12;
    v = mix(v, vec2(1e-5), lessThan(abs(v), vec2(1e-5)));
    vec2 a = (-wide - p) / v, b = (wide - p) / v;
    span = vec2(max(span.x, max(min(a.x, b.x), min(a.y, b.y))), min(span.y, min(max(a.x, b.x), max(a.y, b.y))));
    if (t1 > 1e-5) span.x = max(span.x, -t0 / t1);
    else if (t1 < -1e-5) span.y = min(span.y, -t0 / t1);
    else if (t0 <= 0.0) span.y = 0.0;
    return span;
}

// What a pane gives this surface from one point of it: the light, and the way and distance to that point.
float pane_light(int i, vec3 player, vec3 n, vec2 u, out vec3 to, out float far_) {
    vec3 at, facing, right, up; vec2 half_;
    pane(i, at, facing, half_, right, up);
    vec3 d = at + facing * 0.05 + right * half_.x * (u.x * 2.0 - 1.0) + up * half_.y * (u.y * 2.0 - 1.0) - player;
    far_ = length(d);
    to = d / max(far_, 1e-3);
    float area = 4.0 * half_.x * half_.y;
    // Gentler than the real fall-off: a room seen whole has to show both the sill and the far corner.
    return area * max(dot(n, to) * 0.85 + 0.15, 0.0) * max(-dot(to, facing), 0.0) / (1.2 * far_ * far_ + 3.0 * area);
}
