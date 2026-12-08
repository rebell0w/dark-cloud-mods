#version 450
// Shader-pack depth prepass: our reverse-Z depth to the OpenGL convention packs read (near 0, far 1).

layout(set = 0, binding = 26) uniform sampler2D raw_depth;
// The engine's Uniforms block (shaderpack.cpp), std140, read only as far as eyeBrightness.
layout(std140, set = 0, binding = 0) uniform Uniforms {
    mat4  matrices[10];
    vec4  vectors[8];
    vec4  scalars[2];
    ivec4 ints[2];
    ivec2 eyeBrightness;
};
layout(location = 0) out float opengl_depth;

void main() {
    float depth = 1.0 - texelFetch(raw_depth, ivec2(gl_FragCoord.xy), 0).r;
    // Underground (no sky light) nothing is open sky: empty depth becomes far rock, so packs fog it
    // in the cave's colour instead of drawing a sky in the tunnel.
    if (eyeBrightness.y == 0) {
        depth = min(depth, 0.99999);
    }
    opengl_depth = depth;
}
