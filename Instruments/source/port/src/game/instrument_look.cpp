// Instruments mod: the instrument Toan holds while he plays, and how he holds it. See instrument.hpp.
//
// data/instruments/look.json, per family ("lute", "flute", ...):
//   "pieces": what is drawn, each {"mesh", "joint", "at", "turn", "scale"}:
//            mesh: data file of the model (make_models.py: "DCIM", vertex count, index count, then per vertex
//            position xyz, normal xyz as floats and colour RGBA bytes, then 32-bit indices);
//            joint: the joint it goes with (a bow in his right hand), else his root frame (what turns and moves him);
//            at, turn (degrees about x, y, z), scale: where it sits in that frame's space;
//            follow: "left" or "right", moves as that hand plays (a bow, a handbell)
//   "hands": {"left": {...}, "right": {...}}, each "at": where the wrist goes, in his root frame's space (his arms
//            reach there: two-bone IK of the upper arm and elbow), "elbow": which way the elbow points, "play": how far
//            the wrist moves on each note, out and back over "play_frames"
//   "pose":  joint name -> degrees about the joint's own x, y, z, put over his stand (head, spine, wrists)
//   "play":  joint name -> degrees added on each note
//   "groove": how much he sways and nods to the song's beat (1 by default, 0 stands still)
//   "notes_from": where the little music notes rise from on each note played (root space), else above his hands
// His root frame's space: x to his left, y up, z ahead; game units (he is about 16 tall). Read again whenever the data
// is (hot reload), so a pose can be tuned with the game running.
// Read again whenever the data is (hot reload), so a pose can be tuned with the game running.

// nlohmann/json must precede libgraph.h, whose B macro breaks its templates.
#include <nlohmann/json.hpp>

#include "instrument.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "audio/mixer.hpp"
#include "character.hpp"
#include "data/data_read.hpp"
#include "frame.hpp"
#include "gfx/gfx.hpp"
#include "mglib.hpp"
#include "render/draw3d.hpp"
#include "renderinfo.hpp"

