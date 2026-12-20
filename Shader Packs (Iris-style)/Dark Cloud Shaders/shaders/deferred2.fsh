#version 120
// Gathers the traced light over frames: last frame's where the same surface was seen, kept within what this frame finds.
varying vec2 texcoord;
#include "/lib/common.glsl"
uniform sampler2D colortex1;
uniform sampler2D colortex2;
uniform sampler2D colortex3;

void main() {
    float depth = texture(depthtex0, texcoord).r;
    vec4 now = texture(colortex1, texcoord);
    float age = 1.0, away = 1e4;
    if (depth < SKY) {
        vec3 vp = view_pos(texcoord, depth);
        away = -vp.z;
        vec3 before = to_player(vp) + (cameraPosition - previousCameraPosition);
        vec4 pv = gbufferPreviousModelView * vec4(before, 1.0), pc = gbufferPreviousProjection * pv;
        vec2 uv = pc.xy / pc.w * 0.5 + 0.5;
        if (pc.w > 0.0 && uv == clamp(uv, 0.0, 1.0)) {
            vec2 size = vec2(textureSize(colortex3, 0));
            vec4 old = vec4(0.0);
            float sum = 0.0, oldest = 0.0;
            vec2 p = uv * size - 0.5, f = fract(p);
            for (int i = 0; i < 4; i++) {
                ivec2 o = ivec2(i & 1, i >> 1), q = ivec2(floor(p)) + o;
                if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, ivec2(size)))) continue;
                vec2 m = texelFetch(colortex3, q, 0).rg;
                float w = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y) * (abs(m.r + pv.z) < 0.04 * -pv.z + 0.05 ? 1.0 : 0.0);
                old += texelFetch(colortex2, q, 0) * w;
                oldest += m.g * w;
                sum += w;
            }
            if (sum > 0.05) {
                vec4 mean = vec4(0.0), square = vec4(0.0);
                for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
                    vec4 c = texelFetch(colortex1, clamp(ivec2(gl_FragCoord.xy) + ivec2(x, y), ivec2(0), ivec2(size) - 1), 0);
                    mean += c;
                    square += c * c;
                }
                mean /= 25.0;
                vec4 wide = sqrt(max(square / 25.0 - mean * mean, 0.0)) * 1.2 + 0.02;
                old = clamp(old / sum, mean - wide, mean + wide);
                age = min(oldest / sum + 1.0, 20.0);
                now = mix(old, now, 1.0 / age);
            }
        }
        if (bad(now.rgb) || isnan(now.w)) {
            now = vec4(0.0, 0.0, 0.0, 1.0);
            age = 1.0;
        }
    }
    /* RENDERTARGETS: 2,3,1 */
    gl_FragData[0] = now;
    gl_FragData[1] = vec4(away, age, 0.0, 1.0);
    gl_FragData[2] = now;
}
