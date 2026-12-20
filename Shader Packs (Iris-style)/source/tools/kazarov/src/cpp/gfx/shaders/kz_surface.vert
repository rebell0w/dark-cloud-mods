#version 450
// Shader-pack surfaces: a solid scene mesh drawn again over the frame, for what a pack's gbuffers need.
// Works out the game's own lighting the way mesh.vert does (lit) and the same colour without it (unlit), so
// kz_surface.frag can divide the game's lighting out of the frame; and the world normal for the pack.

layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 3) in vec4 a_color;

// One per draw, at gl_InstanceIndex (the draw's firstInstance); shaderpack.cpp's SurfaceDraw.
struct SurfaceDraw {
    mat4 mvp;
    mat4 world_normal; // object normal to the pack's world (columns 0-2)
    vec4 normal_matrix[3];
    vec4 light_direction[4];
    vec4 light_color[4];
    vec4 ambient;
    vec4 ambient_material;
    vec4 diffuse;
    vec4 fog;
    vec4 fog_color;
    uvec4 info; // MeshConstants flags, light count, fog on (DrawState), unused
};
layout(std430, set = 0, binding = 30) readonly buffer SurfaceDraws {
    SurfaceDraw draws[];
};

layout(location = 0) out vec3 v_lit;
layout(location = 1) out vec3 v_unlit;
layout(location = 2) out vec3 v_normal;
layout(location = 3) flat out vec4 v_fog; // the fog's numbers (MeshConstants)
layout(location = 4) flat out vec3 v_fog_color;
layout(location = 5) flat out uint v_is_lit;

const uint  kLit = 1u, kVertexColor = 2u, kFog = 4u, kShadow = 8u;
const float kModulate = 255.0 / 128.0;

void main() {
    SurfaceDraw d = draws[gl_InstanceIndex];
    vec4 clip = d.mvp * vec4(a_position, 1.0);
    gl_Position = clip;
    uint flags = d.info.x;
    v_is_lit = flags & kLit;
    vec3 unlit = d.diffuse.rgb, lit = unlit;
    if ((flags & kShadow) == 0u) {
        if ((flags & kLit) != 0u) {
            vec3 n = normalize(mat3(d.normal_matrix[0].xyz, d.normal_matrix[1].xyz, d.normal_matrix[2].xyz) * a_normal);
            vec3 light = vec3(0.0);
            for (uint i = 0u; i < min(d.info.y, 4u); i++) {
                light += max(dot(n, -d.light_direction[i].xyz), 0.0) * d.light_color[i].rgb;
            }
            lit = d.ambient.rgb * d.ambient_material.rgb + light * d.diffuse.rgb;
        }
        if ((flags & kVertexColor) != 0u) {
            lit *= a_color.rgb * kModulate;
            unlit *= a_color.rgb * kModulate;
        }
    }
    // As the GS saturates them.
    v_lit = clamp(lit / kModulate, 0.0, 1.0) * kModulate;
    v_unlit = clamp(unlit / kModulate, 0.0, 1.0) * kModulate;
    v_normal = mat3(d.world_normal) * a_normal;
    // Worked out per pixel: a corner behind the eye has no distance to fog by.
    v_fog = d.info.z != 0u && (flags & kFog) != 0u ? d.fog : vec4(255.0, 0.0, 255.0, 255.0);
    v_fog_color = d.fog_color.rgb;
}
