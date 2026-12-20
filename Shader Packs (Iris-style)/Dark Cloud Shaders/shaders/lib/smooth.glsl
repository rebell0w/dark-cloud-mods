#include "/lib/common.glsl"
#include "/lib/normal.glsl"
uniform sampler2D colortex1;
uniform sampler2D colortex3;

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy), size = textureSize(colortex1, 0);
    vec4 sum = texelFetch(colortex1, at, 0);
    float z = texelFetch(colortex3, at, 0).r;
    if (z < 9e3) {
        vec3 n = texture(dc_normal, texcoord).xyz;
        float weight = 1.0;
        for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
            ivec2 q = at + ivec2(x, y) * APART;
            if ((x == 0 && y == 0) || any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, size))) continue;
            float w = exp(-float(x * x + y * y) / 3.5 - abs(texelFetch(colortex3, q, 0).r - z) / (0.02 * z + 0.05))
                    * pow(max(dot(n, texture(dc_normal, (vec2(q) + 0.5) / vec2(size)).xyz), 0.0) + 1e-4, 12.0);
            sum += texelFetch(colortex1, q, 0) * w;
            weight += w;
        }
        sum /= weight;
    }
    /* RENDERTARGETS: 1 */
    gl_FragData[0] = sum;
}
