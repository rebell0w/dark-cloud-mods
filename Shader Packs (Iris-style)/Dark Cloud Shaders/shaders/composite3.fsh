#version 120
// Depth of field: what lies well before or behind the middle of the picture softens.
varying vec2 texcoord;
#include "/lib/common.glsl"
uniform sampler2D colortex0;
uniform sampler2D colortex11;

// A lens set far off keeps what is nearer sharp too: without that, a fight in first person would be a blur.
float circle(float z, float focus) {
    float near_ = z < focus ? min(1.0, 64.0 / (focus * focus)) : 1.0;
    return clamp(abs(z - focus) / max(z, 0.1) * near_ - 0.12, 0.0, 1.0);
}

void main() {
    vec4 c = texture(colortex0, texcoord);
    float focus = max(texelFetch(colortex11, ivec2(0), 0).g, 0.5), mine = circle(c.w, focus);
    vec3 sum = c.rgb;
    float all = 1.0, turn = ign(gl_FragCoord.xy) * 2.0 * PI;
    vec2 wide = vec2(1.0 / aspectRatio, 1.0) * 0.011 * p_blur;
    for (int i = 0; i < 32; i++) {
        float a = turn + float(i) * 2.3999632, r = sqrt((float(i) + 0.5) / 32.0);
        vec4 s = texture(colortex0, texcoord + vec2(cos(a), sin(a)) * r * wide);
        float theirs = circle(s.w, focus), reach = s.w > c.w ? min(mine, theirs) : theirs;
        float w = smoothstep(r - 0.15, r + 0.05, reach);
        sum += min(s.rgb, vec3(4.0)) * w;
        all += w;
    }
    /* RENDERTARGETS: 0 */
    gl_FragData[0] = vec4(sum / all, c.w);
}
