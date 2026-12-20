#version 450
// Shader-pack shadow map: a scene mesh seen from the sun, as Iris's shadow pass would draw it.
// to_shadow takes the mesh's vertices to the pack's shadow clip space (shadowProjection * shadowModelView);
// the map is then warped the way the pack's shadow.vsh warps it, so its lookups land on these texels.

layout(location = 0) in vec3 position;
layout(location = 1) in vec2 uv;
layout(push_constant) uniform Push {
    mat4  to_shadow;
    float bias; // the pack's shadowMapBias
    uint  texture_slot, palette_slot, sampler_slot, flags;
};
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec3 v_at;     // before the warp, and after it: kz_shadow.frag
layout(location = 2) out vec2 v_warped;

void main() {
    vec4 c = to_shadow * vec4(position, 1.0);
    c /= c.w;
    // shortcut: the distortion BSL, Solas and most of their descendants share; a pack with its own
    // would need its shadow.vsh translated.
    float distort = length(c.xy) * bias + (1.0 - bias);
    gl_Position = vec4(c.xy / distort, c.z * 0.2 * 0.5 + 0.5, 1.0);
    v_uv = uv;
    v_at = vec3(c.xy, gl_Position.z);
    v_warped = gl_Position.xy;
}
