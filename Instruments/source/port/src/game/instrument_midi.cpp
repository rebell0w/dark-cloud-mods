// Instruments mod: MIDI keyboards on Windows, through winmm (loaded when first needed, so nothing new is linked).

#include <cstdint>

namespace dc::game {
void MidiInputPoll(void (*sink)(std::uint32_t message));
}

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>

#include <atomic>
#include <cstdio>
#include <vector>

namespace dc::game {

namespace {

using GetNumDevs = UINT(WINAPI *)();
using Open = MMRESULT(WINAPI *)(LPHMIDIIN, UINT, DWORD_PTR, DWORD_PTR, DWORD);
using Handle = MMRESULT(WINAPI *)(HMIDIIN);

struct Winmm {
    bool       tried = false;
    GetNumDevs count = nullptr;
    Open       open = nullptr;
    Handle     start = nullptr, stop = nullptr, close = nullptr;
} W;

std::vector<HMIDIIN>                    g_open;
UINT                                    g_devices = 0;
int                                     g_frames = 0;
std::atomic<void (*)(std::uint32_t)>    g_sink{nullptr};

void CALLBACK OnMidi(HMIDIIN, UINT message, DWORD_PTR, DWORD_PTR data, DWORD_PTR) {
    if (message == MIM_DATA) {
        if (auto sink = g_sink.load()) {
            sink(static_cast<std::uint32_t>(data));
        }
    }
}

bool Load() {
    if (!W.tried) {
        W.tried = true;
        if (HMODULE dll = LoadLibraryW(L"winmm.dll")) {
            W.count = reinterpret_cast<GetNumDevs>(GetProcAddress(dll, "midiInGetNumDevs"));
            W.open = reinterpret_cast<Open>(GetProcAddress(dll, "midiInOpen"));
            W.start = reinterpret_cast<Handle>(GetProcAddress(dll, "midiInStart"));
            W.stop = reinterpret_cast<Handle>(GetProcAddress(dll, "midiInStop"));
            W.close = reinterpret_cast<Handle>(GetProcAddress(dll, "midiInClose"));
        }
    }
    return W.count && W.open && W.start && W.stop && W.close;
}

} // namespace

void MidiInputPoll(void (*sink)(std::uint32_t message)) {
    g_sink = sink;
    if (g_frames++ % 120 != 0 || !Load()) { // every two seconds: a keyboard plugged in or out
        return;
    }
    const UINT devices = W.count();
    if (devices == g_devices) {
        return;
    }
    for (HMIDIIN in : g_open) {
        W.stop(in);
        W.close(in);
    }
    g_open.clear();
    g_devices = devices;
    for (UINT i = 0; i < devices; i++) {
        HMIDIIN in = nullptr;
        if (W.open(&in, i, reinterpret_cast<DWORD_PTR>(&OnMidi), 0, CALLBACK_FUNCTION) == MMSYSERR_NOERROR) {
            W.start(in);
            g_open.push_back(in);
        }
    }
    std::printf("instruments: %u MIDI input(s), %zu opened\n", devices, g_open.size());
}

} // namespace dc::game

#else

void dc::game::MidiInputPoll(void (*)(std::uint32_t)) {}

#endif
