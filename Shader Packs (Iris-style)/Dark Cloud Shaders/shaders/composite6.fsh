#version 120
varying vec2 texcoord;
#include "/lib/down.glsl"
uniform sampler2D colortex7;
void main() {
    /* RENDERTARGETS: 8 */
    gl_FragData[0] = vec4(smaller(colortex7), 1.0);
}
