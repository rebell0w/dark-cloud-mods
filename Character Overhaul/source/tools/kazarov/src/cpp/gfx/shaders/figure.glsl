// Character Overhaul mod (port render/character_look.cpp): a figure's own materials, lit per pixel by the game's lights.
// Included by draw_body.glsl; needs the bindless textures, so a device without them keeps the game's shading.

struct FigureMesh { // gfx::MeshConstants
    mat4 mvp;
    mat3 normal_matrix;
    vec4 light_direction[4];
    vec4 light_color[4];
    vec4 ambient;
    vec4 diffuse;
    vec4 ambient_material;
    vec4 specular; // x: the closed eyes' texture slot; yz: where the eyes look
    vec4 fog;
    vec4 clip_plane[2];
    vec4 world_uv[2]; // blink, brow, mouth, wetness; the eye in object space, 1 when a shader pack lights the scene
    uint flags;
    uint light_count;
    uint maps0; // texture slots: material
    uint maps1; // colour (0: the game's), face << 16 (0: none)
};

layout(set = 1, binding = 0, std430) readonly buffer FigureMeshes {
    FigureMesh figures[];
};

vec4 FigureMap(uint slot, vec2 uv, vec2 dx, vec2 dy) {
    return textureGrad(sampler2D(u_textures[slot], u_samplers[pc.sampler_slot]), uv, dx, dy);
}

// Painted: the shapes rounded by soft light at the game's own strength, warm where the light leaves skin, no gloss.
vec3 FigureDrawn(vec3 albedo, vec4 surface, float gloss, vec3 n0, float open, vec3 v, float wet, bool inside, uint id) {
    vec3  n = normalize(figures[id].normal_matrix * n0);
    float ndv = clamp(dot(n, v), 0.0, 1.0), skin = surface.a * (1.0 - gloss), metal = surface.g;
    vec3  base = figures[id].ambient.rgb * figures[id].ambient_material.rgb, lamp = vec3(0.0), from = vec3(0.0);
    if ((figures[id].flags & 1u) == 0u) {
        base = figures[id].diffuse.rgb;
    } else {
        for (uint i = 0u; i < min(figures[id].light_count, 4u); i++) {
            vec3  c = figures[id].light_color[i].rgb * figures[id].diffuse.rgb, l = -figures[id].light_direction[i].xyz;
            float k = dot(c, vec3(0.3, 0.6, 0.1)), ndl = dot(n, l);
            ndl = inside ? abs(ndl) : ndl; // a sheet's inside takes light from either side, as the game lights both sides alike
            float wrap = mix(0.30, 0.55, skin);
            float d = clamp((ndl + wrap) / (1.0 + wrap), 0.0, 1.0);
            d = d * d * (3.0 - 2.0 * d);                                   // rounder than the game's, darker at the turn
            lamp += c * mix(vec3(d), pow(vec3(d), vec3(0.88, 1.0, 1.05)), skin); // the turn of the skin glows warm
            from += l * k;
        }
    }
    vec3  l = length(from) > 1e-4 ? normalize(from) : vec3(0.0, 1.0, 0.0);
    float hollow = smoothstep(0.15, 0.85, open);                          // under the cap, the hair, the chin, in folds
    vec3  shut = mix(vec3(0.68, 0.64, 0.67), vec3(0.88, 0.75, 0.69), skin);
    float up = 0.90 + 0.16 * n.y;                                          // sky above, ground below
    base *= mix(1.06, 1.22, skin); // skin lets light through
    vec3  light = (base * up + lamp * 1.04) * mix(shut, vec3(1.0), hollow);
    float top = max(light.r, max(light.g, light.b));
    light *= top > 0.75 ? (0.75 + 0.25 * (1.0 - exp(-(top - 0.75) / 0.25))) / top : 1.0; // never burnt out
    light = mix(light, vec3(dot(light, vec3(0.3, 0.6, 0.1))), step(0.97, surface.b)); // b at 1 (no cloth goes past .85): Toan's stone and its rim keep their painted colours in any light
    if (gloss > 0.0) { // the eye keeps its drawn colours: lit as a whole, not as a ball
        vec3 whole = (base * 1.25 + max(figures[id].light_color[0].rgb, figures[id].light_color[1].rgb) * 0.40) * mix(0.88, 1.0, hollow);
        light = mix(light, max(light, min(whole, vec3(0.95))), gloss);
    }
    vec3  colour = albedo * light * (1.0 - 0.28 * wet * (1.0 - skin));
    vec3  h = normalize(l + v);
    float lit = smoothstep(-0.1, 0.5, dot(n, l)) * hollow;
    float shine = max(max(metal, (1.0 - surface.r) * (1.0 - skin) * 0.35), wet * mix(0.45, 0.30, skin)); // rain leaves a soft gloss
    colour += (albedo * 0.6 + 0.2) * light * pow(max(dot(n, h), 0.0), mix(14.0, 48.0, metal)) * shine * lit * mix(0.6, 1.2, metal);
    colour = mix(colour, albedo * light * (0.60 + 0.75 * smoothstep(-0.2, 0.7, reflect(-v, n).y)), metal * 0.7);
    float edge = 1.0 - ndv;
    colour += (albedo * 0.6 + 0.05) * light * edge * edge * edge * 0.45 * smoothstep(-0.4, 0.4, dot(n, l)) * hollow; // the sky along a lit edge
    colour *= mix(vec3(1.0), vec3(0.72, 0.58, 0.54), skin * smoothstep(0.50, 0.10, ndv)); // a nose stands clear of the cheek behind it
    return colour;
}

