#version 460
#extension GL_GOOGLE_include_directive : require
// Celestial Terra mod: the sky, a pixel at a time (gfx/celestial.cpp): the air's colours, stars, moons, the rare
// things of the night, then the cloud map over them all.

#include "celestial.glsl"
#include "celestial_stars.glsl"

layout(location = 0) out vec4 o_color;

float g_pixel; // a pixel's size, radians

// ---- Stars -----------------------------------------------------------------------------------------

vec2 Folded(vec3 d) { // the sphere laid on a square (octahedral)
    d /= abs(d.x) + abs(d.y) + abs(d.z);
    return d.y >= 0.0 ? d.xz : (1.0 - abs(d.zx)) * (step(0.0, d.xz) * 2.0 - 1.0);
}
vec3 Unfolded(vec2 p) {
    vec3 d = vec3(p.x, 1.0 - abs(p.x) - abs(p.y), p.y);
    if (d.y < 0.0) { d.xz = (1.0 - abs(d.zx)) * (step(0.0, d.xz) * 2.0 - 1.0); }
    return normalize(d);
}

// A star's light at an angle from it: never smaller than a pixel (it would flicker), dimmer instead.
float Point(float angle, float radius) {
    float r = max(radius, 0.85 * g_pixel);
    return exp(-angle * angle / (r * r)) * min(radius * radius / (r * r) * 2.5, 1.0);
}
vec3 StarColor(float h) {
    return h < 0.2 ? vec3(1.0, 0.74, 0.5) : h < 0.45 ? vec3(1.0, 0.92, 0.78) : h < 0.8 ? vec3(0.92, 0.95, 1.0) : vec3(0.64, 0.78, 1.0);
}

vec3 StarLayer(vec3 d, float cells, float share, float bright, float radius, int seed) {
    vec2  p = (Folded(d) * 0.5 + 0.5) * cells;
    ivec2 cell = ivec2(floor(p));
    vec3  h = Hash3(ivec3(cell, seed)), k = Hash3(ivec3(cell, seed + 57));
    if (h.z > share) { return vec3(0.0); }
    vec3  star = Unfolded((vec2(cell) + 0.2 + 0.6 * h.xy) / cells * 2.0 - 1.0);
    float m = 0.25 + 0.75 * k.x * k.x * k.x;
    float twinkle = 1.0 + L.stars.z * (0.5 - 0.35 * d.y) * sin(L.star_turn[2].w * (2.0 + 5.0 * k.y) + 40.0 * k.z) * sin(L.star_turn[2].w * 1.3 + 17.0 * k.x);
    return StarColor(k.y) * bright * m * max(twinkle, 0.0) * Point(distance(d, star), radius * (0.7 + 0.6 * m));
}

