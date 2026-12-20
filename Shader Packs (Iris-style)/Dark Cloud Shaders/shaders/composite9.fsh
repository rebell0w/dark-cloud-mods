#version 120
// One pixel: how bright the picture is, followed slowly as an eye would, how far off its middle is, and how wet the
// ground: it soaks in some twenty seconds of rain and dries in two minutes.
varying vec2 texcoord;
#include "/lib/common.glsl"
uniform sampler2D colortex0;
uniform sampler2D colortex11;
// How far off the nearest upright thing in the middle is (a person, mostly): three points under each other, equally far.
// Ground runs away from the eye and does not count. Nothing upright: whatever the middle shows.
float subject() {
    float best = texture(colortex0, vec2(0.5, 0.45)).a;
    for (int k = -1; k < 2; k++) {
        float a = -1.0, b = -1.0;
        for (int i = 0; i < 26; i++) {
            float c = texture(colortex0, vec2(0.5 + 0.02 * float(k), 0.36 + 0.02 * float(i))).a;
            if (max(a, max(b, c)) - min(a, min(b, c)) < 0.05 * c) best = min(best, b);
            a = b; b = c;
        }
    }
    return min(best, 400.0);
}

void main() {
    float sum = 0.0;
    for (int y = 0; y < 12; y++) for (int x = 0; x < 16; x++)
        sum += log(clamp(luma(texture(colortex0, (vec2(x, y) + 0.5) / vec2(16.0, 12.0)).rgb), 0.004, 4.0));
    vec4 now = vec4(exp(sum / 192.0), subject(), 0.0, 1.0), old = texelFetch(colortex11, ivec2(0), 0);
    float share = frameCounter < 3 || !(old.r > 0.0) ? 1.0 : 1.0 - exp(-min(frameTime, 0.1) * 1.2);
    // In whole notches, now and then: a frame's own share is less than this buffer's precision and would be lost.
    const float NOTCH = 1.0 / 128.0;
    float rain = clamp(dc_weather.y * 1.6, 0.0, 1.0), soak = old.b, most = rain > soak ? 1.0 / 12.0 : 1.0 / 120.0;
    if (hash1(vec3(float(frameCounter % 8192), 3.0, 5.0)) < min(frameTime, 0.1) * most / NOTCH) soak += clamp(rain - soak, -NOTCH, NOTCH);
    if (frameCounter < 3 || !outdoors()) soak = rain;
    /* RENDERTARGETS: 11 */
    gl_FragData[0] = vec4(mix(old.r, now.r, share), mix(old.g, now.g, min(share * 3.0, 1.0)), soak, 1.0);
}
