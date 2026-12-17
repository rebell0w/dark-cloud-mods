#version 460
// Water Remaster mod: a water mesh in world space (water.cpp; water_remaster.frag has the look).

layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;

struct Water {
    mat4 mvp;
    mat4 world_to_clip;
    mat4 clip_to_world;
    vec4 model[3];
    vec4 eye;
    vec4 sun;
    vec4 sun_color;
    vec4 ambient;
    vec4 shallow;
    vec4 deep;
    vec4 zenith;
    vec4 horizon;
    vec4 fog;
    vec4 fog_color;
    vec4 screen;
};
layout(set = 0, binding = 0, std430) readonly buffer Waters { Water waters[]; };

layout(location = 0) out vec3 v_world;
layout(location = 1) out vec3 v_normal;
layout(location = 2) flat out uint v_draw;

void main() {
    Water w = waters[gl_InstanceIndex];
    vec4 position = vec4(a_position, 1.0);
    vec4 clip = w.mvp * position;
    if (clip.w != 0.0) { // as mesh.vert snaps the geometry round it, so their edges meet
        clip.xy = round(clip.xy / clip.w / w.screen.zw) * w.screen.zw * clip.w;
    }
    clip.z *= 1.0 + 0.002 * w.zenith.w; // a rippling sheet over the river's own layers at the same height (reverse-Z)
    gl_Position = clip;
    v_world = vec3(dot(w.model[0], position), dot(w.model[1], position), dot(w.model[2], position));
    v_normal = w.zenith.w > 0.0 ? a_normal : vec3(dot(w.model[0].xyz, a_normal), dot(w.model[1].xyz, a_normal), dot(w.model[2].xyz, a_normal));
    v_draw = gl_InstanceIndex;
}