vec3 Night(vec3 d, float height) {
    vec3  s = vec3(dot(L.star_turn[0].xyz, d), dot(L.star_turn[1].xyz, d), dot(L.star_turn[2].xyz, d));
    // The galaxy: a band along star space's equator, its heart at longitude 0, rifts of dust down its middle.
    float b = s.y + 0.05 * sin(atan(s.x, s.z) * 2.0), heart = exp(-dot(s - vec3(0.0, 0.0, 1.0), s - vec3(0.0, 0.0, 1.0)) * 1.3);
    float band = exp(-b * b / (0.028 + 0.05 * heart));
    vec3  galaxy = vec3(0.0);
    if (band > 0.01 && L.stars.y > 0.0) {
        float cloudy = Fbm3(s * 5.0 + 1.7 * Noise3(s * 3.0), 6), rift = Fbm3(s * vec3(7.0, 13.0, 7.0) + 9.0, 5);
        float dust = smoothstep(0.46, 0.66, rift) * exp(-b * b / 0.013);
        float glow = band * (0.18 + 1.5 * smoothstep(0.3, 0.85, cloudy)) * (1.0 - 0.82 * dust) * (0.55 + 1.2 * heart);
        vec3  tint = mix(vec3(0.34, 0.45, 0.95), vec3(1.0, 0.72, 0.56), clamp(heart * 1.1 + 0.25 * (cloudy - 0.5), 0.0, 1.0));
        tint = mix(tint, vec3(0.95, 0.38, 0.66), 0.5 * smoothstep(0.58, 0.8, Fbm3(s * 9.0 + 4.0, 4)));
        galaxy = tint * glow * 0.2 * L.stars.y;
    }
    float many = L.stars.w;
    vec3  light = StarLayer(s, 40.0, 0.13 * many, 1.9, 0.0012, 1) + StarLayer(s, 100.0, 0.13 * many, 0.8, 0.0008, 2) +
                  StarLayer(s, 230.0, (0.07 + 0.3 * band) * many, 0.36, 0.00065, 3);
    if (many > 0.8) { light += StarLayer(s, 420.0, (0.05 + 0.5 * band) * many, 0.24, 0.00055, 4); }
    for (int i = 0; i < kFigures.length(); i++) {
        float a = distance(s, kFigures[i].xyz);
        if (a < 0.03) {
            float m = kFigures[i].w * L.star_turn[1].w;
            vec3  h = Hash3(ivec3(i, 5, 9));
            float twinkle = 1.0 + 0.6 * L.stars.z * sin(L.star_turn[2].w * (1.5 + 2.0 * h.y) + 30.0 * h.z);
            light += mix(StarColor(h.x), vec3(1.0), 0.3) * m * twinkle * (1.9 * Point(a, 0.0016) + 0.045 * exp(-a * a / 0.00004) + 0.02 * exp(-a / 0.005));
        }
    }
    // The Celestial Bloom: veils of colour opening between the stars.
    if (L.star_turn[0].w > 0.0) {
        vec3  w = s * 2.1 + vec3(0.0, 0.02 * L.star_turn[2].w * 0.2, 0.0);
        vec3  q = vec3(Fbm3(w, 4), Fbm3(w + 5.2, 4), Fbm3(w + 11.7, 4));
        float f = Fbm3(w + 2.6 * q, 5), open = smoothstep(0.42, 0.78, f), fold = 1.0 - abs(2.0 * Fbm3(w * 2.0 + 3.0 * q.zxy, 4) - 1.0);
        vec3  c = mix(vec3(0.1, 0.5, 0.8), vec3(0.85, 0.2, 0.62), smoothstep(0.38, 0.62, q.x));
        c = mix(c, vec3(1.0, 0.62, 0.25), smoothstep(0.55, 0.7, q.y) * 0.8);
        c = mix(c, vec3(0.2, 0.85, 0.65), smoothstep(0.55, 0.72, q.z) * 0.7);
        galaxy += L.star_turn[0].w * c * open * (0.1 + 0.36 * pow(fold, 5.0));
    }
    // Low stars drown in the air.
    return (light * L.stars.x + galaxy) * mix(0.12, 1.0, smoothstep(0.0, 0.3, height));
}

// ---- The moons and Terra ---------------------------------------------------------------------------

// Craters: bowls with bright rims, in cells of a size over the ball; also how they tilt the ground.
float Craters(vec3 p, float scale, inout vec3 tilt) {
    p *= scale;
    ivec3 i = ivec3(floor(p));
    float ground = 0.0;
    for (int k = 0; k < 27; k++) {
        ivec3 c = i + ivec3(k % 3, (k / 3) % 3, k / 9) - 1;
        vec3  h = Hash3(c), to = p - (vec3(c) + h);
        float r = 0.16 + 0.3 * fract(h.x * 7.31), at = length(to) / r;
        if (at < 1.5 && fract(h.y * 13.7) < 0.62) {
            float rim = exp(-(at - 1.0) * (at - 1.0) * 40.0), bowl = 1.0 - smoothstep(0.35, 0.98, at), young = h.z * h.z;
            ground += (rim * 0.3 - bowl * 0.55) * (0.35 + 0.65 * young) + 0.22 * young * exp(-at * at * 1.6);
            tilt += to / r * (bowl * 1.1 - 0.7 * rim * sign(at - 1.0)) * 0.55;
        }
    }
    return ground;
}

// How far a ball covers the pixel; n is its surface there, seen from here.
float Ball(vec3 d, vec3 to, float radius, out vec3 n, out vec2 flat_) {
    vec3 right = normalize(cross(vec3(0.0, 1.0, 0.001), to)), up = cross(to, right);
    flat_ = vec2(dot(d, right), dot(d, up)) / sin(radius);
    float r = length(flat_);
    n = normalize(flat_.x * right + flat_.y * up - sqrt(max(1.0 - r * r, 0.0)) * to);
    return dot(d, to) > 0.0 ? 1.0 - smoothstep(1.0 - 1.4 * g_pixel / radius, 1.0 + 0.6 * g_pixel / radius, r) : 0.0;
}

