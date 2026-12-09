// Instruments mod: take out an instrument and play the place's own music instruments. See instrument.hpp.

// nlohmann/json must precede libgraph.h, whose B macro breaks its templates.
#include <nlohmann/json.hpp>

#include "instrument.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <memory>
#include <mutex>
#include <numbers>
#include <span>
#include <string>
#include <vector>

#include "audio/hdbank.hpp"
#include "audio/mixer.hpp"
#include "audio/sq.hpp"
#include "data/data_read.hpp"
#include "dngstatusdata.hpp"
#include "dun/gameloop.hpp"
#include "gamepad.hpp"
#include "monstorunit.hpp"
#include "savedata.hpp"
#include "platform/input.hpp"
#include "ui/framework.hpp"

namespace dc::game {

// sound.cpp (this mod's patch): the bank and songs the music port plays, and the bank's hash (as sound mods name it).
std::shared_ptr<const audio::Bank>                SoundMusicBank();
std::vector<std::shared_ptr<const audio::SqFile>> SoundMusicSongs();
std::uint64_t                                     SoundMusicBankHash();
int                                               SoundMusicPort();

namespace {

constexpr int kPort = 8;         // a mixer port the game never plays on (it uses 0-2 and 10-15)
constexpr int kChordChannel = 0; // each on its own channel, so one's note never cuts the other's
constexpr int kMelodyChannel = 1;
constexpr int kMidiChannel = 2;
constexpr int kSongChannel = 3; // the flourish when a song comes true
constexpr int kPortVolume = 200; // of 256: about as loud as the music
constexpr int kNoteKeys = 8;
constexpr int kWheel = 8;

constexpr std::array<int, 7> kMajor{0, 2, 4, 5, 7, 9, 11};
constexpr std::array<int, 7> kMinor{0, 2, 3, 5, 7, 8, 10};
constexpr const char        *kNames[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};

// D-pad then face buttons, low to high: the eight notes of the scale.
constexpr std::array<int, kNoteKeys> kPadNotes{PAD_DOWN, PAD_LEFT, PAD_UP, PAD_RIGHT, PAD_CROSS, PAD_SQUARE, PAD_TRIANGLE, PAD_CIRCLE};
constexpr std::array<const char *, kNoteKeys> kKeyNotes{"A", "S", "D", "F", "G", "H", "J", "K"};
constexpr std::array<const char *, kWheel>    kKeyChords{"1", "2", "3", "4", "5", "6", "7", "8"};

// Songs: short tunes on the scale's notes (0 = the first, A or D-pad down), heard by ear in any key or octave. Each
// does something on a dungeon floor, once a floor, and does more the better in time with the music it was played.
struct Song {
    const char        *name;
    std::array<int, 5> notes;
    int                floor; // learnt once this deep in any dungeon (1: from the start)
    const char        *does;
};
constexpr std::array<Song, 4> kSongs{{
    {"Slumber Song", {4, 2, 4, 2, 0}, 1, "monsters near you fall asleep"},
    {"Spring Song", {0, 1, 2, 4, 2}, 3, "fills your water"},
    {"Mending Song", {0, 2, 4, 7, 4}, 6, "heals you"},
    {"Dirge", {5, 4, 3, 2, 1}, 9, "monsters near you slow down for good"},
}};

struct Instrument {
    int         program = 0;
    bool        sustained = false; // its sample loops: it rings while held
    std::string name;              // from data/instruments/names.json, else Sustained / Plucked
    std::string holds;             // what Toan holds (look.json family)
};

struct State {
    bool out = false;
    bool may_play = false;
    bool pad_used = false; // the hints show the pad's buttons, else the keyboard's
    int  frames = 0;

    const audio::Bank                 *bank_seen = nullptr;
    std::shared_ptr<const audio::Bank> bank; // held while bound to the port
    std::vector<Instrument>            instruments;
    int                                current = 0;
    int                                tonic = 0;
    bool                               minor = false;
    bool                               key_known = false;

    int              chord = -1;     // wheel slot held (stick or number key), -1 none
    int              last_chord = 0; // what a strum plays with nothing held
    std::vector<int> ringing;        // chord notes sounding
    std::vector<int> strum;          // chord notes still to start, one a frame
    int              strum_velocity = 100;
    int              octave = 0; // keyboard Z / X

    std::array<int, kNoteKeys> pad_note{};
    std::array<int, kNoteKeys> key_note{};
    std::array<bool, kWheel>   key_chord{};
    int                        pad_prev = 0;
    bool                       stick_armed = true;
    bool                       stick_chord = false; // the left stick holds the chord (not a number key)
    bool                       touching = false;
    float                      touch_anchor = 0.0f;
    bool                       toggle_key = false;
    bool                       octave_down_key = false, octave_up_key = false, prev_key = false, next_key = false;
    std::string                notice;
    int                        notice_frames = 0;
    std::string                bank_name; // names.json's name for the bank, "" when it isn't listed
    std::uint64_t              names_generation = ~std::uint64_t{0};

