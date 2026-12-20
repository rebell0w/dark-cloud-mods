#version 450
// Shader-pack surfaces: where this mesh is what the frame shows (its depth matches the scene's, so cutouts and
// hidden faces drop out), the frame's colour without the game's fog and lighting, and the world normal.
// Whatever the game drew over the surface without writing depth (torch flames, glows) stays in the colour.

layout(set = 0, binding = 26) uniform sampler2D raw_depth;
layout(set = 0, binding = 29) uniform sampler2D frame;

layout(location = 0) in vec3 v_lit;
layout(location = 1) in vec3 v_unlit;
layout(location = 2) in vec3 v_normal;
layout(location = 3) flat in vec4 v_fog;
layout(location = 4) flat in vec3 v_fog_color;
layout(location = 5) flat in uint v_is_lit;

layout(location = 0) out vec4 o_albedo;
layout(location = 1) out vec4 o_normal;
layout(location = 2) out vec4 o_lit; // the game's light on the surface (0: it lights this none itself), w its fog (1 clear)

void main() {
    ivec2 px = ivec2(gl_FragCoord.xy);
    float scene = texelFetch(raw_depth, px, 0).r;
    // Reverse-Z depth runs as 1 / distance: what this face's own depth changes over a pixel and a thousandth of the distance, at
    // most 1%. A face just behind what is seen (a wall's foot under the street, the back under a sword) must not pass.
    float near = max(gl_FragCoord.z, scene);
    if (abs(gl_FragCoord.z - scene) > min(fwidth(gl_FragCoord.z) + 0.001 * near, 0.01 * near) + 1e-7) {
        discard;
    }
    vec3 c = texelFetch(frame, px, 0).rgb;
    float clear = min(max(v_fog.x + v_fog.y * gl_FragCoord.w, v_fog.z), v_fog.w) / 255.0;
    if (clear < 0.999 && clear > 0.15) {
        c = (c - (1.0 - clear) * v_fog_color) / clear;
    }
    // By brightness only: the game's light colours (Norune's warm sun) are part of its look, so they stay.
    const vec3 luma = vec3(0.2126, 0.7152, 0.0722);
    vec3 albedo = c * max(dot(v_unlit, luma), 0.02) / max(dot(v_lit, luma), 0.02);
    o_albedo = vec4(any(isnan(albedo)) || any(isinf(albedo)) ? c : clamp(albedo, 0.0, 1.0), 1.0);
    o_lit = vec4(v_is_lit != 0u ? v_lit / max(v_unlit, vec3(0.02)) : vec3(0.0), clear);
    // A normal matrix that blew up (a flat mesh's singular transform) leaves the normal unknown (w 0).
    float len = length(v_normal);
    o_normal = len > 1e-6 && len < 1e30 ? vec4(v_normal / len, 1.0) : vec4(0.0);
}
