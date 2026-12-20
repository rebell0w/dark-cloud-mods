#version 120
varying vec2 texcoord;
#include "/lib/down.glsl"
uniform sampler2D colortex8;
void main() {
    /* RENDERTARGETS: 9 */
    gl_FragData[0] = vec4(smaller(colortex8), 1.0);
}
