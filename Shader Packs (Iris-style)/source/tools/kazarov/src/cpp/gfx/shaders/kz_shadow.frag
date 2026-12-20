#version 450
#extension GL_EXT_samplerless_texture_functions : require
// Shader-pack shadow map. Leaves and fences: the texture's empty texels cast nothing. All: the depth that belongs to
// the texel. The warp bends only the corners of a triangle, so inside a large one (a cliff's panels) the interpolated
// depth is that of a place some way off, and the panel would shadow itself.

layout(set = 0, binding = 0) uniform texture2D u_textures[8192];
layout(set = 0, binding = 1) uniform sampler u_samplers[24];
layout(push_constant) uniform Push {
    mat4  to_shadow;
    float bias;
    uint  texture_slot, palette_slot, sampler_slot, flags; // 1: no alpha of its own, 2: its black is empty, 4: no holes
};
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec3 v_at;
layout(location = 2) in vec2 v_warped;

void main() {
    float far_off = length(v_warped);
    vec2  place = v_warped * (1.0 - bias) / max(1.0 - far_off * bias, 1e-3); // the warp undone
    vec3  x = dFdx(v_at), y = dFdy(v_at);
    float det = x.x * y.y - x.y * y.x;
    vec2  slope = vec2(x.z * y.y - y.z * x.y, y.z * x.x - x.z * y.x);
    vec2  off = place - v_at.xy;
    // Faces edge-on to the light have no slope to speak of; 20 blocks is more than any panel is out by.
    gl_FragDepth = v_at.z + (abs(det) > 1e-14 ? clamp(dot(slope, off) / det, -0.0156, 0.0156) : 0.0);
    if ((flags & 4u) != 0u) {
        return;
    }
    vec4 t = texture(sampler2D(u_textures[texture_slot], u_samplers[sampler_slot]), v_uv);
    if (palette_slot != 0u) {
        t = texelFetch(u_textures[palette_slot], ivec2(int(t.r * 255.0 + 0.5), 0), 0);
    } else if ((flags & 1u) != 0u) {
        t.a = (flags & 2u) != 0u && t.r + t.g + t.b == 0.0 ? 0.0 : 1.0;
    }
    if (t.a < 0.25) { // 0.5 is the GS's whole
        discard;
    }
}
