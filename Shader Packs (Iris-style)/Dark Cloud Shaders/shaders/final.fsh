#version 120
// The picture: glow, exposure, the curve, colour and sharpness. Back to display colour.
varying vec2 texcoord;
#include "/lib/common.glsl"
uniform sampler2D colortex0;
uniform sampler2D colortex6;
uniform sampler2D colortex7;
uniform sampler2D colortex8;
uniform sampler2D colortex9;
uniform sampler2D colortex10;
uniform sampler2D colortex11;

vec3 soft(sampler2D from, vec2 uv) {
    vec2 px = 0.75 / vec2(textureSize(from, 0));
    return (texture(from, uv + px).rgb + texture(from, uv - px).rgb + texture(from, uv + vec2(px.x, -px.y)).rgb + texture(from, uv + vec2(-px.x, px.y)).rgb) * 0.25;
}

// Straight up to the knee, so the game's colours stay its own, then rolled off to white.
vec3 curve(vec3 c) {
    const float knee = 0.55;
    float peak = max(c.r, max(c.g, c.b));
    if (peak <= knee) return c;
    float to = knee + (1.0 - knee) * (1.0 - exp(-(peak - knee) / (1.0 - knee)));
    c *= to / peak;
    return mix(c, vec3(to), smoothstep(1.0, 7.0, peak) * 0.7);
}

void main() {
    vec2 uv = texcoord, px = 1.0 / vec2(viewWidth, viewHeight);
    float z = texture(colortex0, uv).a;
    if (p_heat > 0.0) { // hot air over far ground
        float t = frameTimeCounter, far_ = smoothstep(12.0, 70.0, z) * (1.0 - smoothstep(0.1, 0.25, abs(view_dir(uv).y)));
        uv += p_heat * far_ * 0.0016 * vec2(sin(uv.y * 190.0 + t * 5.0 + sin(uv.x * 40.0 + t)), 0.6 * sin(uv.x * 120.0 - t * 4.0));
    }
    vec3 c = texture(colortex0, uv).rgb;
    if (p_sharpen > 0.0) { // contrast-adaptive: flat and hard edges are left alone
        vec3 n = texture(colortex0, uv + vec2(0.0, px.y)).rgb, s = texture(colortex0, uv - vec2(0.0, px.y)).rgb;
        vec3 e = texture(colortex0, uv + vec2(px.x, 0.0)).rgb, w = texture(colortex0, uv - vec2(px.x, 0.0)).rgb;
        vec3 lo = min(c, min(min(n, s), min(e, w))), hi = max(c, max(max(n, s), max(e, w)));
        vec3 amount = sqrt(clamp(min(lo, 1.0 - min(hi, 1.0)) / max(hi, 1e-3), 0.0, 1.0)) * p_sharpen * -0.2;
        c = clamp((c + (n + s + e + w) * amount) / (1.0 + 4.0 * amount), lo, hi);
    }
    if (p_glow_on > 0.0) {
        vec3 g = soft(colortex6, uv) * 0.30 + soft(colortex7, uv) * 0.26 + soft(colortex8, uv) * 0.20 + soft(colortex9, uv) * 0.14 + soft(colortex10, uv) * 0.10;
        c += g * p_glow;
    }
    float bright = texelFetch(colortex11, ivec2(0), 0).r;
    c *= p_exposure * mix(1.0, clamp(0.16 / max(bright, 1e-3), 0.6, 1.8), p_adapt);
    if (p_debug < 0.5) {
        c = to_display(curve(c));
        float y = luma(c);
        c += p_warmth * vec3(0.05, 0.01, -0.06) * y;
        c *= mix(p_shadow_tone, p_light_tone, smoothstep(0.1, 0.8, y));
        c = mix(c, c * c * (3.0 - 2.0 * c), p_contrast);
        float most = max(c.r, max(c.g, c.b)), least = min(c.r, min(c.g, c.b));
        y = luma(c);
        c = mix(vec3(y), c, p_saturation + p_vibrance * (1.0 - clamp((most - least) / max(most, 1e-3), 0.0, 1.0)));
        vec2 v = texcoord - 0.5;
        c *= 1.0 - p_vignette * smoothstep(0.12, 0.60, dot(v, v));
    } else {
        c = to_display(c);
    }
    c += (ign_t(gl_FragCoord.xy) - 0.5) / 255.0;
    gl_FragColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}