// The two moons as the game paints them: the great cream one, scarred by seas, and the small pale blue one.
void Moon(int i, vec3 d, vec3 behind, inout vec3 sky) {
    vec4 m = L.moon[i];
    if (m.w <= 0.0) { return; }
    float angle = acos(clamp(dot(d, m.xyz), -1.0, 1.0));
    float shine = L.moon_light[i].w;
    vec3  cream = i == 0 ? vec3(1.0, 0.87, 0.56) : vec3(0.58, 0.85, 1.0);
    // Its glow in the air, wider the more of it is lit.
    float lit = 0.5 - 0.5 * dot(m.xyz, L.moon_light[i].xyz);
    float eclipsed = i == 0 ? 1.0 - 0.9 * smoothstep(m.w * 1.9, m.w * 0.6, acos(clamp(dot(m.xyz, -L.sun.xyz), -1.0, 1.0))) : 1.0;
    vec3  glow = cream * shine * lit * lit * eclipsed * (0.11 * exp(-max(angle - m.w, 0.0) / (m.w * 1.1)) + 0.035 * exp(-angle / (m.w * 4.5))) * step(-0.05, m.y);
    sky += glow;
    if (angle > m.w * 1.06) { return; }
    vec3  n;
    vec2  at;
    float cover = Ball(d, m.xyz, m.w, n, at);
    vec3  p = vec3(at, sqrt(max(1.0 - dot(at, at), 0.0))); // it always turns the same face this way
    vec3  tilt = vec3(0.0), rock, sea;
    float ground;
    if (i == 0) {
        float seas = smoothstep(0.46, 0.64, Fbm3(p * 1.7 + vec3(3.1, 7.7, 1.9), 5));
        ground = Craters(p + 4.0, 2.2, tilt) * 0.55 + Craters(p + 9.0, 5.0, tilt) * 0.6 + Craters(p + 1.0, 11.0, tilt) * 0.5 * (1.0 - 0.6 * seas);
        rock = mix(vec3(0.82, 0.68, 0.4), vec3(1.0, 0.9, 0.66), Fbm3(p * 5.0, 4));
        rock = mix(rock, vec3(0.46, 0.36, 0.2), seas * 0.72);
    } else {
        float frost = Fbm3(p * vec3(2.6, 3.4, 2.6) + 1.3 * Noise3(p * 2.2 + 8.0), 5);
        ground = Craters(p + 2.0, 3.6, tilt) * 0.55 + Craters(p + 6.0, 8.0, tilt) * 0.4;
        rock = mix(vec3(0.42, 0.66, 0.82), vec3(0.8, 0.95, 1.0), smoothstep(0.25, 0.75, frost));
    }
    rock *= max(1.0 + 0.5 * ground, 0.2);
    vec3  right = normalize(cross(vec3(0.0, 1.0, 0.001), m.xyz)), up = cross(m.xyz, right);
    vec3  bent = normalize(n + 0.3 * (tilt.x * right + tilt.y * up - tilt.z * m.xyz));
    float face = dot(n, L.moon_light[i].xyz), day = smoothstep(-0.06, 0.3, face) * mix(1.0, clamp(0.35 + 1.1 * dot(bent, L.moon_light[i].xyz), 0.0, 1.6), 0.75);
    // Terra's shadow, round and red, in a lunar eclipse.
    float from = i == 0 ? acos(clamp(dot(d, -L.sun.xyz), -1.0, 1.0)) : 1.0, inside = 1.0 - smoothstep(0.058, 0.07, from);
    vec3  shadow = mix(vec3(1.0), mix(vec3(0.36, 0.075, 0.03), vec3(0.17, 0.02, 0.012), 1.0 - from / 0.07), inside);
    vec3  moon = rock * day * shadow * shine * 0.9 * (0.72 + 0.28 * p.z);
    moon += rock * vec3(0.5, 0.65, 1.0) * 0.016 * (1.0 - day) * (1.0 - L.sun_color.w); // the light Terra throws back
    // By day the air lies in front of it: only its lit part stands out, and nothing is seen of its dark.
    sky = mix(sky, (behind + glow * 0.95) * (1.0 - 0.25 * day * L.sun_color.w) + moon * mix(1.0, 0.62, L.sun_color.w) * mix(vec3(0.95, 0.56, 0.3), vec3(1.0), smoothstep(-0.02, 0.5, m.y)), cover);
}

