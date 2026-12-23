#version 450
// Shader-pack water: where a water mesh (kz_surface.vert) lies in front of the scene, its world normal
// (w 1 marks water) and its depth in OpenGL's direction, for the pack's gbuffers_water and depthtex0.

layout(set = 0, binding = 26) uniform sampler2D raw_depth;

layout(location = 2) in vec3 v_normal;

layout(location = 0) out vec4 o_normal;
layout(location = 1) out float o_depth;

void main() {
    // Reverse-Z: a smaller z is farther. The game draws water without writing depth, so the scene is the bed.
    // A Water Remaster sheet (the open sea) writes its own depth, 0.2% nearer and snapped to pixels: it is its own
    // bed, and near the horizon, where a pixel spans a great depth, the snap is worth a pixel of slope.
    if (gl_FragCoord.z < texelFetch(raw_depth, ivec2(gl_FragCoord.xy), 0).r * 0.997 - 1.5 * fwidth(gl_FragCoord.z)) {
        discard;
    }
    // shortcut: a mesh without usable normals counts as flat water; per-face normals if a waterfall needs them.
    // So does one whose normal matrix blew up (a flat mesh's singular transform): inf or NaN, never normalized.
    float len = length(v_normal);
    vec3  n = len > 1e-3 && len < 1e30 ? v_normal / len : vec3(0.0, 1.0, 0.0);
    o_normal = vec4(n.y < 0.0 ? -n : n, 1.0);
    o_depth = 1.0 - gl_FragCoord.z;
}