namespace dc::game {

namespace {

constexpr float kDegrees = 57.2957795f;

struct Joint {
    std::string name;
    float       turn[3] = {};
};

struct Piece {
    std::vector<gfx::Vertex3D> vertices;
    std::vector<std::uint32_t> indices;
    std::string                joint; // "" for his root frame
    float                      at[3] = {};
    float                      turn[3] = {};
    float                      scale = 1.0f;
    int                        follow = -1; // the hand whose play it moves with: 0 left, 1 right
};

struct Hand {
    bool  on = false;
    float at[3] = {};
    float elbow[3] = {};
    float play[3] = {};
};

// The arm joints of each hand, his left (root +x) then his right.
constexpr const char *kArm[2][3] = {{"jnt9_1", "jnt9_2", "jnt10_1"}, {"jnt17_1", "jnt17_2", "jnt18_1"}};

struct Look {
    std::vector<Piece>         pieces;
    Hand                       hands[2];
    std::vector<Joint>         pose;
    std::vector<Joint>         play;
    int                        play_frames = 10;
    float                      groove = 1.0f;
    bool                       has_notes_from = false;
    float                      notes_from[3] = {};
};

// A music note rising from the instrument: world space, seconds.
struct Note {
    float   at[3] = {};
    float   velocity[3] = {};
    float   age = 0.0f;
    float   life = 1.6f;
    float   size = 1.8f;
    float   spin = 0.0f;
    float   wobble = 0.0f;
    int     glyph = 0;
    uint8_t rgb[3] = {255, 255, 255};
};

struct Posed {
    CFrame *frame = nullptr;
    float   game[4][4] = {};
    float   ours[4][4] = {};
    int     taken = -1; // the step it was last taken in
};

struct State {
    std::uint64_t               generation = ~std::uint64_t{0};
    std::map<std::string, Look> looks;
    std::string                 held;      // family in hand, "" for none
    float                       hold = 0;  // 0 put away .. 1 held, eased
    int                         played = 1000;
    CFrame                     *body = nullptr; // the player's frame, as last drawn
    std::map<std::string, Posed> posed;
    bool                        logged = false;
    int                         step = 0;
    float                       swing = 0; // how far into a note's motion, 0 .. 1 .. 0
    double                      beat = 0;  // the song's beats, smoothed between its events
    double                      rate = 1.6; // beats a second
    int                         burst = 0;  // golden notes still to burst out
    float                       dt = 1.0f / 60.0f;
    std::chrono::steady_clock::time_point last{};
    std::vector<Note>           notes;
    int                         spawn = 0; // notes played since the last draw
    std::uint32_t               seed = 12345;
    float                       since_note = 1.0f;
    float                       side = 1.0f;
    gfx::TextureHandle          note_texture = gfx::kNullTexture;
} L;

float Random() { // 0 .. 1
    L.seed = L.seed * 1664525u + 1013904223u;
    return static_cast<float>(L.seed >> 8) / 16777216.0f;
}

bool ReadMesh(const std::string &path, Piece &look) {
    std::vector<std::uint8_t> bytes;
    if (!dc::data::DataReadReadFile(path, bytes) || bytes.size() < 12 || std::memcmp(bytes.data(), "DCIM", 4) != 0) {
        return false;
    }
    std::uint32_t counts[2];
    std::memcpy(counts, bytes.data() + 4, 8);
    constexpr std::size_t kVertex = 6 * 4 + 4;
    if (bytes.size() != 12 + counts[0] * kVertex + counts[1] * 4) {
        return false;
    }
    look.vertices.resize(counts[0]);
    const std::uint8_t *p = bytes.data() + 12;
    for (gfx::Vertex3D &v : look.vertices) {
        std::memcpy(v.position, p, 12);
        std::memcpy(v.normal, p + 12, 12);
        std::memcpy(v.color, p + 24, 4);
        p += kVertex;
    }
    look.indices.resize(counts[1]);
    std::memcpy(look.indices.data(), p, counts[1] * 4);
    for (const std::uint32_t i : look.indices) {
        if (i >= counts[0]) {
            return false;
        }
    }
    return true;
}

void ReadJoints(const nlohmann::json &list, std::vector<Joint> &out) {
    if (!list.is_object()) {
        return;
    }
    for (const auto &[name, turn] : list.items()) {
        Joint joint{name};
        for (int a = 0; a < 3 && turn.is_array() && a < static_cast<int>(turn.size()); a++) {
            joint.turn[a] = turn[a].get<float>();
        }
        out.push_back(joint);
    }
}

void Load() {
    if (L.generation == dc::data::DataReadGeneration()) {
        return;
    }
    L.generation = dc::data::DataReadGeneration();
    L.looks.clear();
    L.posed.clear();
    std::vector<std::uint8_t> bytes;
    if (!dc::data::DataReadReadFile("instruments/look.json", bytes)) {
        std::printf("instruments: no instruments/look.json, Toan plays empty-handed\n");
        return;
    }
    const nlohmann::json doc = nlohmann::json::parse(bytes.begin(), bytes.end(), nullptr, false);
    if (!doc.is_object()) {
        std::printf("instruments: instruments/look.json is not valid JSON\n");
        return;
    }
    for (const auto &[family, entry] : doc.items()) {
        if (!entry.is_object()) {
            continue;
        }
        Look look;
        for (const nlohmann::json &item : entry.value("pieces", nlohmann::json::array())) {
            Piece             piece;
            const std::string mesh = item.value("mesh", "");
            if (!ReadMesh(mesh, piece)) {
                std::printf("instruments: %s: %s is missing or broken\n", family.c_str(), mesh.c_str());
                continue;
            }
            piece.joint = item.value("joint", "");
            for (int a = 0; a < 3; a++) {
                piece.at[a] = item.contains("at") ? item["at"][a].get<float>() : 0.0f;
                piece.turn[a] = item.contains("turn") ? item["turn"][a].get<float>() : 0.0f;
            }
            piece.scale = item.value("scale", 1.0f);
            const std::string follow = item.value("follow", "");
            piece.follow = follow == "left" ? 0 : follow == "right" ? 1 : -1;
            look.pieces.push_back(std::move(piece));
        }
        const nlohmann::json hands = entry.value("hands", nlohmann::json::object());
        for (int side = 0; side < 2; side++) {
            const char *name = side == 0 ? "left" : "right";
            if (!hands.is_object() || !hands.contains(name)) {
                continue;
            }
            const nlohmann::json &hand = hands[name];
            Hand                 &h = look.hands[side];
            h.on = hand.contains("at");
            const float elbow[3] = {side == 0 ? 1.0f : -1.0f, -0.5f, -0.6f}; // out to his side, down, behind
            for (int a = 0; a < 3; a++) {
                h.at[a] = h.on ? hand["at"][a].get<float>() : 0.0f;
                h.elbow[a] = hand.contains("elbow") ? hand["elbow"][a].get<float>() : elbow[a];
                h.play[a] = hand.contains("play") ? hand["play"][a].get<float>() : 0.0f;
            }
        }
        look.play_frames = std::max(1, entry.value("play_frames", 10));
        look.groove = entry.value("groove", 1.0f);
        if (entry.contains("notes_from") && entry["notes_from"].is_array() && entry["notes_from"].size() == 3) {
            look.has_notes_from = true;
            for (int a = 0; a < 3; a++) {
                look.notes_from[a] = entry["notes_from"][a].get<float>();
            }
        }
        ReadJoints(entry.value("pose", nlohmann::json::object()), look.pose);
        ReadJoints(entry.value("play", nlohmann::json::object()), look.play);
        L.looks.emplace(family, std::move(look));
    }
}

// Row vectors, as the game's matrices: v' = v * m.
void Multiply(const float a[4][4], const float b[4][4], float out[4][4]) {
    float r[4][4];
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            r[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + a[i][3] * b[3][j];
        }
    }
    std::memcpy(out, r, sizeof(r));
}

// Rotation by degrees about x, then y, then z.
void Rotation(const float turn[3], float out[4][4]) {
    const float cx = std::cos(turn[0] / kDegrees), sx = std::sin(turn[0] / kDegrees);
    const float cy = std::cos(turn[1] / kDegrees), sy = std::sin(turn[1] / kDegrees);
    const float cz = std::cos(turn[2] / kDegrees), sz = std::sin(turn[2] / kDegrees);
    const float x[4][4] = {{1, 0, 0, 0}, {0, cx, sx, 0}, {0, -sx, cx, 0}, {0, 0, 0, 1}};
    const float y[4][4] = {{cy, 0, -sy, 0}, {0, 1, 0, 0}, {sy, 0, cy, 0}, {0, 0, 0, 1}};
    const float z[4][4] = {{cz, sz, 0, 0}, {-sz, cz, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    Multiply(x, y, out);
    Multiply(out, z, out);
}

const Look *Held() {
    const auto found = L.looks.find(L.held);
    return found == L.looks.end() ? nullptr : &found->second;
}

// Where the joints of the hands and head are in Toan's own space, to place a new instrument by (KZ_INSTRUMENT_LOG=1).
void LogJoints(CFrame *body) {
    static const bool on = std::getenv("KZ_INSTRUMENT_LOG") != nullptr;
    if (!on || L.logged) {
        return;
    }
    L.logged = true;
    float root[4][4];
    body->GetLWMatrix(root);
    float inverse[4][4];
    std::memcpy(inverse, body->GetInverseMatrix(), sizeof(inverse));
    std::printf("instruments: root at %.2f %.2f %.2f\n", root[3][0], root[3][1], root[3][2]);
    for (const char *name : {"jnt2_1", "jnt11_1", "jnt12_1", "jnt9_1", "jnt9_2", "jnt10_1", "jnt17_1", "jnt17_2", "jnt18_1", "item"}) {
        char text[16];
        std::snprintf(text, sizeof(text), "%s", name);
        CFrame *joint = body->SearchFrame(text);
        if (joint == nullptr) {
            std::printf("instruments: joint %s: none\n", name);
            continue;
        }
        float world[4][4], local[4][4];
        joint->GetLWMatrix(world);
        Multiply(world, inverse, local);
        std::printf("instruments: joint %s at %.2f %.2f %.2f  x %.2f %.2f %.2f  y %.2f %.2f %.2f\n", name, local[3][0],
                    local[3][1], local[3][2], local[0][0], local[0][1], local[0][2], local[1][0], local[1][1], local[1][2]);
    }
}

void DrawPiece(CFrame *body, const Piece &piece, const float moved[3], float grow);

// Follows the music's beat: the sequencer's position moves only at its events, so a clock runs at its tempo between
// them and is pulled back to it when it falls behind or the song changes.
void FollowBeat() {
    const auto now = std::chrono::steady_clock::now();
    L.dt = L.last == std::chrono::steady_clock::time_point{} ? 1.0f / 60.0f
                                                             : std::clamp(std::chrono::duration<float>(now - L.last).count(), 0.0f, 0.1f);
    L.last = now;
    std::uint64_t ticks = 0;
    int           division = 0;
    std::uint32_t tempo = 0;
    if (!audio::DefaultMixer().SongClock(InstrumentMusicPort(), ticks, division, tempo)) {
        L.rate = 1.6; // no song: an easy 96 a minute
        L.beat += L.dt * L.rate;
        return;
    }
    const double measured = static_cast<double>(ticks) / division;
    L.rate = 1e6 / tempo;
    L.beat += L.dt * L.rate;
    if (measured > L.beat || L.beat - measured > 4.0) {
        L.beat = measured;
    }
}

// Two notes, white with a dark rim, drawn once: an eighth note (left half) and two beamed ones (right).
gfx::TextureHandle NoteTexture() {
    if (L.note_texture != gfx::kNullTexture) {
        return L.note_texture;
    }
    constexpr int kW = 128, kH = 64;
    auto capsule = [](float px, float py, float ax, float ay, float bx, float by, float r) {
        const float dx = bx - ax, dy = by - ay;
        const float h = std::clamp(((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
        return std::hypot(px - ax - dx * h, py - ay - dy * h) - r;
    };
    auto head = [](float px, float py, float cx, float cy) { // a tilted oval note head
        const float c = std::cos(-0.45f), s = std::sin(-0.45f);
        const float x = (px - cx) * c - (py - cy) * s, y = (px - cx) * s + (py - cy) * c;
        return (std::hypot(x / 10.5f, y / 7.5f) - 1.0f) * 7.5f;
    };
    auto shape = [&](float x, float y) {
        if (x < 64.0f) {
            float d = std::min(head(x, y, 24, 46), capsule(x, y, 33, 45, 33, 9, 2.0f));
            d = std::min(d, capsule(x, y, 33, 10, 42, 19, 2.6f));
            return std::min(d, capsule(x, y, 42, 19, 44, 31, 2.2f));
        }
        x -= 64.0f;
        float d = std::min(head(x, y, 15, 50), head(x, y, 45, 44));
        d = std::min(d, std::min(capsule(x, y, 24, 49, 24, 14, 2.0f), capsule(x, y, 54, 43, 54, 8, 2.0f)));
        return std::min(d, capsule(x, y, 24, 15, 54, 9, 3.6f));
    };
    std::vector<std::uint8_t> px(kW * kH * 4);
    for (int y = 0; y < kH; y++) {
        for (int x = 0; x < kW; x++) {
            float fill = 0, rim = 0;
            for (int sy = 0; sy < 4; sy++) {
                for (int sx = 0; sx < 4; sx++) {
                    const float d = shape(static_cast<float>(x) + (sx + 0.5f) / 4, static_cast<float>(y) + (sy + 0.5f) / 4);
                    fill += d < 0.0f ? 1.0f / 16 : 0.0f;
                    rim += d < 2.6f ? 1.0f / 16 : 0.0f;
                }
            }
            const float   lum = fill > 0 ? fill / std::max(rim, 1e-3f) : 0.0f; // white inside, dark at the rim
            std::uint8_t *o = &px[(y * kW + x) * 4];
            o[0] = o[1] = o[2] = static_cast<std::uint8_t>(40 + 215 * lum);
            o[3] = static_cast<std::uint8_t>(255 * rim);
        }
    }
    gfx::TextureDesc desc;
    desc.width = kW;
    desc.height = kH;
    desc.has_alpha = true;
    L.note_texture = gfx::CreateTexture(desc);
    if (L.note_texture != gfx::kNullTexture) {
        gfx::UpdateTextureNow(L.note_texture, 0, 0, 0, kW, kH, px.data());
    }
    return L.note_texture;
}

// New notes rise from above his hands (or the look's notes_from); old ones float up, sway and shrink away.
void StepNotes(CFrame *body, const Look *look) {
    constexpr float kFrame = 1.0f / 60.0f; // a game frame, as the hold and the note motion count them
    L.since_note += kFrame;
    if (L.spawn > 0 && body != nullptr && L.hold > 0.5f && L.since_note > 0.15f) { // a run of notes: a note now and then
        L.since_note = 0.0f;
        float from[3] = {0.0f, 12.0f, 2.5f};
        if (look != nullptr && look->has_notes_from) {
            std::memcpy(from, look->notes_from, sizeof(from));
        } else if (look != nullptr && (look->hands[0].on || look->hands[1].on)) {
            int n = 0;
            from[0] = from[1] = from[2] = 0.0f;
            for (const Hand &hand : look->hands) {
                for (int a = 0; a < 3 && hand.on; a++) {
                    from[a] += hand.at[a];
                }
                n += hand.on ? 1 : 0;
            }
            for (float &f : from) {
                f /= static_cast<float>(n);
            }
            from[1] += 1.5f;
            from[2] += 0.8f;
        }
        float root[4][4];
        body->GetLWMatrix(root);
        // soft gold, orange, sky, rose, mint; textured draws double the vertex colour, so 128 is full
        static constexpr std::uint8_t kColours[][3] = {{128, 113, 62}, {128, 90, 58}, {92, 112, 128}, {128, 96, 110}, {100, 128, 96}};
        L.side = -L.side; // to his left and right in turn, away from his face
        for (int k = 0; k < 1 && L.notes.size() < 32; k++) {
            Note        note;
            const float side = L.side * (0.6f + Random() * 0.7f), ahead = Random() - 0.3f;
            const float local[3] = {from[0] + side * 1.2f, from[1] + Random() * 0.6f, from[2] + 0.6f + ahead * 0.6f};
            for (int c = 0; c < 3; c++) {
                note.at[c] = local[0] * root[0][c] + local[1] * root[1][c] + local[2] * root[2][c] + root[3][c];
                note.velocity[c] = (side * 2.2f) * root[0][c] + (3.6f + Random() * 1.4f) * root[1][c] + 0.8f * root[2][c];
            }
            note.life = 1.4f + Random() * 0.6f;
            note.size = 1.3f + Random() * 0.5f;
            note.spin = (Random() - 0.5f) * 0.6f;
            note.wobble = Random() * 6.28f;
            note.glyph = Random() < 0.7f ? 0 : 1;
            std::memcpy(note.rgb, kColours[static_cast<int>(Random() * 4.999f)], 3);
            L.notes.push_back(note);
        }
    }
    L.spawn = 0;
    if (L.burst > 0 && body != nullptr) { // a song came true: gold notes all round him, rising
        float root[4][4];
        body->GetLWMatrix(root);
        for (int k = 0; k < L.burst; k++) {
            Note        note;
            const float angle = 6.2831853f * (static_cast<float>(k) + Random() * 0.5f) / static_cast<float>(L.burst);
            const float out[3] = {std::cos(angle), 0.0f, std::sin(angle)};
            for (int c = 0; c < 3; c++) {
                const float local[3] = {out[0] * 2.0f, 9.0f + Random() * 4.0f, out[2] * 2.0f};
                note.at[c] = local[0] * root[0][c] + local[1] * root[1][c] + local[2] * root[2][c] + root[3][c];
                note.velocity[c] = out[0] * 5.0f * root[0][c] + (5.0f + Random() * 2.0f) * root[1][c] + out[2] * 5.0f * root[2][c];
            }
            note.life = 1.6f + Random() * 0.5f;
            note.size = 1.6f + Random() * 0.5f;
            note.spin = (Random() - 0.5f) * 0.6f;
            note.wobble = Random() * 6.28f;
            note.glyph = k % 2;
            note.rgb[0] = 128;
            note.rgb[1] = 108;
            note.rgb[2] = 48;
            L.notes.push_back(note);
        }
        L.burst = 0;
    }
    for (Note &note : L.notes) {
        note.age += kFrame;
        for (int c = 0; c < 3; c++) {
            note.at[c] += note.velocity[c] * kFrame;
            note.velocity[c] *= 1.0f - 0.9f * kFrame; // slowing as it rises
        }
    }
    std::erase_if(L.notes, [](const Note &note) { return note.age >= note.life; });
}

void DrawNotes() {
    if (L.notes.empty() || NoteTexture() == gfx::kNullTexture) {
        return;
    }
    const RenderInfo &info = mgRenderInfo;
    float             right[3], up[3];
    for (int c = 0; c < 3; c++) {
        right[c] = info.view[c][0];
        up[c] = -info.view[c][1]; // eye y runs down the screen
    }
    const float rl = std::max(std::hypot(right[0], right[1], right[2]), 1e-6f), ul = std::max(std::hypot(up[0], up[1], up[2]), 1e-6f);
    std::vector<gfx::Vertex3D> vertices;
    std::vector<std::uint32_t> indices;
    for (const Note &note : L.notes) {
        const float t = note.age / note.life;
        // grows in with a little overshoot, shrinks away at the end
        const float in = std::min(1.0f, note.age / 0.18f);
        const float grow = (1.0f + 0.25f * std::sin(in * 3.14159f)) * in * std::min(1.0f, (1.0f - t) / 0.3f);
        const float size = note.size * grow * 0.5f;
        if (size <= 0.02f) {
            continue;
        }
        const float sway = std::sin(note.wobble + note.age * 5.0f) * 0.6f;
        const float angle = note.spin * note.age + std::sin(note.wobble + note.age * 4.0f) * 0.25f;
        const float ca = std::cos(angle), sa = std::sin(angle);
        const auto  first = static_cast<std::uint32_t>(vertices.size());
        static constexpr float kCorner[4][2] = {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};
        for (const auto &corner : kCorner) {
            const float   x = corner[0] * ca - corner[1] * sa, y = corner[0] * sa + corner[1] * ca;
            gfx::Vertex3D v{};
            for (int c = 0; c < 3; c++) {
                v.position[c] = note.at[c] + right[c] / rl * (x * size + sway) + up[c] / ul * y * size;
            }
            v.normal[1] = 1.0f;
            v.uv[0] = (corner[0] > 0 ? 0.5f : 0.0f) + (note.glyph ? 0.5f : 0.0f);
            v.uv[1] = corner[1] > 0 ? 0.0f : 1.0f;
            std::memcpy(v.color, note.rgb, 3);
            v.color[3] = 128;
            vertices.push_back(v);
        }
        indices.insert(indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
    }
    if (indices.empty()) {
        return;
    }
    const float        model[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    gfx::MeshConstants constants{};
    gfx::MeshTransform transform{};
    render::Draw3DSceneConstants(constants, info, model, &transform);
    constants.flags = gfx::kMeshVertexColor;
    for (int d = 0; d < 4; d++) {
        constants.diffuse[d] = constants.ambient_material[d] = 1.0f;
    }
    gfx::DrawState state = render::Draw3DState(info, false);
    state.blend = true;
    state.alpha.a = 0; // (Cs - Cd) * As + Cd
    state.alpha.b = 1;
    state.alpha.c = 0;
    state.alpha.d = 1;
    state.depth_test = gfx::DepthTest::GEqual;
    state.depth_write = true; // cut out where it shows: Toan, drawn after in town, stays behind a note in front of him
    state.alpha_test = true;
    state.alpha_func = gfx::AlphaFunc::Greater;
    state.alpha_ref = 0x30;
    state.cull = gfx::CullMode::None;
    gfx::TextureBinding binding{};
    binding.texture = L.note_texture;
    gfx::DrawMeshImmediate(vertices, indices, constants, binding, state, &transform);
}

} // namespace

void InstrumentLookSet(const char *family) {
    Load();
    if (family == nullptr) {
        L.held.clear();
        return;
    }
    L.held = family;
}

void InstrumentLookPlayed() {
    L.played = 0;
    L.spawn++;
}

double InstrumentLookBeat() {
    return L.beat - 0.06 * L.rate; // heard about 60 ms after the sequencer plays it
}

void InstrumentLookBurst(int count) {
    L.burst = std::min(count, 24);
}

void InstrumentLookDraw(CCharacter *player) {
    Load();
    // tuning look.json: KZ_INSTRUMENT_HOLD=<family> holds it all the time, KZ_INSTRUMENT_PLAY=1 plays every 30 frames
    static const char *force = std::getenv("KZ_INSTRUMENT_HOLD");
    static const bool  keep_playing = std::getenv("KZ_INSTRUMENT_PLAY") != nullptr;
    if (force != nullptr) {
        L.held = force;
    }
    if (keep_playing && L.played >= 30) {
        InstrumentLookPlayed();
    }
    FollowBeat();
    L.hold = std::clamp(L.hold + (L.held.empty() ? -0.1f : 0.1f), 0.0f, 1.0f);
    if (player == nullptr || player->frame == nullptr) {
        L.notes.clear();
        return;
    }
    if (L.body != player->frame) {
        L.posed.clear(); // a new place, a new model of him
        L.body = player->frame;
    }
    L.played++;
    const Look *look = Held();
    StepNotes(player->frame, look);
    DrawNotes();
    if (look == nullptr) {
        return;
    }
    LogJoints(player->frame);
    // it grows into his hands as the arms come up, with a little bounce, and shrinks away as they go down
    const float t = std::clamp((L.hold - 0.35f) / 0.65f, 0.0f, 1.0f);
    const float grow = t >= 1.0f ? 1.0f : 1.0f - std::pow(1.0f - t, 3.0f) + 0.12f * std::sin(t * 3.14159f);
    if (grow <= 0.01f) {
        return;
    }
    for (const Piece &piece : look->pieces) {
        float moved[3] = {};
        for (int a = 0; a < 3 && piece.follow >= 0; a++) {
            moved[a] = look->hands[piece.follow].play[a] * L.swing;
        }
        DrawPiece(player->frame, piece, moved, grow);
    }
}

namespace {

void DrawPiece(CFrame *body, const Piece &piece, const float moved[3], float grow) {
    CFrame *frame = body;
    if (!piece.joint.empty()) {
        char text[32];
        std::snprintf(text, sizeof(text), "%s", piece.joint.c_str());
        frame = body->SearchFrame(text);
        if (frame == nullptr) {
            return;
        }
    }
    float root[4][4], local[4][4], model[4][4];
    frame->GetLWMatrix(root);
    Rotation(piece.turn, local);
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            local[i][j] *= piece.scale * grow;
        }
        local[3][i] = piece.at[i] + moved[i];
    }
    Multiply(local, root, model);

    gfx::MeshConstants constants{};
    gfx::MeshTransform transform{};
    render::Draw3DSceneConstants(constants, mgRenderInfo, model, &transform);
    const float diffuse[4] = {1, 1, 1, 1}, ambient[4] = {1, 1, 1, 1}, specular[4] = {0, 0, 0, 0};
    render::Draw3DMaterial(constants, mgRenderInfo, diffuse, ambient, specular);
    constants.flags |= gfx::kMeshLit | gfx::kMeshVertexColor | gfx::kMeshFog;
    gfx::DrawState state = render::Draw3DState(mgRenderInfo, true);
    state.blend = false;
    state.depth_test = gfx::DepthTest::GEqual;
    state.depth_write = true;
    state.alpha_test = false;
    state.cull = gfx::CullMode::None;
    gfx::TextureBinding binding{};
    binding.texture = gfx::kNullTexture;
    gfx::DrawMeshImmediate(piece.vertices, piece.indices, constants, binding, state, &transform);
}

} // namespace

namespace {

// A joint to change this step, with the game's pose of it back on: a joint no motion has written since we changed it
// keeps the game's pose saved, so nothing piles up (as Dev Tools' fly pose).
Posed *Take(CFrame *body, const char *name) {
    Posed &posed = L.posed[name];
    if (posed.frame == nullptr || posed.taken != L.step) { // looked up at each step: a body loaded anew can stand at the last one's address, its bones elsewhere
        char text[32];
        std::snprintf(text, sizeof(text), "%s", name);
        CFrame *now = body->SearchFrame(text);
        if (now != posed.frame) {
            posed = {};
            posed.frame = now;
        }
        if (now == nullptr) {
            return nullptr;
        }
    }
    if (posed.taken != L.step) {
        posed.taken = L.step;
        if (std::memcmp(posed.frame->local, posed.ours, sizeof(posed.ours)) == 0) {
            std::memcpy(posed.frame->local, posed.game, sizeof(posed.game)); // not stepped since: the game's again
        }
        std::memcpy(posed.game, posed.frame->local, sizeof(posed.game));
    }
    return &posed;
}

void Put(Posed &posed) {
    posed.frame->world_valid = false;
    std::memcpy(posed.ours, posed.frame->local, sizeof(posed.ours));
}

using Vec = std::array<float, 3>;

Vec Row(const float m[4][4], int r) { return {m[r][0], m[r][1], m[r][2]}; }
Vec Sub(Vec a, Vec b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec Add(Vec a, Vec b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec Scale(Vec a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float Dot(Vec a, Vec b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec Cross(Vec a, Vec b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
float Length(Vec a) { return std::sqrt(Dot(a, a)); }
Vec Unit(Vec a) {
    const float l = Length(a);
    return l > 1e-6f ? Scale(a, 1.0f / l) : Vec{0, 0, 0};
}

// A point or a direction of root space in the world (row vectors: p * m).
Vec Apply(const float m[4][4], const float p[3], bool point) {
    Vec out{};
    for (int c = 0; c < 3; c++) {
        out[c] = p[0] * m[0][c] + p[1] * m[1][c] + p[2] * m[2][c] + (point ? m[3][c] : 0.0f);
    }
    return out;
}

// v turned by the rotation that takes direction from onto direction to (Rodrigues).
Vec Turned(Vec v, Vec from, Vec to) {
    from = Unit(from);
    to = Unit(to);
    Vec         axis = Cross(from, to);
    const float sin = Length(axis), cos = std::clamp(Dot(from, to), -1.0f, 1.0f);
    if (sin < 1e-6f) {
        return v;
    }
    axis = Scale(axis, 1.0f / sin);
    return Add(Add(Scale(v, cos), Scale(Cross(axis, v), sin)), Scale(axis, Dot(axis, v) * (1.0f - cos)));
}

bool Invert(const float m[4][4], float out[4][4]) {
    const float det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                      m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    if (std::fabs(det) < 1e-12f) {
        return false;
    }
    float r[4][4] = {};
    r[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) / det;
    r[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) / det;
    r[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) / det;
    r[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) / det;
    r[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) / det;
    r[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) / det;
    r[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) / det;
    r[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) / det;
    r[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) / det;
    for (int c = 0; c < 3; c++) {
        r[3][c] = -(m[3][0] * r[0][c] + m[3][1] * r[1][c] + m[3][2] * r[2][c]);
    }
    r[3][3] = 1.0f;
    std::memcpy(out, r, sizeof(r));
    return true;
}

// Turns a joint about its own origin, in the world, by the rotation that takes from onto to: its local matrix is set
// so its world one is world with each axis turned. world is the joint's world matrix, made the new one.
void TurnJoint(CFrame *joint, float world[4][4], Vec from, Vec to) {
    for (int r = 0; r < 3; r++) {
        const Vec axis = Turned(Row(world, r), from, to);
        for (int c = 0; c < 3; c++) {
            world[r][c] = axis[c];
        }
    }
    float parent[4][4], inverse[4][4];
    joint->parent->GetLWMatrix(parent);
    if (Invert(parent, inverse)) {
        Multiply(world, inverse, joint->local);
    }
}

// One arm reaching for a wrist place in root space: the elbow bends in the plane the elbow direction makes with it.
void Reach(CFrame *body, int side, const Hand &hand, float swing) {
    Posed *upper = Take(body, kArm[side][0]);
    Posed *elbow = Take(body, kArm[side][1]);
    if (upper == nullptr || elbow == nullptr || upper->frame->parent == nullptr) {
        return;
    }
    char wrist_name[16];
    std::snprintf(wrist_name, sizeof(wrist_name), "%s", kArm[side][2]);
    CFrame *wrist = body->SearchFrame(wrist_name);
    if (wrist == nullptr) {
        return;
    }
    float root[4][4], upper_world[4][4], elbow_world[4][4], wrist_world[4][4];
    body->GetLWMatrix(root);
    upper->frame->GetLWMatrix(upper_world);
    elbow->frame->GetLWMatrix(elbow_world);
    wrist->GetLWMatrix(wrist_world);
    const Vec s = Row(upper_world, 3), e = Row(elbow_world, 3), w = Row(wrist_world, 3);
    float     at[3];
    for (int a = 0; a < 3; a++) {
        at[a] = hand.at[a] + hand.play[a] * swing;
    }
    const Vec   goal = Apply(root, at, true);
    const Vec   target = Add(w, Scale(Sub(goal, w), L.hold)); // eased from where the game has it
    const float a = Length(Sub(e, s)), b = Length(Sub(w, e));
    const Vec   to_target = Sub(target, s);
    const float d = std::clamp(Length(to_target), std::fabs(a - b) + 0.01f, a + b - 0.01f);
    const Vec   u = Unit(to_target);
    Vec         pole = Apply(root, hand.elbow, false);
    pole = Unit(Sub(pole, Scale(u, Dot(pole, u))));
    if (Length(pole) < 0.5f) {
        return; // the elbow direction lies along the reach: no plane to bend in
    }
    const float cos = std::clamp((a * a + d * d - b * b) / (2.0f * a * d), -1.0f, 1.0f);
    const Vec   new_e = Add(s, Scale(Add(Scale(u, cos), Scale(pole, std::sqrt(1.0f - cos * cos))), a));
    const Vec   moved_w = Add(s, Turned(Sub(w, s), Sub(e, s), Sub(new_e, s)));
    TurnJoint(upper->frame, upper_world, Sub(e, s), Sub(new_e, s));
    Put(*upper);
    Multiply(elbow->frame->local, upper_world, elbow_world); // the elbow, as the turned upper arm carries it
    TurnJoint(elbow->frame, elbow_world, Sub(moved_w, new_e), Sub(Add(s, Scale(u, d)), new_e));
    Put(*elbow);
}

} // namespace

// The pose over his stand: joints turned in their own axes over the game's pose of them, then the arms reaching for
// the instrument, eased in and out.
void InstrumentPoseMotion(CFrame *frame) {
    if (frame == nullptr || frame != L.body || L.hold <= 0.0f) {
        return;
    }
    const Look *look = Held();
    static const Look none;
    if (look == nullptr) {
        look = &none;
    }
    std::map<std::string, std::array<float, 3>> turns;
    for (const Joint &j : look->pose) {
        turns[j.name] = {j.turn[0] * L.hold, j.turn[1] * L.hold, j.turn[2] * L.hold};
    }
    const float t = std::min(1.0f, static_cast<float>(L.played) / static_cast<float>(look->play_frames));
    const float swing = L.played < look->play_frames ? std::sin(t * 3.14159265f) : 0.0f; // out and back
    L.swing = swing;
    for (const Joint &j : look->play) {
        auto &turn = turns[j.name];
        for (int a = 0; a < 3; a++) {
            turn[a] += j.turn[a] * swing * L.hold;
        }
    }
    // the groove: his body sways from side to side across two beats, his head nods on each beat and with each note.
    // Spine and neck: x runs up them, y ahead, z across (bends forward); the head: x ahead, y down, z across (nods).
    const double beat = L.beat;
    const float  sway = static_cast<float>(std::sin(beat * 3.14159265));
    const float  pulse = std::exp(-6.0f * static_cast<float>(beat - std::floor(beat)));
    const float  g = look->groove * L.hold;
    turns["jnt2_1"][1] += 2.5f * sway * g;
    turns["jnt11_1"][1] -= 1.2f * sway * g;
    turns["jnt12_1"][0] -= 3.0f * sway * g;
    turns["jnt12_1"][2] += (3.0f * pulse + 5.0f * swing) * g;
    L.step++;
    for (const auto &[name, turn] : turns) {
        Posed *taken = Take(frame, name.c_str());
        if (taken == nullptr) {
            continue;
        }
        Posed &posed = *taken;
        float  rotation[4][4];
        Rotation(turn.data(), rotation);
        for (int k = 0; k < 3; k++) {
            for (int c = 0; c < 3; c++) {
                posed.frame->local[k][c] = rotation[k][0] * posed.game[0][c] + rotation[k][1] * posed.game[1][c] +
                                           rotation[k][2] * posed.game[2][c];
            }
        }
        Put(posed);
    }
    for (int side = 0; side < 2; side++) {
        if (look->hands[side].on) {
            Reach(frame, side, look->hands[side], swing);
        }
    }
}

} // namespace dc::game