// Terra over Yellow Drops: seas, land, weather, and the thin blue line of its air.
void Terra(vec3 d, inout vec3 sky) {
    float angle = acos(clamp(dot(d, L.terra.xyz), -1.0, 1.0)), r = L.terra.w, time = L.star_turn[2].w;
    if (angle > r * 2.6) { return; }
    vec3 sun = normalize(vec3(L.moon_light[0].xyz));
    vec3 side = normalize(d - L.terra.xyz * dot(d, L.terra.xyz) + 1e-6);
    float toward = smoothstep(-0.5, 0.9, dot(side, sun));
    sky += vec3(0.16, 0.42, 1.0) * toward * (0.55 * exp(-max(angle - r, 0.0) / (r * 0.045)) + 0.1 * exp(-max(angle - r, 0.0) / (r * 0.3)));
    if (angle > r * 1.02) { return; }
    vec3  n;
    vec2  at;
    float cover = Ball(d, L.terra.xyz, r, n, at);
    vec3  p = vec3(at, sqrt(max(1.0 - dot(at, at), 0.0)));
    float turn = time * 0.004;
    vec3  g = vec3(cos(turn) * p.x + sin(turn) * p.z, p.y * 0.94 + p.x * 0.34, cos(turn) * p.z - sin(turn) * p.x);
    float land = Fbm3(g * 1.9 + vec3(1.2, 5.1, 2.0), 6), height = smoothstep(0.5, 0.56, land);
    vec3  ground = mix(vec3(0.06, 0.2, 0.05), vec3(0.42, 0.33, 0.16), smoothstep(0.35, 0.65, Fbm3(g * 3.0 + 9.0, 4)));
    ground = mix(ground, vec3(0.85, 0.9, 0.95), smoothstep(0.72, 0.86, abs(g.y) + 0.1 * (land - 0.5)));
    vec3  sea = mix(vec3(0.004, 0.03, 0.16), vec3(0.01, 0.15, 0.36), smoothstep(0.36, 0.52, land));
    vec3  w = g * 2.4 + vec3(turn * 1.5, 0.0, 0.0);
    vec3  swirl = vec3(Fbm3(w, 4), Fbm3(w + 4.0, 4), Fbm3(w + 8.0, 4));
    float clouds = smoothstep(0.46, 0.74, Fbm3(w * vec3(1.0, 1.9, 1.0) + 2.2 * swirl, 6));
    float lit = dot(n, sun), day = smoothstep(-0.12, 0.35, lit) * (0.25 + 0.95 * max(lit, 0.0));
    vec3  bounce = reflect(d, n);
    vec3  c = mix(sea, ground, height) + (1.0 - height) * vec3(1.0, 0.9, 0.7) * pow(max(dot(bounce, sun), 0.0), 60.0) * 0.7;
    c = mix(c, vec3(0.95), clouds * 0.92) * day;
    c += (1.0 - smoothstep(-0.25, 0.05, lit)) * height * (1.0 - clouds) * vec3(1.0, 0.6, 0.22) * 0.3 * smoothstep(0.74, 0.8, Noise3(g * 34.0)); // towns at night
    float rim = pow(1.0 - clamp(-dot(n, d), 0.0, 1.0), 2.5);
    c += vec3(0.2, 0.5, 1.0) * rim * smoothstep(-0.35, 0.5, lit) * 0.9 + vec3(0.9, 0.35, 0.12) * 0.12 * exp(-lit * lit * 90.0);
    sky = mix(sky, c, cover);
}

// ---- The night's rare things -----------------------------------------------------------------------

