#version 460
// Water Remaster mod: one pixel of water over the copied scene (water.cpp). The bed is refracted and dimmed by the
// water it is seen through, the scene and the sky are reflected, and foam lies along the shore; steep water falls.

struct Water {
    mat4 mvp;
    mat4 world_to_clip;
    mat4 clip_to_world;
    vec4 model[3];
    vec4 eye;       // w: seconds
    vec4 sun;       // towards the light; w: opacity
    vec4 sun_color;
    vec4 ambient;
    vec4 shallow;   // w: clarity
    vec4 deep;      // w: waves
    vec4 zenith;    // w: vertex normals are ripples
    vec4 horizon;   // w: glitter
    vec4 fog;
    vec4 fog_color; // w: fog on
    vec4 screen;
};
layout(set = 0, binding = 0, std430) readonly buffer Waters { Water waters[]; };
layout(set = 0, binding = 1) uniform sampler2D u_scene;
layout(set = 0, binding = 2) uniform sampler2D u_depth; // reverse-Z; 0 is the sky

layout(location = 0) in vec3 v_world;
layout(location = 1) in vec3 v_normal;
layout(location = 2) flat in uint v_draw;
layout(location = 0) out vec4 o_color;

#define W waters[v_draw]

float Hash(ivec2 p) {
    uint h = uint(p.x) * 0x27d4eb2du ^ uint(p.y) * 0x165667b1u;
    h = (h ^ (h >> 15)) * 0x85ebca6bu;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return float((h ^ (h >> 16)) & 0xffffu) / 65535.0;
}

// Value noise 0..1 and its gradient.
vec3 Noise(vec2 p) {
    ivec2 i = ivec2(floor(p));
    vec2  f = fract(p);
    vec2  u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0), du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    float a = Hash(i), b = Hash(i + ivec2(1, 0)), c = Hash(i + ivec2(0, 1)), d = Hash(i + ivec2(1, 1));
    float k = a - b - c + d;
    return vec3(a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y, du * (vec2(b - a, c - a) + k * u.yx));
}

// Cells whose points circle about: the distance to the nearest point (the web of light on a bed is where it is far)
// and how much farther the next one is (thin lines between cells: foam).
vec2 Cells(vec2 p, float time) {
    ivec2 i = ivec2(floor(p));
    vec2  f = fract(p);
    float one = 8.0, two = 8.0;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            ivec2 c = ivec2(x, y);
            float turn = Hash(i + c) * 6.2832 + time;
            float d = length(vec2(c) + 0.5 + 0.42 * vec2(cos(turn), sin(turn * 1.3 + 2.0)) - f);
            if (d < one) { two = one; one = d; } else { two = min(two, d); }
        }
    }
    return vec2(one, two - one);
}

// The waves' slope at a place of the surface; waves smaller than a pixel fade out instead of shimmering.
vec2 Waves(vec2 p, float time, float pixel) {
    vec2  slope = vec2(0.0);
    float length_ = 34.0, height = 1.9;
    mat2  turn = mat2(1.0);
    for (int i = 0; i < 5; i++) {
        float shown = 1.0 - smoothstep(0.2, 0.55, pixel / length_);
        if (shown > 0.0) {
            vec2 drift = vec2(0.9, 0.35) * time * sqrt(length_) * 0.9;
            vec3 one = Noise((turn * p + drift) / length_), two = Noise((turn * p.yx - drift * 0.8) / (length_ * 0.83) + 17.0);
            slope += (transpose(turn) * one.yz / length_ + (transpose(turn) * two.yz).yx / (length_ * 0.83)) * height * shown;
        }
        length_ *= 0.5;
        height *= 0.5;
        turn = turn * mat2(0.737, 0.676, -0.676, 0.737);
    }
    return slope;
}

vec2 ToScreen(vec4 clip) { return clip.xy / clip.w * 0.5 + 0.5; }

vec3 WorldAt(vec2 uv, float depth) {
    vec4 h = W.clip_to_world * vec4(uv * 2.0 - 1.0, depth, 1.0);
    return h.xyz / h.w;
}

float EdgeFade(vec2 uv) {
    vec2 edge = min(uv, 1.0 - uv);
    return smoothstep(0.0, 0.08, min(edge.x, edge.y));
}

vec3 Sky(vec3 direction) {
    vec3 sky = mix(W.horizon.rgb, W.zenith.rgb, smoothstep(0.0, 0.7, direction.y));
    vec4 clip = W.world_to_clip * vec4(direction, 0.0);
    if (clip.w > 0.0) { // the sky itself where the screen shows it
        vec2 uv = ToScreen(clip);
        if (all(greaterThan(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0))) && textureLod(u_depth, uv, 0.0).r <= 0.0) {
            sky = mix(sky, textureLod(u_scene, uv, 0.0).rgb, EdgeFade(uv));
        }
    }
    return sky;
}

