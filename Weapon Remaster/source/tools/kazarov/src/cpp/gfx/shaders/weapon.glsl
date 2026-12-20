// Weapon Remaster mod (port render/weapon_look.cpp): a weapon's own materials, lit per pixel by the game's lights.
// Included by draw_body.glsl; needs the bindless textures, so a device without them keeps the game's model.

struct WeaponMesh { // gfx::MeshConstants
    mat4 mvp;
    mat3 normal_matrix;
    vec4 light_direction[4];
    vec4 light_color[4];
    vec4 ambient;
    vec4 diffuse;
    vec4 ambient_material;
    vec4 specular;
    vec4 fog;
    vec4 clip_plane[2];
    vec4 world_uv[2]; // -; the eye in object space, 1 when a shader pack lights the scene
    uint flags;
    uint light_count;
    uint maps; // texture slots: colour | surface << 16
    uint unused;
};

layout(set = 1, binding = 0, std430) readonly buffer WeaponMeshes {
    WeaponMesh weapons[];
};

vec4 WeaponMap(uint slot, vec2 dx, vec2 dy) {
    return textureGrad(sampler2D(u_textures[slot], u_samplers[pc.sampler_slot]), v_uv, dx, dy);
}

vec3 Linear(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }

// What a polished surface sees: a bright sky and horizon over dark ground, with soft clouds of light round it so that
// a turning blade glints. `blunt` 0 sharp to 1 only a glow.
float WeaponSky(vec3 r, float blunt) {
    float w    = mix(0.05, 0.95, blunt);
    float sky  = mix(0.10, 1.0, smoothstep(-w - 0.10, w + 0.25, r.y));
    float turn = atan(r.x, r.z);
    float band = 0.5 + 0.5 * sin(turn * 3.0 + 0.7 + r.y * 2.2);
    band       = mix(smoothstep(0.25, 0.90, band), 0.5, blunt * 0.8);
    float top  = smoothstep(0.35, 0.95, r.y) * (1.0 - blunt) * 0.30;
    return sky * (0.22 + 1.02 * band) - top;
}