// Curtains: folds of light hanging from a height, walked through a sheet at a time.
vec3 Aurora(vec3 d, vec2 at) {
    float steps = L.kind.w, veil = L.aurora.y, time = L.aurora.w;
    if (d.y < 0.015) { return vec3(0.0); }
    vec3  sum = vec3(0.0);
    float jitter = Dither(at) + 0.5, held = 0.0;
    float side = mix(smoothstep(-0.35, 0.75, dot(normalize(d.xz + 1e-5), vec2(sin(L.aurora.z), cos(L.aurora.z)))), 1.0, 0.75 * veil);
    if (side <= 0.0) { return vec3(0.0); }
    for (float i = 0.0; i < steps; i++) {
        float h = (i + jitter) / steps;               // 0 the curtain's foot .. 1 its top
        vec2  p = d.xz * ((1.0 + 1.5 * h) / (d.y + 0.16 + 0.09 * d.y));
        vec2  q = p * 0.62 + vec2(time * 0.006, -time * 0.0035) + L.lights.w; // another night's are others
        float patch_ = smoothstep(0.3, 0.7, Noise2(q * 0.55 + 13.0 + time * 0.008)), light = 0.0;
        if (patch_ > 0.01) {
            vec2  bend = vec2(Noise2(q * 1.3 + time * 0.012), Noise2(q * 1.3 + 37.0 - time * 0.01)) - 0.5;
            vec2  f = q + bend * 1.5;
            float fold = 1.0 - abs(2.0 * Noise2(f * vec2(1.0, 2.4)) - 1.0), second = 1.0 - abs(2.0 * Noise2(f * vec2(1.4, 2.9) + 71.0) - 1.0);
            float line = pow(fold, 14.0) + 0.6 * pow(second, 18.0);
            if (line > 0.004) {
                float rays = 0.55 + 0.45 * Noise2(vec2(dot(f, vec2(19.0, 8.0)), time * 0.12));
                light = line * rays * patch_ * exp(-h * mix(3.4, 2.2, veil)) * smoothstep(0.0, 0.06, h);
            }
        }
        // One great curtain always stands across the north, winding.
        vec2  to = vec2(sin(L.aurora.z), cos(L.aurora.z));
        float along = dot(p, vec2(to.y, -to.x)), across = dot(p, to) - 2.5 - 1.5 * (Noise2(vec2(along * 0.42 + L.lights.w, time * 0.02)) - 0.5) - 0.5 * (Noise2(vec2(along * 1.7, time * 0.05 + 7.0)) - 0.5);
        if (abs(across) < 0.5) {
            float rays = 0.45 + 0.55 * Noise2(vec2(along * 11.0, time * 0.15)), part = 0.45 + 0.55 * smoothstep(0.25, 0.65, Noise2(vec2(along * 0.6 - time * 0.02, 5.0)));
            light += 0.85 * exp(-across * across / 0.012) * rays * part * exp(-along * along * 0.035) * exp(-h * mix(2.6, 1.8, veil)) * smoothstep(0.0, 0.06, h);
        }
        held = mix(held, light, 0.5); // smooth from sheet to sheet
        vec3 green = mix(vec3(0.12, 1.0, 0.42), vec3(0.42, 0.22, 0.95), smoothstep(0.18, 0.8, h));
        vec3 violet = mix(vec3(0.1, 0.95, 0.88), vec3(0.72, 0.18, 1.0), smoothstep(0.08, 0.55, h));
        sum += held * mix(green, violet, veil);
    }
    float glow = 0.1 * smoothstep(0.0, 0.2, d.y) * exp(-d.y * 2.2);
    sum = sum * (5.2 / steps) + glow * mix(vec3(0.05, 0.4, 0.2), vec3(0.2, 0.25, 0.55), veil) * 0.35;
    return sum * L.aurora.x * side * smoothstep(0.015, 0.14, d.y);
}

// A line of light from a (bright) to b (gone), w wide.
float Streak(vec3 d, vec3 a, vec3 b, float w) {
    vec3  ab = b - a;
    float t = clamp(dot(d - a, ab) / max(dot(ab, ab), 1e-9), 0.0, 1.0), r = max(w * (1.0 - 0.6 * t), 0.8 * g_pixel);
    float far = distance(d, a + ab * t);
    return exp(-far * far / (r * r)) * (1.0 - t) * (1.0 - t) * min(w / r, 1.0);
}

vec3 Meteors(vec3 d) {
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 8; i++) {
        float b = L.meteor[i].w;
        if (b <= 0.0 || dot(d, L.meteor[i].xyz) < 0.7) { continue; }
        float a = distance(d, L.meteor[i].xyz);
        sum += b * (mix(vec3(0.55, 0.9, 1.0), vec3(1.0, 0.95, 0.85), exp(-a * 12.0)) * 1.1 * Streak(d, L.meteor[i].xyz, L.meteor_tail[i].xyz, 0.0016) +
                    vec3(0.8, 0.95, 1.0) * 0.5 * exp(-a * a / 0.000018));
    }
    return sum;
}

vec3 Comet(vec3 d) {
    float a = distance(d, L.comet.xyz), gold = L.comet_tail.w;
    if (a > 1.0) { return vec3(0.0); }
    vec3  along = L.comet_tail.xyz - L.comet.xyz;
    float len = length(along);
    along /= len;
    vec3  off = d - L.comet.xyz, side = normalize(cross(along, L.comet.xyz));
    float t = dot(off, along) / len, s = dot(off, side) / len;
    vec3  dust = mix(vec3(0.95, 0.9, 0.78), vec3(1.0, 0.72, 0.3), gold), ion = mix(vec3(0.3, 0.65, 1.0), vec3(0.5, 0.95, 0.85), gold);
    vec3  sum = mix(vec3(0.8, 1.0, 0.95), vec3(1.0, 0.9, 0.65), gold) * (1.3 * exp(-a * a / 0.00003) + 0.3 * exp(-a / 0.011));
    if (t > 0.0) {
        float bend = s - 0.16 * t * t, wide = 0.012 + 0.15 * t;
        float strands = 0.65 + 0.35 * Noise2(vec2(bend / wide * 7.0, t * 3.0 - L.star_turn[2].w * 0.03));
        sum += dust * 0.5 * exp(-bend * bend / (wide * wide)) * exp(-t * 2.4) * strands * smoothstep(1.25, 0.5, t) * (0.03 / (0.03 + wide * 0.35));
        float thin = 0.007 + 0.028 * t, ray = s + 0.05 * t;
        sum += ion * 0.38 * exp(-ray * ray / (thin * thin)) * exp(-t * 1.7) * smoothstep(1.4, 0.7, t) * (0.7 + 0.3 * Noise2(vec2(ray / thin * 3.0, t * 9.0 - L.star_turn[2].w * 0.2)));
    }
    return sum * L.comet.w;
}