vec3 Reflection(vec3 from, vec3 direction) {
    vec3  sky = Sky(direction);
    float travel = 0.0, stride = 1.5;
    for (int i = 0; i < 36; i++) {
        float before = travel;
        travel += stride;
        stride *= 1.16;
        vec4 clip = W.world_to_clip * vec4(from + direction * travel, 1.0);
        if (clip.w <= 0.0) {
            break;
        }
        vec2 uv = ToScreen(clip);
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) {
            break;
        }
        float depth = textureLod(u_depth, uv, 0.0).r;
        if (depth > clip.z / clip.w) { // behind something on the screen: close in, then see that it is not far in front
            float near = before, far = travel;
            for (int k = 0; k < 5; k++) {
                float middle = 0.5 * (near + far);
                clip = W.world_to_clip * vec4(from + direction * middle, 1.0);
                uv = ToScreen(clip);
                depth = textureLod(u_depth, uv, 0.0).r;
                if (depth > clip.z / clip.w) { far = middle; } else { near = middle; }
            }
            vec3 point = from + direction * far, hit = WorldAt(uv, depth);
            if (distance(point, hit) < 4.0 + 0.5 * (travel - before)) {
                return mix(sky, textureLod(u_scene, uv, 0.0).rgb, EdgeFade(uv) * (1.0 - smoothstep(0.7, 1.0, float(i) / 36.0)));
            }
        }
    }
    return sky;
}

float Streaks(float across, float down, float time) {
    return Noise(vec2(across / 2.6, down / 22.0 + time * 2.1)).x * 0.5 + Noise(vec2(across / 1.1 + 9.0, down / 12.0 + time * 3.4)).x * 0.35 +
           Noise(vec2(across / 7.0 - 5.0, down / 40.0 + time * 1.3)).x * 0.35;
}