// The figure's colour: `game` is the game's own texture here.
vec3 FigureColor(vec3 game) {
    const uint id = pc.mesh_index;
    vec2 uv = v_uv, dx = dFdx(v_uv), dy = dFdy(v_uv);
    uint maps0 = figures[id].maps0, maps1 = figures[id].maps1;
    vec4 state = figures[id].world_uv[0];
    vec4 zones = vec4(0.0);
    if ((maps1 >> 16) != 0u) { // a face: r how far down the eye (0: no eye), g the brows, b the mouth's corners, a the part of the eye that turns
        zones = FigureMap(maps1 >> 16, uv, dx, dy);
        uv.y -= (state.y * zones.g + state.z * zones.b) * 0.03; // up the face is down the picture
        uv -= figures[id].specular.yz * zones.a;
    }
    vec3 albedo = (maps1 & 0xFFFFu) != 0u ? FigureMap(maps1 & 0xFFFFu, uv, dx, dy).rgb
                                          : (uv == v_uv ? game : textureGrad(TEXTURE, uv, dx, dy).rgb);
    vec4  surface = FigureMap(maps0, uv, dx, dy); // r roughness, g metal, a skin
    float gloss   = zones.a;
    if (state.x > 0.0 && zones.r > 0.004) { // the lid comes down over the eye, its lashes along its edge
        float lid = smoothstep(-0.05, 0.03, state.x * 0.92 - zones.r);
        vec4  shut = FigureMap(floatBitsToUint(figures[id].specular.x), v_uv, dx, dy); // a: 0 at the edge of the eye's area, no lashes there
        float edge = (1.0 - smoothstep(0.0, 0.16, abs(state.x * 0.92 - zones.r - 0.05))) * step(zones.r, 0.97) * shut.a;
        albedo = mix(albedo, shut.rgb * (1.0 - 0.80 * edge), lid);
        surface = mix(surface, vec4(0.55, 0.0, 0.0, 1.0), lid); // skin, not eye
        gloss *= 1.0 - lid;
    }

    vec3 p = v_figure_at.xyz, n0 = normalize(v_figure.xyz);
    vec3 dp1 = dFdx(p), dp2 = dFdy(p), to_eye = figures[id].world_uv[1].xyz - p;
    vec3 face = cross(dp1, dp2);
    face = dot(face, to_eye) < 0.0 ? -face : face;
    bool inside = dot(n0, face) < 0.0;
    n0 = inside ? -n0 : n0; // the inside of cloth
    vec3 colour = FigureDrawn(albedo, surface, gloss, n0, v_figure_at.w, normalize(figures[id].normal_matrix * to_eye), state.w, inside, id);
    if (figures[id].world_uv[1].w > 0.5) {
        // A shader pack divides the game's light out by each corner's light and lays its own: what is drawn here beyond
        // that light (soft shade, hollows, shine) goes to it as part of the colour.
        const vec3 luma = vec3(0.2126, 0.7152, 0.0722);
        vec3 flat_lit = albedo * v_color.rgb * kModulate;
        return flat_lit * clamp(dot(colour, luma) / max(dot(flat_lit, luma), 0.004), 0.5, 1.9);
    }
    return colour;
}