// Atla Rain: tiny lights, in the colours of the Atla, sinking slowly through the night.
vec3 AtlaRain(vec3 d) {
    vec3  sum = vec3(0.0);
    float time = L.lights.z;
    for (int l = 0; l < 3; l++) {
        float cells = 13.0 + 8.0 * float(l);
        vec2  p = vec2(atan(d.x, d.z) / (2.0 * kPi) * cells * 4.0, asin(clamp(d.y, -1.0, 1.0)) / kPi * 2.0 * cells);
        p.x += 0.35 * sin(p.y * 0.8 + time * 0.1 + float(l));
        p.y += time * (0.1 - 0.02 * float(l));
        p.x = mod(p.x, cells * 4.0);
        ivec2 c = ivec2(floor(p));
        vec3  h = Hash3(ivec3(c, 71 + l)), k = Hash3(ivec3(c, 91 + l));
        if (h.z > 0.42) { continue; }
        vec2  off = (fract(p) - 0.25 - 0.5 * h.xy - 0.08 * vec2(sin(time * 0.7 + 20.0 * k.x), cos(time * 0.5 + 20.0 * k.y))) * vec2(max(cos(asin(clamp(d.y, -1.0, 1.0))), 0.1), 1.0) / cells * 0.5 * kPi;
        float a = length(off), pulse = 0.55 + 0.45 * sin(time * (0.5 + k.y) + 30.0 * k.z);
        vec3  tint = k.x < 0.28 ? vec3(0.25, 0.75, 1.0) : k.x < 0.5 ? vec3(0.4, 1.0, 0.5) : k.x < 0.72 ? vec3(1.0, 0.8, 0.3) : k.x < 0.88 ? vec3(1.0, 0.42, 0.65) : vec3(0.75, 0.5, 1.0);
        float r = 0.0017 - 0.0003 * float(l);
        sum += pulse * (mix(tint, vec3(1.0), 0.55) * 0.9 * Point(a, r) + tint * (0.16 * exp(-a * a / (r * r * 22.0)) + 0.03 * exp(-a / (r * 9.0)))) / (1.0 + 0.5 * float(l));
    }
    return sum * L.lights.x * smoothstep(0.02, 0.14, d.y) * (1.0 - smoothstep(0.82, 0.96, d.y));
}

// Fairy Lights: a few golden lights that cross from star to star, and rest there a while.
vec3 FairyLights(vec3 d) {
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 9; i++) {
        float t = L.lights.z / (9.0 + float(i % 4) * 2.0) + float(i) * 0.37;
        int   leg = int(floor(t));
        vec3  from = normalize(Hash3(ivec3(leg, i, 7)) * vec3(2.0, 0.75, 2.0) - vec3(1.0, -0.22, 1.0)), to = normalize(Hash3(ivec3(leg + 1, i, 7)) * vec3(2.0, 0.75, 2.0) - vec3(1.0, -0.22, 1.0));
        to = normalize(mix(from, to, 0.45));
        vec3  next = normalize(Hash3(ivec3(leg - 1, i, 7)) * vec3(2.0, 0.75, 2.0) - vec3(1.0, -0.22, 1.0));
        float f = fract(t), go = smoothstep(0.15, 0.85, f), was = smoothstep(0.15, 0.85, f - 0.07);
        vec3  at = normalize(mix(from, to, go)), behind = normalize(mix(from, to, was));
        at = normalize(at + 0.012 * vec3(sin(t * 21.0), cos(t * 17.0), sin(t * 13.0)) * go * (1.0 - go) * 4.0);
        float shown = smoothstep(0.0, 0.12, f) * smoothstep(1.0, 0.88, f), a = distance(d, at);
        if (a < 0.5) {
            sum += shown * (vec3(1.0, 0.9, 0.6) * Point(a, 0.0022) + vec3(1.0, 0.66, 0.22) * (0.2 * exp(-a * a / 0.00009) + 0.035 * exp(-a / 0.016) + 0.35 * Streak(d, at, behind, 0.0014)));
        }
    }
    return sum * L.lights.y;
}

