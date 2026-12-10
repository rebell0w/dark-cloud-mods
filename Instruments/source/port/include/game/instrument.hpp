#pragma once

#include <cstdint>

namespace dc::game {

struct PAD_STATUS;
class CCharacter;
class CFrame;

/**
 * The instrument family Toan holds ("lute", "flute", ... as data/instruments/look.json names them), or null to put it
 * away. His arms ease up into the pose and down again.
 */
void InstrumentLookSet(const char *family);

/**
 * A note was played: the hand that plays it moves (look.json "play").
 */
void InstrumentLookPlayed();

/**
 * Where the music is, in beats, as the player hears it (a little behind the sequencer).
 */
double InstrumentLookBeat();

/**
 * The mixer port the music he plays along with is on (the BGM's or, on a dungeon floor, the ambient loop's).
 */
int InstrumentMusicPort();

/**
 * A song came true: a ring of golden notes bursts from him.
 */
void InstrumentLookBurst(int count);

/**
 * Called right after the player is drawn (town and dungeon): draws the instrument in his hands.
 */
void InstrumentLookDraw(CCharacter *player);

/**
 * Called in a motion's step after it has set the joints, before the skin bends: the player's arms hold the instrument.
 */
void InstrumentPoseMotion(CFrame *frame);

/**
 * Instruments mod: Toan takes out an instrument and plays the instruments of the music around him, in its key.
 *
 * Called once a frame after the mode has run (the scene is drawn). town / dungeon: walking freely in a town or on a
 * dungeon floor, the only times the instrument may be taken out; it is put away when that ends. Follows the music's
 * bank, reads the keyboard while the instrument is out, plays strummed notes, hears the songs played and draws the
 * chord wheel and the songbook.
 */
void InstrumentFrame(bool town, bool dungeon);

/**
 * Called as pad 1 is read: L3 + R3 take the instrument out; while it is out the pad plays it and the game sees
 * the pad let go.
 */
void InstrumentPad(PAD_STATUS *status);

/**
 * Opens every MIDI input (again when one is plugged in or out) and hands each channel message, packed status first,
 * to sink on the driver's thread. Called once a frame; does nothing where there is no MIDI support.
 */
void MidiInputPoll(void (*sink)(std::uint32_t message));

} // namespace dc::game
