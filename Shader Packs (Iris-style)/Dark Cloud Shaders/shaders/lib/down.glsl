#include "/lib/common.glsl"
// Half the size of the buffer before it, thirteen taps wide so nothing small flickers.
#define T(x, y) texture(from, texcoord + vec2(x, y) * px).rgb
vec3 smaller(sampler2D from) {
    vec2 px = 1.0 / vec2(textureSize(from, 0));
    return (T(-1, -1) + T(1, -1) + T(-1, 1) + T(1, 1)) * 0.125 + T(0, 0) * 0.125
         + (T(-2, -2) + T(2, -2) + T(-2, 2) + T(2, 2)) * 0.03125 + (T(0, -2) + T(0, 2) + T(-2, 0) + T(2, 0)) * 0.0625;
}