vec3 Spectrum(float t) { // red at 0 .. violet at 1
    return clamp(vec3(1.35 - 3.2 * abs(t - 0.1) + 0.35 * smoothstep(0.75, 1.0, t), 1.25 - 3.0 * abs(t - 0.42), 1.2 - 3.2 * abs(t - 0.74)), 0.0, 1.0);
}

void main() {
    vec2 uv = gl_FragCoord.xy / vec2(u_width, u_height) * 2.0 - 1.0;
    vec4 far = L.clip_to_world * vec4(uv, 0.5, 1.0);
    vec3 d = normalize(far.xyz / far.w - L.eye.xyz);
    if (L.eye.w < -0.5) { d = -d; }
    g_pixel = max(length(dFdx(d)), length(dFdy(d)));
    vec3 sky;
    if (L.kind.x > 0.5 && L.kind.x < 1.5) { // Yellow Drops: no air, the stars bare and still
        // The game's green nebula: a band low over the land, with bright threads in it; a breath of it higher up.
        vec3  q = d * vec3(2.1, 6.5, 2.1), warp = vec3(Fbm3(q + 4.0, 3), Fbm3(q + 17.0, 3), Fbm3(q + 31.0, 3)) - 0.5;
        float body = Fbm3(q + 1.8 * warp, 5), band = exp(-pow(max(d.y - 0.08 - 0.35 * warp.y, 0.0) / 0.18, 2.0)), thread = 0.0;
        if (band > 0.01) { thread = pow(max(1.0 - abs(2.0 * Fbm3(q * vec3(1.0, 1.5, 1.0) + 2.6 * warp + 9.0, 5) - 1.0), 0.0), 9.0); }
        vec3  nebula = band * (mix(vec3(0.002, 0.01, 0.035), vec3(0.003, 0.05, 0.028), smoothstep(0.38, 0.68, body)) * smoothstep(0.32, 0.75, body) + vec3(0.05, 0.42, 0.24) * thread * smoothstep(0.4, 0.7, body));
        sky = Night(d, 1.0) + nebula + vec3(0.012, 0.075, 0.06) * smoothstep(0.5, 0.9, body) * 0.12 + Meteors(d);
        Terra(d, sky);
        o_color = vec4(ToScreenColor(sky) + Dither(gl_FragCoord.xy) / 255.0, 1.0);
        return;
    }
    vec3  air = SkyAt(d);
    float c = dot(d, L.sun.xyz), dark = 1.0 - L.sun_color.w;
    if (d.y < -0.12) { // under the horizon the land hides it all
        o_color = vec4(ToScreenColor(air * (1.0 - 0.3 * smoothstep(0.0, 0.5, -d.y))) + Dither(gl_FragCoord.xy) / 255.0, 1.0);
        return;
    }
    sky = air;
    if (L.stars.x > 0.004) { sky += Night(d, d.y) * (1.0 - smoothstep(0.012, 0.11, dot(air, vec3(0.21, 0.72, 0.07)))); } // out of a bright sky they come slowly
    if (L.aurora.x > 0.0) { sky += Aurora(d, gl_FragCoord.xy); }
    if (L.lights.y > 0.0) { sky += FairyLights(d); }
    if (L.comet.w > 0.0) { sky += Comet(d); }
    sky += Meteors(d);
    // The sun: its glow in the air, its disc, and the moon that may stand before it.
    vec3 glow = L.sun_color.rgb * (0.011 * Forward(c, 0.7) + 0.0032 * min(Forward(c, 0.93), 220.0));
    glow *= 1.0 - 0.6 * smoothstep(0.2, 0.9, dot(air, vec3(0.21, 0.72, 0.07))); // a bright sky hides most of it
    sky += glow;
    float before = 0.0, angle = acos(clamp(c, -1.0, 1.0));
    if (L.sun.w > 0.0) {
        for (int i = 0; i < 2; i++) {
            before = max(before, 1.0 - smoothstep(L.moon[i].w - g_pixel, L.moon[i].w + g_pixel, acos(clamp(dot(d, L.moon[i].xyz), -1.0, 1.0))));
        }
        float r = angle / L.sun.w, disc = 1.0 - smoothstep(1.0 - 1.5 * g_pixel / L.sun.w, 1.0 + g_pixel / L.sun.w, r);
        sky += L.sun_color.rgb * (disc * (1.6 + 1.6 * sqrt(max(1.0 - r * r, 0.0))) + 0.35 * exp(-max(r - 1.0, 0.0) * 1.4)) * (1.0 - before);
    }
    Moon(0, d, air, sky);
    Moon(1, d, air, sky); // the nearer one
    if (L.light_color.w > 0.6) { // a total eclipse of the sun: its corona
        vec3  m = L.moon[0].xyz, side = normalize(d - m * dot(d, m));
        vec3  right = normalize(cross(vec3(0.0, 1.0, 0.001), m));
        float a = atan(dot(side, cross(m, right)), dot(side, right)), away = acos(clamp(dot(d, m), -1.0, 1.0)) - L.moon[0].w;
        float rays = 0.45 + 0.9 * Noise2(vec2(a * 5.0 + 40.0, 3.0)) * Noise2(vec2(a * 11.0 + 80.0, away * 14.0));
        sky *= 1.0 - 0.85 * smoothstep(0.6, 1.0, L.light_color.w) * before; // the moon before it stands dark
        sky += smoothstep(0.6, 1.0, L.light_color.w) * (1.0 - before) * vec3(0.9, 0.95, 1.0) * rays * (0.85 * exp(-max(away, 0.0) / 0.013) + 0.2 * exp(-max(away, 0.0) / 0.075));
    }
    if (L.halo.x > 0.0) { // ice in the air: a ring 22 degrees round the brighter moon, reddish inside
        vec3  m = L.moon[0].w * L.moon_light[0].w * (L.moon[0].y + 0.1) > 0.0 ? L.moon[0].xyz : L.moon[1].xyz;
        float a = degrees(acos(clamp(dot(d, m), -1.0, 1.0))) - 22.0;
        vec3  b = a + vec3(0.22, 0.0, -0.18), ring = exp(-pow(max(-b, 0.0) / 0.9, vec3(2.0))) * (0.75 * exp(-max(b, 0.0) / 1.3) + 0.25 * exp(-max(b, 0.0) / 6.0));
        sky += L.halo.x * vec3(0.78, 0.87, 1.0) * ring * 0.055;
    }
    // The clouds over it all. Thin ones near the sun and moons shine through.
    vec4 cloud = Clouds(d);
    vec3 shine = cloud.a * (1.0 - cloud.a) * glow * 2.4;
    sky = sky * cloud.a + cloud.rgb + shine;
    if (L.flash.y > 0.0) { // lightning inside the clouds
        float a = distance(d, normalize(vec3(L.flash.x, 0.16, L.flash.z)));
        sky += vec3(0.66, 0.74, 1.0) * L.flash.y * (1.0 - cloud.a) * (0.9 * exp(-a * a / 0.09) + 0.16) * (0.4 + 1.2 * cloud.r);
        sky += vec3(0.5, 0.56, 1.0) * L.flash.y * 0.22 * exp(-a * a / 0.12) * exp(-max(d.y, 0.0) * 9.0) * cloud.a; // and beyond the horizon, under a clear sky
    }
    if (L.halo.w > 0.0 && angle < 1.1) { // shafts of sun through the gaps
        float open = 0.0, jitter = Dither(gl_FragCoord.xy) + 0.5;
        for (int i = 0; i < 12; i++) { open += CloudsClear(normalize(mix(d, L.sun.xyz, (float(i) + jitter) / 12.0 * 0.9))); }
        open /= 12.0;
        sky += L.sun_color.rgb * L.halo.w * open * open * 0.26 * exp(-angle * 2.4) * smoothstep(0.02, 0.2, angle) * smoothstep(1.1, 0.6, angle);
    }
    if (L.halo.y > 0.0) { // rainbows stand opposite the sun
        float a = degrees(acos(clamp(dot(d, -L.sun.xyz), -1.0, 1.0)));
        float patchy = 0.55 + 0.6 * Noise2(vec2(atan(d.x, d.z) * 3.0, d.y * 2.0)), t = (42.4 - a) / 2.3, u = (a - 50.2) / 3.4;
        vec3  bow = Spectrum(t) * smoothstep(-0.12, 0.06, t) * smoothstep(1.14, 0.94, t) + 0.14 * smoothstep(0.9, 1.3, t) * exp(-(t - 1.0) * 0.16) * vec3(0.9, 0.95, 1.0);
        bow += L.halo.z * 0.5 * Spectrum(u) * smoothstep(-0.12, 0.06, u) * smoothstep(1.14, 0.94, u);
        sky += L.halo.y * bow * patchy * 0.3 * smoothstep(-0.12, 0.05, d.y) * dot(L.sun_color.rgb, vec3(0.333));
    }
    if (L.lights.x > 0.0) { sky += AtlaRain(d) * dark; }
    sky *= 1.0 - 0.3 * smoothstep(0.0, 0.5, -d.y);
    sky = mix(sky, 0.6 + 0.4 * (1.0 - exp(-(sky - 0.6) / 0.4)), step(0.6, sky)); // the brightest keep their shape
    o_color = vec4(ToScreenColor(sky) + Dither(gl_FragCoord.xy) / 255.0, 1.0);
}
