#version 120
// What glows: only what is brighter than a lit wall, held in so one spark cannot flood the picture.
varying vec2 texcoord;
#include "/lib/down.glsl"
uniform sampler2D colortex0;
void main() {
    vec3 c = smaller(colortex0);
    float y = luma(c);
    c *= smoothstep(p_glow_from, p_glow_from + 0.6, y) / (1.0 + max(y - 2.0, 0.0) * 0.5);
    /* RENDERTARGETS: 6 */
    gl_FragData[0] = vec4(bad(c) ? vec3(0.0) : c, 1.0);
}
