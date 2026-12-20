#version 120
varying vec2 texcoord;
#include "/lib/down.glsl"
uniform sampler2D colortex6;
void main() {
    /* RENDERTARGETS: 7 */
    gl_FragData[0] = vec4(smaller(colortex6), 1.0);
}