vec3 WeaponColor() {
    const uint id = pc.mesh_index;
    vec2 dx = dFdx(v_uv), dy = dFdy(v_uv);
    vec4 a = WeaponMap(weapons[id].maps & 0xFFFFu, dx, dy);   // colour; how open it is above one half, its own glow below
    vec4 b = WeaponMap(weapons[id].maps >> 16, dx, dy);       // normal xy, roughness, metal
    float open = clamp(a.a * 2.0 - 1.0, 0.0, 1.0), glow = clamp(1.0 - a.a * 2.0, 0.0, 1.0);
    open = glow > 0.0 ? 1.0 : open;

    vec3 p = v_weapon_at.xyz, n0 = normalize(v_weapon.xyz), dp1 = dFdx(p), dp2 = dFdy(p), to_eye = weapons[id].world_uv[1].xyz - p;
    float way = dot(cross(dp1, dp2), n0) < 0.0 ? -1.0 : 1.0; // (rows run down the screen here)
    vec3 across1 = cross(dp2, n0) * way, across2 = cross(n0, dp1) * way; // the picture's directions along the surface
    vec3 t = across1 * dx.x + across2 * dy.x, u = across1 * dx.y + across2 * dy.y;
    vec2 bend = b.xy * 2.0 - 1.0;
    float tt = dot(t, t), uu = dot(u, u);
    vec3 n1 = n0 * sqrt(max(1.0 - dot(bend, bend), 0.02));
    if (tt > 1e-20 && uu > 1e-20) { // a rim that shares its edge's colour has no directions
        n1 += t * inversesqrt(tt) * bend.x + u * inversesqrt(uu) * bend.y;
    }
    vec3 n = normalize(weapons[id].normal_matrix * n1), v = normalize(weapons[id].normal_matrix * to_eye);
    float ndv = max(dot(n, v), 0.04);
    // Fine relief seen from far glints less: what the pixel averages away becomes roughness.
    vec3 dnx = dFdx(n), dny = dFdy(n);
    float rough = clamp(sqrt(b.z * b.z + min(0.35 * (dot(dnx, dnx) + dot(dny, dny)), 0.25)), 0.07, 1.0), metal = b.w;

    // The game's light, in the game's own (screen) units: the same total its vertices get.
    vec3 base = weapons[id].ambient.rgb * weapons[id].ambient_material.rgb;
    vec3 albedo = a.rgb * mix(0.35, 1.0, smoothstep(0.04, 0.48, max(a.r, max(a.g, a.b)))); // its blacks as deep as the game paints them
    vec3 lit = vec3(0.0), shine = vec3(0.0);
    vec3 r = reflect(-v, n), about = base; // about: the game's light as the surface mirrors it
    vec3 alb = Linear(albedo), f0 = mix(vec3(0.030), min(alb * 1.12, vec3(1.0)), metal);
    float alpha = rough * rough, a2 = alpha * alpha, k = (rough + 1.0) * (rough + 1.0) / 8.0;
    bool unlit = (weapons[id].flags & 1u) == 0u;
    if (unlit) {
        base = about = weapons[id].diffuse.rgb;
    } else {
        for (uint i = 0u; i < min(weapons[id].light_count, 4u); i++) {
            vec3  c = weapons[id].light_color[i].rgb * weapons[id].diffuse.rgb, l = -weapons[id].light_direction[i].xyz;
            float ndl = dot(n, l), d = clamp((ndl + 0.25) / 1.25, 0.0, 1.0);
            lit += c * d * d * (3.0 - 2.0 * d);
            float facing = 0.5 + 0.5 * dot(r, l);
            about += c * facing * facing;
            if (ndl > 0.0) {
                vec3  h = normalize(l + v);
                float ndh = max(dot(n, h), 0.0), q = ndh * ndh * (a2 - 1.0) + 1.0;
                float spread = a2 / (3.1416 * q * q), hide = 1.0 / ((ndl * (1.0 - k) + k) * (ndv * (1.0 - k) + k) * 4.0);
                vec3  f = f0 + (1.0 - f0) * pow(1.0 - max(dot(h, v), 0.0), 5.0);
                vec3  pale = Linear(mix(c, vec3(max(c.r, max(c.g, c.b))), 0.35)); // a glint is whiter than its light
                shine += pale * f * min(spread * hide, 4.0) * ndl * mix(0.16, 0.40, metal);
            }
        }
    }
    float hollow = mix(0.30, 1.0, open);
    vec3  light  = (base * (0.94 + 0.10 * n.y) + lit) * mix(vec3(0.62, 0.60, 0.64), vec3(1.0), open);
    float sky    = WeaponSky(normalize(r * 3.0 + weapons[id].normal_matrix * p), rough); // a place a few steps wide: it slides along a blade
    vec3  hue    = mix(vec3(1.06, 1.0, 0.92), vec3(0.95, 1.0, 1.08), smoothstep(-0.2, 0.6, r.y));
    about /= max(1.0, max(about.r, max(about.g, about.b))); // strong light must not turn a black surface grey
    vec3  mirror = Linear(about * max(sky, 0.0) * hue * 0.96) * mix(0.55, 1.0, metal);
    vec3  edge   = f0 + (max(vec3(1.0 - rough), f0) - f0) * pow(1.0 - ndv, 5.0);
    vec2  ab     = vec2(1.0, 0.0) + rough * vec2(-0.45, mix(0.006, 0.03, metal));  // how much of it a rough surface gives back
    vec3  colour = Linear(light) * alb * (1.0 - metal * 0.86) + mirror * (edge * ab.x + ab.y) * hollow + shine * mix(0.25, 1.0, open);
    colour += alb * glow * (0.3 + 0.7 * glow) * (1.6 + 0.8 * pow(1.0 - ndv, 2.0)) * max(dot(Linear(about), vec3(0.3333)), 0.18);
    colour  = pow(colour, vec3(1.0 / 2.2));
    float top = max(colour.r, max(colour.g, colour.b));
    colour *= top > 0.80 ? (0.80 + 0.20 * (1.0 - exp(-(top - 0.80) / 0.20))) / top : 1.0; // never burnt out

    if (weapons[id].world_uv[1].w > 0.5) {
        // A shader pack divides the game's light out by each corner's light and lays its own: what is drawn here beyond
        // that light goes to it as part of the colour, within limits.
        const vec3 luma = vec3(0.2126, 0.7152, 0.0722);
        float flat_lit = max(dot(albedo * v_color.rgb * kModulate, luma), 0.01), mine = max(dot(colour, luma), 0.004);
        return colour * clamp(mine, 0.30 * flat_lit, 2.4 * flat_lit) / mine;
    }
    return colour;
}