void main() {
    vec2  uv = gl_FragCoord.xy / W.screen.xy;
    float time = W.eye.w;
    vec3  view = v_world - W.eye.xyz;
    float far = length(view);
    view /= far;
    vec3 face = normalize(cross(dFdx(v_world), dFdy(v_world)));
    if (W.zenith.w == 0.0 && dot(v_normal, v_normal) > 1e-6) { // a fall's bends, rounded as its normals round them
        vec3 rounded = normalize(v_normal);
        face = abs(dot(rounded, face)) > 0.5 ? rounded : face;
    }
    face *= dot(face, view) > 0.0 ? -1.0 : 1.0;
    float steep = 1.0 - smoothstep(0.35, 0.8, abs(face.y));
    float pixel = max(length(dFdx(v_world)), length(dFdy(v_world)));

    vec3 light = W.ambient.rgb + W.sun_color.rgb * max(W.sun.y, 0.0);
    light /= max(dot(light, vec3(0.299, 0.587, 0.114)) / 1.1, 1.0); // the game lights some sheets as it lights figures

    // The surface.
    vec2 slope = Waves(v_world.xz, time, pixel) * W.deep.w;
    if (W.zenith.w > 0.0) {
        vec3 ripple = normalize(v_normal);
        slope -= ripple.xz / max(ripple.y, 0.2);
    }
    vec3 normal = normalize(vec3(-slope.x, 1.0, -slope.y));
    normal = normalize(mix(normal, face + vec3(-slope.x, 0.0, -slope.y) * 0.6, steep));

    // What lies under it, straight through and where the waves bend the view.
    float depth = textureLod(u_depth, uv, 0.0).r;
    vec3  bed = depth > 0.0 ? WorldAt(uv, depth) : v_world + view * 400.0;
    float through = distance(bed, v_world);
    vec4  bent = W.world_to_clip * vec4(v_world + view * min(through, 60.0) + vec3(normal.x, 0.0, normal.z) * min(through, 25.0) * 0.55, 1.0);
    vec2  uv_bent = clamp(ToScreen(bent), vec2(0.001), vec2(0.999));
    float depth_bent = textureLod(u_depth, uv_bent, 0.0).r;
    vec3  bed_bent = bed;
    if (depth_bent < gl_FragCoord.z) { // not something that stands in front of the water
        bed_bent = depth_bent > 0.0 ? WorldAt(uv_bent, depth_bent) : v_world + view * 400.0;
        through = distance(bed_bent, v_world);
    } else {
        uv_bent = uv;
    }
    vec3  under = textureLod(u_scene, uv_bent, 0.0).rgb;
    float sunk = max(v_world.y - bed_bent.y, 0.0);

    // Light drawn together on the bed by the waves.
    vec2  c = bed_bent.xz + W.sun.xz / max(W.sun.y, 0.3) * sunk;
    float web = min(Cells(c / 9.0 + time * 0.06, time * 1.1).x, Cells(c.yx / 7.3 - time * 0.05, time * 1.3).x);
    float caustic = min(pow(clamp(web * 1.3, 0.0, 1.0), 4.0) * 1.6, 1.0) * smoothstep(0.0, 4.0, sunk) * exp(-sunk / W.shallow.w) *
                    (1.0 - smoothstep(0.6, 3.0, pixel));
    under *= 1.0 + caustic * 0.9 * W.sun_color.rgb * max(W.sun.y, 0.0);

    // The water between: each colour is swallowed as the water's own tint lacks it.
    vec3  tint = W.deep.rgb / max(max(W.deep.r, W.deep.g), max(W.deep.b, 0.01));
    vec3  left = exp(-through / W.shallow.w * (1.9 - 1.3 * tint));
    float murk = 1.0 - exp(-through / W.shallow.w);
    vec3  body = mix(W.shallow.rgb, W.deep.rgb, murk) * light * 0.85;
    vec3  color = mix(body, under, left);

    // Reflections.
    vec3 bounced = reflect(view, normalize(mix(vec3(0.0, 1.0, 0.0), normal, steep > 0.5 ? 1.0 : 0.75)));
    bounced.y = abs(bounced.y);
    // Far off, an open sea's waves are too small to show but still tilt: it mirrors higher sky than a flat sheet, and less.
    float choppy = smoothstep(0.5, 4.0, pixel) * smoothstep(1.0, 1.4, W.deep.w);
    float gust = mix(0.5, smoothstep(0.25, 0.75, Noise(v_world.xz / 90.0 + time * 0.04).x), 1.0 - smoothstep(0.2, 0.6, pixel / 90.0));
    float facing = clamp(dot(-view, normal), 0.0, 1.0);
    float fresnel = (0.035 + 0.8 * pow(1.0 - facing, 4.0)) * (1.0 - choppy * mix(0.85, 0.35, gust));
    vec3  mirrored = Reflection(v_world + vec3(0.0, 0.3, 0.0), normalize(bounced));
    mirrored = mix(mirrored, mix(W.horizon.rgb, W.zenith.rgb, 0.8), choppy);
    color = mix(color, mirrored, fresnel * (1.0 - 0.7 * steep));

    // The sun's glitter.
    vec3  half_ = normalize(W.sun.xyz - view);
    float glint = pow(max(dot(normal, half_), 0.0), 420.0) * 1.6 + pow(max(dot(normal, half_), 0.0), 60.0) * 0.08;
    color += min(W.sun_color.rgb, vec3(1.0)) * W.horizon.w * glint * step(0.0, W.sun.y) * (1.0 - steep);

    // Foam along the shore, and what falls: streaks that stretch and tear on the way down.
    float lap = Noise(v_world.xz / 11.0 + vec2(time * 0.25, -time * 0.18)).x;
    float shore = max(v_world.y - bed.y, 0.0) / (1.1 + 1.6 * lap + 0.5 * sin(time * 0.9 + v_world.x * 0.07 + v_world.z * 0.05)); // 0..1
    vec3  lies = cross(dFdx(bed), dFdy(bed)); // a level bed close under the water is no shore
    shore += 1.0 - smoothstep(0.01, 0.06, 1.0 - abs(lies.y) / max(length(lies), 1e-6));
    float foam = 0.0;
    if (shore < 1.0 && steep < 1.0) { // a wet line at the edge, breaking into a web of bubbles further out
        vec2  at = v_world.xz + 1.6 * vec2(Noise(v_world.xz / 2.1 + time * 0.2).x, Noise(v_world.zx / 2.3 - time * 0.17).x);
        float web = min(Cells(at / 1.9, time * 0.8).y, Cells(at.yx / 0.85 + 3.0, time * 1.1).y + 0.12);
        float bubbles = 1.0 - smoothstep(0.0, 0.42 - 0.25 * shore, web);
        foam = max(0.8 * (1.0 - smoothstep(0.0, 0.22, shore)), (1.0 - shore) * (1.0 - shore) * bubbles) * (1.0 - steep) * (0.3 + 0.7 * lap);
    }
    if (steep > 0.0) {
        vec2  turned = face.zx * face.zx; // streaks across x on a fall facing z, across z on one facing x
        float streaks = smoothstep(0.35, 0.95, mix(Streaks(v_world.z, v_world.y, time), Streaks(v_world.x, v_world.y, time),
                                                   smoothstep(0.3, 0.7, turned.x / max(turned.x + turned.y, 1e-4))));
        foam = max(foam, steep * (0.12 + 0.8 * streaks));
    }
    color = mix(color, vec3(0.93, 0.97, 1.0) * min(light * 1.05, vec3(1.0)), clamp(foam, 0.0, 1.0) * 0.85);

    if (view.y > 0.0 && steep < 0.5) { // seen from under it: the world above, bent, going to the water's colour at a slant
        color = mix(W.shallow.rgb * light * 0.6, under, 0.75 * smoothstep(0.0, 0.6, view.y));
    }

    if (W.fog_color.w > 0.0) { // as mesh.vert
        float eye_depth = dot(vec4(W.world_to_clip[0].w, W.world_to_clip[1].w, W.world_to_clip[2].w, W.world_to_clip[3].w), vec4(v_world, 1.0));
        color = mix(W.fog_color.rgb, color, clamp(min(max(W.fog.x + W.fog.y / eye_depth, W.fog.z), W.fog.w) / 255.0, 0.0, 1.0));
    }
    o_color = vec4(mix(textureLod(u_scene, uv, 0.0).rgb, color, W.sun.w), 1.0);
}
