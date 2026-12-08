#version 450
// Shader-pack surfaces: where this mesh is what the frame shows (its depth matches the scene's, so cutouts and
// hidden faces drop out), the frame's colour without the game's fog and lighting, and the world normal.
// Whatever the game drew over the surface without writing depth (torch flames, glows) stays in the colour.

layout(set = 0, binding = 26) uniform sampler2D raw_depth;
layout(set = 0, binding = 29) uniform sampler2D frame;

layout(location = 0) in vec3 v_lit;
layout(location = 1) in vec3 v_unlit;
layout(location = 2) in vec3 v_normal;
layout(location = 3) in float v_fog;
layout(location = 4) flat in vec3 v_fog_color;

layout(location = 0) out vec4 o_albedo;
layout(location = 1) out vec4 o_normal;

void main() {
    ivec2 px = ivec2(gl_FragCoord.xy);
    float scene = texelFetch(raw_depth, px, 0).r;
    // Reverse-Z depth runs as 1 / distance, so this is about 1% of the distance either way.
    if (abs(gl_FragCoord.z - scene) > 0.01 * max(gl_FragCoord.z, scene) + 1e-7) {
        discard;
    }
    vec3 c = texelFetch(frame, px, 0).rgb;
    if (v_fog < 0.999 && v_fog > 0.15) {
        c = (c - (1.0 - v_fog) * v_fog_color) / v_fog;
    }
    // By brightness only: the game's light colours (Norune's warm sun) are part of its look, so they stay.
    const vec3 luma = vec3(0.2126, 0.7152, 0.0722);
    vec3 albedo = c * max(dot(v_unlit, luma), 0.02) / max(dot(v_lit, luma), 0.02);
    o_albedo = vec4(any(isnan(albedo)) || any(isinf(albedo)) ? c : clamp(albedo, 0.0, 1.0), 1.0);
    // A normal matrix that blew up (a flat mesh's singular transform) leaves the normal unknown (w 0).
    float len = length(v_normal);
    o_normal = len > 1e-6 && len < 1e30 ? vec4(v_normal / len, 1.0) : vec4(0.0);
}
