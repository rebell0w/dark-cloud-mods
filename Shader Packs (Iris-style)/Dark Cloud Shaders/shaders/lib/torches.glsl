// The one the game sets on the hero in a dungeon: a soft light that goes with them, so the dark has a near and a far.
bool hero(int i) { return dc_light_color[i].w > 4.0 && dc_light_color[i].w < 6.0; }

// A lit window among them shines only outwards: how much of its light goes the way "to" (from the eye's surface to it).
float torch_way(int i, vec3 to) {
    float way = dc_light_color[i].w;
    if (way < 9.0) return 1.0;
    return smoothstep(0.0, 0.7, dot(vec3(sin(way - 10.0), 0.0, cos(way - 10.0)), -to) + 0.12);
}

// The game's flames near the eye, flickering: how bright flame i is now, and where.
vec3 torch_at(int i, out vec3 at) {
    at = dc_lights[i].xyz;
    float t = frameTimeCounter + float(i) * 1.37;
    if (hero(i)) { // held over the head and a little towards the eye, so that they are lit too
        at += vec3(0.0, 2.5, 0.0) - 0.9 * normalize(vec3(at.x, 0.0, at.z) + 1e-4);
        return to_linear(p_hero_tint) * p_hero;
    }
    if (dc_light_color[i].w > 1.0) return dc_light_color[i].rgb * dc_lights[i].w * 3.2 * p_window; // a lamp behind glass burns still
    return dc_light_color[i].rgb * dc_lights[i].w * (1.0 + 0.08 * sin(t * 11.0) + 0.05 * sin(t * 23.0 + 1.7));
}