    bool                         town = false, dungeon = false;
    std::vector<int>             heard;         // scale notes played lately (0-6), for the songs
    int                          heard_frame = 0;
    float                        harmony = 0;   // 0 .. 1: how well in time with the music he has been playing
    int                          beat_flash = 0; // frames the meter glows after a note on the beat
    std::array<std::uint64_t, kSongs.size()> sung{}; // the floor each song was last sung on (FloorKey)
    int                          visit = 0;      // dungeon trips: a floor sung on stays sung until the next trip
    bool                         was_in_town = true;
    int                          busk_notes = 0; // good notes towards the next tip
    int                          busk_total = 0; // Gilda tipped since the last dungeon trip
    std::vector<std::pair<int, int>> flourish;   // {frame, note}: on when positive, off when negative
} S;

std::mutex       g_midi_mutex;
std::vector<int> g_midi_notes; // notes the MIDI keyboard played since the last frame (the songs hear them)

std::atomic<bool> g_midi_played{false}; // a MIDI note since the last frame: the hand moves

std::atomic<std::int64_t> g_midi_note_ms{-100000}; // when the MIDI keyboard last played

std::int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Send(int status, int data1, int data2 = 0) {
    audio::DefaultMixer().ShortMessage(kPort, std::uint32_t(status) | std::uint32_t(data1 & 0x7F) << 8 | std::uint32_t(data2 & 0x7F) << 16);
}

void NoteOn(int channel, int note, int velocity) {
    if (note >= 0 && note < 128) {
        Send(0x90 | channel, note, velocity);
    }
}

void NoteOff(int channel, int note) {
    if (note >= 0 && note < 128) {
        Send(0x80 | channel, note, 0);
    }
}

// A drum kit is a sound per key; anything else that spans two octaves can play a tune.
bool Melodic(const audio::HdProgram &program) {
    if (!program.present || program.splits.empty()) {
        return false;
    }
    int low = 127, high = 0, narrow = 0;
    for (const audio::HdSplit &split : program.splits) {
        low = std::min<int>(low, split.key_low);
        high = std::max<int>(high, split.key_high);
        narrow += split.key_high - split.key_low <= 1;
    }
    const int splits = static_cast<int>(program.splits.size());
    return !(splits >= 4 && narrow * 10 >= splits * 6) && high - low >= 24;
}

// Krumhansl-Kessler key profiles.
constexpr std::array<double, 12> kMajorProfile{6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88};
constexpr std::array<double, 12> kMinorProfile{6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17};

double Correlation(const std::array<double, 12> &notes, const std::array<double, 12> &profile, int tonic) {
    double mean_n = 0, mean_p = 0;
    for (int i = 0; i < 12; i++) {
        mean_n += notes[i] / 12;
        mean_p += profile[i] / 12;
    }
    double num = 0, den_n = 0, den_p = 0;
    for (int i = 0; i < 12; i++) {
        const double n = notes[(tonic + i) % 12] - mean_n;
        const double p = profile[i] - mean_p;
        num += n * p;
        den_n += n * n;
        den_p += p * p;
    }
    return den_n > 0 && den_p > 0 ? num / std::sqrt(den_n * den_p) : 0;
}

// Names and what Toan holds, from data/instruments/names.json: the bank whose "hashes" holds the music bank's hash.
void NameInstruments() {
    char hash[17];
    std::snprintf(hash, sizeof(hash), "%016llx", static_cast<unsigned long long>(SoundMusicBankHash()));
    S.bank_name.clear();
    nlohmann::json            programs;
    std::vector<std::uint8_t> bytes;
    if (dc::data::DataReadReadFile("instruments/names.json", bytes)) {
        const nlohmann::json doc = nlohmann::json::parse(bytes.begin(), bytes.end(), nullptr, false);
        if (doc.is_object() && doc.contains("banks") && doc["banks"].is_object()) {
            for (const auto &[name, bank] : doc["banks"].items()) {
                const nlohmann::json hashes = bank.value("hashes", nlohmann::json::array());
                if (std::ranges::find(hashes, nlohmann::json(hash)) != hashes.end()) {
                    S.bank_name = name;
                    programs = bank.value("programs", nlohmann::json::object());
                }
            }
        } else {
            std::printf("instruments: instruments/names.json is not valid JSON\n");
        }
    }
    for (Instrument &instrument : S.instruments) {
        const std::string key = std::to_string(instrument.program);
        const nlohmann::json entry = programs.is_object() && programs.contains(key) ? programs[key] : nlohmann::json::object();
        instrument.name = entry.is_object() ? entry.value("name", "") : "";
        instrument.holds = entry.is_object() ? entry.value("holds", "") : "";
        if (instrument.name.empty()) {
            instrument.name = instrument.sustained ? "Sustained" : "Plucked";
        }
        if (instrument.holds.empty()) {
            instrument.holds = instrument.sustained ? "ocarina" : "lute";
        }
    }
    std::printf("instruments: bank %s (%s)\n", S.bank_name.empty() ? "not in names.json" : S.bank_name.c_str(), hash);
}

// Shows the current instrument in Toan's hands, or none while put away.
void ShowHeld() {
    InstrumentLookSet(S.out && !S.instruments.empty() ? S.instruments[S.current].holds.c_str() : nullptr);
}

// The bank the music plays changed (a new place, a hot reload): bind it, list its instruments, most used by the
// songs first, and find the songs' key from how long each pitch sounds in their melodic parts.
void FollowMusic() {
    std::shared_ptr<const audio::Bank> bank = SoundMusicBank();
    if (bank == nullptr || (bank.get() == S.bank_seen && S.names_generation == dc::data::DataReadGeneration())) {
        return;
    }
    S.names_generation = dc::data::DataReadGeneration();
    const int program_before = S.instruments.empty() ? -1 : S.instruments[S.current].program;
    const bool same_header = S.bank != nullptr && S.bank->Header().programs.size() == bank->Header().programs.size();
    S.bank_seen = bank.get();
    S.bank = bank;
    S.ringing.clear();
    S.strum.clear();
    audio::Mixer &mixer = audio::DefaultMixer();
    mixer.BindBank(kPort, bank);
    mixer.SetVolume(kPort, kPortVolume);

    const auto &programs = bank->Header().programs;
    std::vector<double>      used(programs.size(), 0.0);
    std::array<double, 12>   pitches{};
    for (const auto &file : SoundMusicSongs()) {
        for (const audio::SqSong &song : file->Songs()) {
            std::array<int, 16>                  program{};
            std::array<std::array<std::int64_t, 128>, 16> start;
            for (auto &channel : start) {
                channel.fill(-1);
            }
            std::int64_t now = 0;
            for (const audio::SqEvent &event : file->Events(song)) {
                now += event.delta;
                if (event.kind != audio::SqEventKind::Channel) {
                    continue;
                }
                const int channel = event.status & 0x0F;
                const int kind = event.status & 0xF0;
                const int note = event.data[0] & 0x7F;
                if (kind == 0xC0) {
                    program[channel] = note;
                } else if (kind == 0x90 && event.data[1] > 0) {
                    start[channel][note] = now;
                } else if ((kind == 0x80 || kind == 0x90) && start[channel][note] >= 0) {
                    const double length = std::min<double>(now - start[channel][note], song.division * 4.0);
                    start[channel][note] = -1;
                    const int p = program[channel];
                    if (p < static_cast<int>(programs.size()) && Melodic(programs[p])) {
                        used[p] += length;
                        pitches[note % 12] += length;
                    }
                }
            }
        }
    }

    double best = -2;
    S.key_known = false;
    for (int tonic = 0; tonic < 12; tonic++) {
        for (const bool minor : {false, true}) {
            const double r = Correlation(pitches, minor ? kMinorProfile : kMajorProfile, tonic);
            if (r > best && r != 0) {
                best = r;
                S.tonic = tonic;
                S.minor = minor;
                S.key_known = true;
            }
        }
    }
    if (!S.key_known) {
        S.tonic = 0;
        S.minor = false;
    }

    S.instruments.clear();
    for (int p = 0; p < static_cast<int>(programs.size()); p++) {
        if (!Melodic(programs[p])) {
            continue;
        }
        std::array<audio::Layer, 8> layers;
        const int count = bank->Resolve(p, 60, 100, layers);
        S.instruments.push_back({p, count > 0 && layers[0].vag != nullptr && layers[0].vag->loops});
    }
    NameInstruments();
    std::stable_sort(S.instruments.begin(), S.instruments.end(),
                     [&](const Instrument &a, const Instrument &b) { return used[a.program] > used[b.program]; });
    S.current = 0;
    if (same_header) { // a hot reload of the same bank keeps the instrument
        for (int i = 0; i < static_cast<int>(S.instruments.size()); i++) {
            if (S.instruments[i].program == program_before) {
                S.current = i;
            }
        }
    }
    if (!S.instruments.empty()) {
        for (const int channel : {kChordChannel, kMelodyChannel, kMidiChannel, kSongChannel}) {
            Send(0xC0 | channel, S.instruments[S.current].program);
        }
    }
    ShowHeld();
    std::printf("instruments: music bank with %zu playable instrument(s), key %s %s%s\n", S.instruments.size(),
                kNames[S.tonic], S.minor ? "minor" : "major", S.key_known ? "" : " (no notes found)");
}

const std::array<int, 7> &Scale() {
    return S.minor ? kMinor : kMajor;
}

// Scale degree (0 = the tonic, 7 = an octave up, and on) as a note around middle C.
int DegreeNote(int degree, int base) {
    return base + Scale()[degree % 7] + 12 * (degree / 7);
}

int MelodyBase() {
    return 60 + S.tonic - (S.tonic >= 6 ? 12 : 0);
}

// Wheel slot 0-6: the triad on that degree; 7: the tonic an octave up. Voiced like an open guitar chord.
std::vector<int> ChordNotes(int slot) {
    const int base = 48 + S.tonic - (S.tonic >= 6 ? 12 : 0);
    const int degree = slot % 7 + (slot == 7 ? 7 : 0);
    const int root = DegreeNote(degree, base);
    const int third = DegreeNote(degree + 2, base);
    const int fifth = DegreeNote(degree + 4, base);
    return {root, fifth, root + 12, third + 12, fifth + 12};
}

std::string ChordName(int slot) {
    const std::vector<int> notes = ChordNotes(slot);
    const int              third = (notes[3] - notes[0]) % 12;
    const int              fifth = (notes[1] - notes[0]) % 12;
    return std::string(kNames[notes[0] % 12]) + (fifth == 6 ? "dim" : third == 3 ? "m" : "");
}

void Mute() {
    for (const int note : S.ringing) {
        NoteOff(kChordChannel, note);
    }
    S.ringing.clear();
    S.strum.clear();
}

void Timed();
void Heard(int note);

void Strum(bool down) {
    Timed();
    Mute();
    S.strum = ChordNotes(S.chord >= 0 ? S.chord : S.last_chord);
    if (!down) {
        std::ranges::reverse(S.strum);
    }
    S.strum_velocity = 92 + std::rand() % 20;
    InstrumentLookPlayed();
}

void HoldChord(int slot) {
    if (slot == S.chord) {
        return;
    }
    if (slot < 0) {
        Mute(); // letting go of the chord stops it, as a hand leaving the strings
    } else {
        S.last_chord = slot;
    }
    S.chord = slot;
}

void Select(int step) {
    if (S.instruments.empty()) {
        return;
    }
    const int n = static_cast<int>(S.instruments.size());
    S.current = (S.current + step + n) % n;
    for (const int channel : {kChordChannel, kMelodyChannel, kMidiChannel, kSongChannel}) {
        Send(0xC0 | channel, S.instruments[S.current].program);
    }
    ShowHeld();
}

void TakeOut() {
    if (S.instruments.empty()) {
        S.notice = "There is no music here to play along with.";
        S.notice_frames = 150;
        return;
    }
    S.out = true;
    S.chord = -1;
    S.pad_note.fill(-1);
    S.key_note.fill(-1);
    S.key_chord.fill(false);
    S.stick_armed = false; // a stick held as it comes out does not strum
    S.stick_chord = false;
    ShowHeld();
    std::printf("instruments: out, program %d (%s, holds %s)\n", S.instruments[S.current].program,
                S.instruments[S.current].name.c_str(), S.instruments[S.current].holds.c_str());
}

void PutAway() {
    Mute();
    for (int i = 0; i < kNoteKeys; i++) {
        NoteOff(kMelodyChannel, S.pad_note[i]);
        NoteOff(kMelodyChannel, S.key_note[i]);
    }
    S.out = false;
    S.chord = -1;
    ShowHeld();
    std::printf("instruments: put away\n");
}

bool Held(const char *key) {
    return InputBindSourceHeld(key);
}

// Edge of a key: true the frame it goes down.
bool Pressed(const char *key, bool &was) {
    const bool now = Held(key);
    const bool pressed = now && !was;
    was = now;
    return pressed;
}

void Keyboard() {
    if (Pressed("P", S.toggle_key)) {
        if (S.out) {
            PutAway();
        } else if (S.may_play) {
            S.pad_used = false;
            TakeOut();
        }
    }
    if (!S.out) {
        return;
    }
    InputSetTextEntry(true); // letters play notes instead of walking; it lapses on its own once put away
    InputTakeText();
    if (Pressed("Z", S.octave_down_key)) {
        S.octave = std::max(S.octave - 1, -2);
    }
    if (Pressed("X", S.octave_up_key)) {
        S.octave = std::min(S.octave + 1, 2);
    }
    if (Pressed("Q", S.prev_key)) {
        Select(-1);
    }
    if (Pressed("E", S.next_key)) {
        Select(1);
    }
    for (int i = 0; i < kNoteKeys; i++) {
        const bool held = Held(kKeyNotes[i]);
        if (held && S.key_note[i] < 0) {
            S.key_note[i] = DegreeNote(i, MelodyBase() + 12 * S.octave);
            NoteOn(kMelodyChannel, S.key_note[i], 100);
            InstrumentLookPlayed();
            Heard(i);
            S.pad_used = false;
        } else if (!held && S.key_note[i] >= 0) {
            NoteOff(kMelodyChannel, S.key_note[i]);
            S.key_note[i] = -1;
        }
    }
    for (int i = 0; i < kWheel; i++) {
        const bool held = Held(kKeyChords[i]);
        if (held && !S.key_chord[i]) {
            HoldChord(i);
            Strum(true);
            S.pad_used = false;
        } else if (!held && S.key_chord[i] && S.chord == i) {
            HoldChord(-1);
        }
        S.key_chord[i] = held;
    }
}

void MidiSink(std::uint32_t message) {
    const int kind = message & 0xF0;
    if (kind < 0x80 || kind >= 0xF0 || kind == 0xC0 || (kind == 0xB0 && ((message >> 8) & 0x7F) == 0)) {
        return; // the instrument is chosen in the game, not by the keyboard's program or bank
    }
    audio::DefaultMixer().ShortMessage(kPort, (message & ~0x0Fu) | kMidiChannel);
    if (kind == 0x90 && ((message >> 16) & 0x7F) > 0) {
        g_midi_note_ms = NowMs();
        g_midi_played = true;
        const std::lock_guard lock(g_midi_mutex);
        g_midi_notes.push_back(static_cast<int>((message >> 8) & 0x7F));
    }
}

std::string InstrumentLabel() {
    const Instrument &instrument = S.instruments[S.current];
    return std::format("{} ({} of {})", instrument.name, S.current + 1, S.instruments.size());
}

std::string KeyLabel() {
    return std::format("Key: {} {}", kNames[S.tonic], S.minor ? "minor" : "major");
}

void Draw() {
    if (S.notice_frames > 0) {
        S.notice_frames--;
        ui::Label(S.notice, ui::ColorWhite, ui::Alignment::Left, true, 0.62f).Draw(14, S.out ? 368 : 434, 0x90);
    }
    if (!S.out) {
        if (!S.instruments.empty() && NowMs() - g_midi_note_ms < 3000) {
            ui::Label("Instrument: " + InstrumentLabel(), ui::ColorGold, ui::Alignment::Left, true, 0.6f).Draw(14, 434, 0x80);
        }
        return;
    }
    // The chord wheel, bottom right: the slot the stick (or number key) holds is lit.
    constexpr int   kCx = 560, kCy = 362, kRadius = 50;
    ui::TrackerWindow::DrawDark(kCx - 74, kCy - 74, 148, 44 + (148 - 44) * 16 / 22, 0x70);
    for (int i = 0; i < kWheel; i++) {
        const double angle = i * 2 * std::numbers::pi / kWheel;
        const int    x = kCx + static_cast<int>(std::lround(std::sin(angle) * kRadius));
        const int    y = kCy - static_cast<int>(std::lround(std::cos(angle) * kRadius)) - 8;
        const bool   lit = i == S.chord;
        const bool   last = S.chord < 0 && i == S.last_chord;
        ui::Label label(ChordName(i), lit ? ui::ColorGold : ui::ColorWhite, ui::Alignment::Left, true, lit ? 0.75f : 0.6f);
        label.Draw(x - label.GetWidth() / 2, y, lit ? 0x80 : last ? 0x70 : 0x48);
    }
    const std::string hints = S.pad_used
        ? "L stick: chord   R1/R2, R stick or touchpad: strum   D-pad + buttons: notes   L1/L2: octave   Select: instrument   Start: put away"
        : "1-8: chords   A S D F G H J K: notes   Z/X: octave   Q/E: instrument   P: put away";
    ui::TrackerWindow::DrawDark(8, 386, 470, 44 + (70 - 44) * 16 / 22, 0x70);
    ui::Label(InstrumentLabel(), ui::ColorGold, ui::Alignment::Left, true, 0.66f).Draw(18, 392);
    ui::Label(KeyLabel(), ui::ColorWhite, ui::Alignment::Left, true, 0.6f).Draw(18 + 230, 393, 0x80);
    // which entry of names.json this is, to fix a wrong name
    ui::Label entry(std::format("{} {}", S.bank_name.empty() ? "?" : S.bank_name, S.instruments[S.current].program),
                    ui::ColorWhite, ui::Alignment::Left, false, 0.45f);
    entry.SetCustomRgb(150, 150, 150);
    entry.Draw(18 + 380, 396, 0x60);
    ui::Label hint(hints, ui::ColorWhite, ui::Alignment::Left, true, 0.5f);
    hint.SetCustomRgb(190, 190, 190);
    hint.DrawWrapped(18, 414, 450, 15, 0x70);
}

int DeepestFloor() {
    if (SaveData == nullptr) {
        return 1;
    }
    int deepest = 0;
    for (const s8 floor : SaveData->GetDngStatus()->floor_reached) {
        deepest = std::max(deepest, floor + 1);
    }
    return std::max(deepest, 1);
}

bool Known(const Song &song) {
    return DeepestFloor() >= song.floor;
}

std::uint64_t FloorKey() {
    const CDngStatusData &status = *SaveData->GetDngStatus();
    return (static_cast<std::uint64_t>(S.visit) << 16 | static_cast<std::uint8_t>(status.cur_georama) << 8 |
            static_cast<std::uint8_t>(status.cur_floor)) + 1;
}

void Notice(const std::string &text) {
    S.notice = text;
    S.notice_frames = 240;
    std::printf("instruments: %s\n", text.c_str());
}

// A little run up the chord of the key, as the song comes true.
void Flourish(std::initializer_list<int> degrees) {
    int at = S.frames + 2;
    for (const int degree : degrees) {
        const int note = DegreeNote(degree, MelodyBase() + 12);
        S.flourish.push_back({at, note});
        S.flourish.push_back({-(at + 40), note});
        at += 5;
    }
}

// How a note or strum sits with the music's beat: on a beat or half beat it fills the harmony, off it drains a little.
// In a town, playing well in time draws tips from whoever is listening.
void Timed() {
    const double beat = InstrumentLookBeat() * 2.0;
    const double off = std::abs(beat - std::round(beat)) / 2.0; // in beats, 0 .. 0.25
    if (off < 0.08) {
        S.harmony = std::min(1.0f, S.harmony + 0.06f);
        S.beat_flash = 10;
        if (S.town && S.harmony > 0.6f && ++S.busk_notes >= 16 && SaveData != nullptr) {
            S.busk_notes = 0;
            CDngStatusData &status = *SaveData->GetDngStatus();
            const int       tip = std::min({3 + std::rand() % 6 + static_cast<int>(8 * S.harmony), 150 - S.busk_total,
                                            0xFFFF - static_cast<int>(status.money)});
            if (tip > 0) {
                status.money = static_cast<u16>(status.money + tip);
                S.busk_total += tip;
                InstrumentLookBurst(5);
                Flourish({4, 7});
                Notice(std::format("Someone listening tosses you {} Gilda.", tip));
            } else if (S.busk_total >= 150) {
                Notice("The town has heard you today. Come back after a trip down a dungeon.");
                S.busk_total = 151;
            }
        }
    } else {
        S.harmony = std::max(0.0f, S.harmony - 0.04f);
    }
}

void Sing(int index) {
    const Song &song = kSongs[index];
    const float power = 0.6f + 0.9f * S.harmony; // 0.6 played anyhow .. 1.5 right in time
    if (!S.dungeon || SaveData == nullptr) {
        InstrumentLookBurst(8);
        Flourish({0, 2, 4});
        Notice(std::format("{}: lovely, but its power wakes only on a dungeon floor.", song.name));
        return;
    }
    if (S.sung[index] == FloorKey()) {
        Notice(std::format("{}: already sung on this floor.", song.name));
        return;
    }
    CDngStatusData &status = *SaveData->GetDngStatus();
    const int       who = std::clamp<int>(status.cur_chara, 0, 5);
    std::string     what;
    if (index == 0 || index == 3) {
        const bool  sleep = index == 0;
        const float reach = sleep ? 90.0f : 140.0f;
        int         caught = 0;
        for (MONSTOR &monster : NowMonstorUnit != nullptr ? std::span(NowMonstorUnit->monster) : std::span<MONSTOR>()) {
            if (monster.state != 2 || monster.hp <= 0 || monster.player_distance > reach) {
                continue;
            }
            if (sleep) { // as the game's own stop: it stands, greyed, until it wears off or it is hit
                monster.stop_timer = std::max(monster.stop_timer, static_cast<s32>(300 * power));
                monster.poison_timer = 0;
                monster.slow_timer = 0;
                monster.anger_timer = 0;
                monster.movement_speed = 0;
            } else {
                monster.slow_timer = 180; // the game's slow, which lasts
                monster.anger_timer = 0;
            }
            caught++;
        }
        if (caught == 0) {
            Notice(std::format("{}: no monsters near enough to hear it.", song.name));
            return; // not spent
        }
        what = caught == 1 ? std::string(sleep ? "a monster falls asleep" : "a monster slows down")
                           : std::format("{} monsters {}", caught, sleep ? "fall asleep" : "slow down");
    } else if (index == 1) {
        const int water = std::max(10, static_cast<int>(status.water_max[who] * 0.4f * power));
        status.AddDrink(who, static_cast<s16>(water), 5.0f);
        what = "fresh water fills your flask";
    } else {
        const int life = std::max(5, static_cast<int>(status.max_hp[who] * 0.25f * power));
        status.AddNowLife(who, static_cast<s16>(life), 10.0f);
        what = std::format("{} life back", life);
    }
    S.sung[index] = FloorKey();
    InstrumentLookBurst(16);
    Flourish({0, 2, 4, 7});
    Notice(std::format("{}: {}{}", song.name, what, S.harmony > 0.7f ? " (in perfect time!)" : ""));
}

// A note of the scale (0 = the first) played: it may end a song.
void Heard(int note) {
    Timed();
    if (S.frames - S.heard_frame > 150) {
        S.heard.clear(); // a pause of over two seconds starts a new tune
    }
    S.heard_frame = S.frames;
    S.heard.push_back(note % 7);
    if (S.heard.size() > 8) {
        S.heard.erase(S.heard.begin());
    }
    for (int i = 0; i < static_cast<int>(kSongs.size()); i++) {
        const Song &song = kSongs[i];
        if (!Known(song) || S.heard.size() < song.notes.size()) {
            continue;
        }
        if (std::equal(song.notes.begin(), song.notes.end(), S.heard.end() - song.notes.size(),
                       [](int want, int got) { return want % 7 == got; })) {
            S.heard.clear();
            Sing(i);
            return;
        }
    }
}

// How much of a song's start the last notes played: lit in the songbook.
int Matched(const Song &song) {
    if (S.frames - S.heard_frame > 150) {
        return 0;
    }
    for (int k = std::min<int>(S.heard.size(), song.notes.size() - 1); k > 0; k--) {
        if (std::equal(song.notes.begin(), song.notes.begin() + k, S.heard.end() - k,
                       [](int want, int got) { return want % 7 == got; })) {
            return k;
        }
    }
    return 0;
}

void StepSongs() {
    S.harmony = std::max(0.0f, S.harmony - 0.0015f); // fades if he stops
    if (S.beat_flash > 0) {
        S.beat_flash--;
    }
    for (auto it = S.flourish.begin(); it != S.flourish.end();) {
        if (std::abs(it->first) > S.frames) {
            ++it;
            continue;
        }
        if (it->first > 0) {
            NoteOn(kSongChannel, it->second, 96);
        } else {
            NoteOff(kSongChannel, it->second);
        }
        it = S.flourish.erase(it);
    }
}

// The songbook, left: the songs he knows, their notes as the keys (or numbers, on the pad) that play them, lit as
// they are played; above, the harmony meter.
void DrawSongbook() {
    if (!S.out) {
        return;
    }
    constexpr int kX = 8, kY = 150, kW = 210;
    const int     rows = static_cast<int>(kSongs.size());
    const int     tall = 34 + rows * 30;
    ui::TrackerWindow::DrawDark(kX, kY, kW, 44 + (tall - 44) * 16 / 22, 0x68); // its height counts as the wheel's
    ui::Label title("Harmony", S.beat_flash > 0 ? ui::ColorGold : ui::ColorWhite, ui::Alignment::Left, true, 0.55f);
    title.Draw(kX + 10, kY + 7, 0x80);

    const int   lit = static_cast<int>(std::lround(S.harmony * 16));
    ui::Label filled(std::string(lit, 'I'), ui::ColorGold, ui::Alignment::Left, false, 0.6f);
    filled.Draw(kX + 78, kY + 6, S.beat_flash > 0 ? 0x80 : 0x70);
    ui::Label empty(std::string(16 - lit, 'I'), ui::ColorWhite, ui::Alignment::Left, false, 0.6f);
    empty.SetCustomRgb(90, 90, 90);
    empty.Draw(kX + 78 + filled.GetWidth(), kY + 6, 0x60);
    for (int i = 0; i < rows; i++) {
        const Song &song = kSongs[i];
        const int   y = kY + 28 + i * 30;
        if (!Known(song)) {
            ui::Label locked(std::format("? ? ? ? ?    reach floor {}", song.floor), ui::ColorWhite, ui::Alignment::Left, true, 0.5f);
            locked.SetCustomRgb(120, 120, 120);
            locked.Draw(kX + 10, y + 4, 0x60);
            continue;
        }
        const bool spent = S.dungeon && SaveData != nullptr && S.sung[i] == FloorKey();
        ui::Label  name(song.name, spent ? ui::ColorWhite : ui::ColorGold, ui::Alignment::Left, true, 0.52f);
        if (spent) {
            name.SetCustomRgb(130, 130, 130);
        }
        name.Draw(kX + 10, y, 0x80);
        const int matched = Matched(song);
        int       x = kX + 112;
        for (int n = 0; n < static_cast<int>(song.notes.size()); n++) {
            const std::string text = S.pad_used ? std::to_string(song.notes[n] + 1) : kKeyNotes[song.notes[n]];
            ui::Label         note(text, n < matched ? ui::ColorGold : ui::ColorWhite, ui::Alignment::Left, true, n < matched ? 0.62f : 0.52f);
            note.Draw(x, y - (n < matched ? 1 : 0), n < matched ? 0x80 : 0x68);
            x += 18;
        }
        ui::Label does(spent ? "sung on this floor" : song.does, ui::ColorWhite, ui::Alignment::Left, false, 0.42f);
        does.SetCustomRgb(170, 170, 170);
        does.Draw(kX + 10, y + 14, 0x60);
    }
}

} // namespace

void InstrumentFrame(bool town, bool dungeon) {
    const bool may_play = town || dungeon;
    S.frames++;
    S.may_play = may_play;
    S.town = town;
    S.dungeon = dungeon;
    if (town) {
        S.was_in_town = true;
    } else if (dungeon && S.was_in_town) {
        S.was_in_town = false; // a new trip down: songs may be sung again, the town's listeners tip again
        S.visit++;
        S.busk_total = 0;
    }
    MidiInputPoll(MidiSink);
    FollowMusic();
    if (S.out && !may_play) {
        PutAway(); // an event, a menu or a new place took over
    }
    Keyboard();
    if (g_midi_played.exchange(false) && S.out) {
        InstrumentLookPlayed();
    }
    std::vector<int> midi;
    {
        const std::lock_guard lock(g_midi_mutex);
        midi.swap(g_midi_notes);
    }
    for (const int note : midi) { // a key's note in the scale, any octave, is heard as that note of the scale
        const auto at = std::ranges::find(Scale(), ((note - S.tonic) % 12 + 12) % 12);
        if (S.out && at != Scale().end()) {
            Heard(static_cast<int>(at - Scale().begin()));
        } else if (S.out) {
            Timed();
        }
    }
    StepSongs();
    if (!S.strum.empty()) { // a strum sounds string by string, a frame apart
        const int note = S.strum.front();
        S.strum.erase(S.strum.begin());
        NoteOn(kChordChannel, note, S.strum_velocity);
        S.ringing.push_back(note);
        S.strum_velocity = std::max(S.strum_velocity - 4, 60);
    }
    Draw();
    DrawSongbook();
}

void InstrumentPad(PAD_STATUS *status) {
    const int buttons = status->button;
    const int pressed = buttons & ~S.pad_prev;
    const int sticks = PAD_L3 | PAD_R3;
    const bool both_sticks = (buttons & sticks) == sticks && (S.pad_prev & sticks) != sticks;
    S.pad_prev = buttons;
    if (!S.out) {
        if (both_sticks && S.may_play) {
            S.pad_used = true;
            TakeOut();
        }
        if (!S.out) {
            return;
        }
    } else if (pressed & PAD_START || both_sticks) { // not the press that just took it out
        PutAway();
    }
    if (S.out) { // put away this read, the game still sees the pad let go until the next
        if (pressed & PAD_SELECT) {
            Select((buttons & PAD_L1) ? -1 : 1);
        }

        // Left stick: a slot of the wheel, 0 straight up and on clockwise.
        const int dx = status->left_x - 128, dy = status->left_y - 128;
        const int reach = dx * dx + dy * dy;
        if (reach > 72 * 72) {
            const double angle = std::atan2(double(dx), double(-dy));
            HoldChord((static_cast<int>(std::lround(angle / (2 * std::numbers::pi / kWheel))) + kWheel) % kWheel);
            S.stick_chord = true;
        } else if (reach < 36 * 36 && S.stick_chord) { // only the stick lets go of what the stick held
            HoldChord(-1);
            S.stick_chord = false;
        }

        if (pressed & PAD_R2) {
            Strum(true);
        }
        if (pressed & PAD_R1) {
            Strum(false);
        }
        const int ry = status->right_y - 128;
        if (S.stick_armed && std::abs(ry) > 96) { // a flick of the right stick
            Strum(ry > 0);
            S.stick_armed = false;
        } else if (std::abs(ry) < 40) {
            S.stick_armed = true;
        }
        float tx = 0, ty = 0;
        if (InputTouchFinger(tx, ty)) { // a swipe on the touchpad, down or up
            if (!S.touching) {
                S.touch_anchor = ty;
            } else if (std::abs(ty - S.touch_anchor) > 0.12f) {
                Strum(ty > S.touch_anchor);
                S.touch_anchor = ty;
            }
            S.touching = true;
        } else {
            S.touching = false;
        }

        const int octave = (buttons & PAD_L1 ? 12 : 0) - (buttons & PAD_L2 ? 12 : 0);
        for (int i = 0; i < kNoteKeys; i++) {
            if (pressed & kPadNotes[i]) {
                NoteOff(kMelodyChannel, S.pad_note[i]);
                S.pad_note[i] = DegreeNote(i, MelodyBase() + octave);
                NoteOn(kMelodyChannel, S.pad_note[i], 104);
                InstrumentLookPlayed();
                Heard(i);
            } else if (!(buttons & kPadNotes[i]) && S.pad_note[i] >= 0) {
                NoteOff(kMelodyChannel, S.pad_note[i]);
                S.pad_note[i] = -1;
            }
        }
        if (buttons != 0 || reach > 36 * 36 || std::abs(ry) > 40) {
            S.pad_used = true;
        }
    }
    // The game sees the pad let go: Toan stands and listens to himself.
    status->button = 0;
    status->left_x = status->left_y = status->right_x = status->right_y = 0x80;
}

} // namespace dc::game
