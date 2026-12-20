// Celestial Terra mod: where its clouds are. Its sky, and (patches/with/Weather) the shadows they throw.

uint HashBits(uvec3 p) {
    uint h = p.x * 0x27d4eb2du ^ p.y * 0x165667b1u ^ p.z * 0x9e3779b1u;
    h = (h ^ (h >> 15)) * 0x85ebca6bu;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return h ^ (h >> 16);
}
float Hash2(ivec2 p) { return float(HashBits(uvec3(p, 0)) & 0xffffu) / 65535.0; }
float Noise2(vec2 p) {
    ivec2 i = ivec2(floor(p));
    vec2  f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(Hash2(i), Hash2(i + ivec2(1, 0)), f.x), mix(Hash2(i + ivec2(0, 1)), Hash2(i + ivec2(1, 1)), f.x), f.y);
}
const mat2 kTurn2 = mat2(0.8, 0.6, -0.6, 0.8);
float Fbm2(vec2 p, int octaves) {
    float v = 0.0, a = 0.5;
    for (int i = 0; i < octaves; i++) { v += a * Noise2(p); p = kTurn2 * p * 2.03 + 7.1; a *= 0.5; }
    return v / (1.0 - pow(0.5, float(octaves)));
}

// How thick the low clouds stand over a place (world units, the wind's drift added), 0..1: never repeats. The ground's
// cloud shadows (draw_body.glsl) and the lens flare (render/celestial.cpp CelestialCover) work out the same figure.
float Cover(vec2 p, float cover) {
    float n = Fbm2(p / 2600.0, 4) + 0.5 * (Noise2(p / 12000.0 + 31.0) - 0.5);
    float lo = mix(0.78, 0.12, cover);
    return smoothstep(lo, lo + 0.24, n);
}

