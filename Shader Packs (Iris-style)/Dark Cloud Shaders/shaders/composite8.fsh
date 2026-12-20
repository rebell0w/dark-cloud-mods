#version 120
varying vec2 texcoord;
#include "/lib/down.glsl"
uniform sampler2D colortex9;
void main() {
    /* RENDERTARGETS: 10 */
    gl_FragData[0] = vec4(smaller(colortex9), 1.0);
}
