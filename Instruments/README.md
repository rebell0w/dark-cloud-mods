# Instruments

Take out an instrument anywhere you walk freely, in a town or on a dungeon floor, and play along with the music. All 246 instruments in the game's own music are here, read straight from its sound files and played through the game's own reverb. The mod works out the key of the song that is playing and puts every chord and note in it, so nothing you play is wrong.

**[Download](https://github.com/rebell0w/dark-cloud-mods/releases/latest/download/Instruments.zip)**

## Play along

<img src="../_media/instruments/play.webp" width="600">

The music around you fades away while the instrument is out, so you hear yourself, and fades back in when you put it away. Toan stands still holding the instrument he plays; it grows into his hands, his hands move on every note, little coloured music notes float up, and he sways and nods to the beat.

| | Controller | Keyboard |
|---|---|---|
| Take out / put away | **L3 + R3** / **Start** | **P** |
| Chords | left stick picks one on the wheel; strum with **R2** (down) and **R1** (up), a flick of the right stick, or a swipe on a PS4/PS5 touchpad | **1-8** |
| Notes of the scale | D-pad and face buttons (**L1** an octave up, **L2** down) | **A S D F G H J K** (**Z/X** octave) |
| Change instrument | **Select** (**L1 + Select** goes back) | **Q / E** (hold to go faster) |

A MIDI keyboard plugged in plays the chosen instrument any time, even while walking. Plug it in before or during play; it is found within two seconds.

## 246 instruments, each held the right way

<img src="../_media/instruments/switch.webp" width="600">

It starts on the instrument the music around you uses most, and changing goes through all of them, grouped by kind. Toan holds a matching one, made for the mod: a little pipe organ for pianos, organs and synths, lute, fiddle and bow, harp, flute, ocarina, handbell, frame drum, horn or accordion. The panel shows the instrument's name.

## Songs with powers

<img src="../_media/instruments/slumber.webp" width="600">

With the instrument out, the songbook on the left lists short tunes. Play their notes in order (keyboard letters, the numbers 1-8 as the D-pad and face buttons low to high, or the same notes on a MIDI keyboard in any octave) and they come true on a dungeon floor, once a floor:

- **Slumber Song:** monsters near you fall asleep.
- **Spring Song:** fills your water.
- **Mending Song:** heals you.
- **Dirge:** monsters near you slow down for good.

You learn the later ones by going deeper (floors 3, 6 and 9 of any dungeon).

## Harmony and busking

Notes and strums played on the music's beat fill the harmony meter, and a song played in good time is stronger. Play well in time in a town and people listening toss you Gilda (up to 150 between dungeon trips).

## Good to know

- Each of the 246 instruments was named and matched by ear. To fix a wrong one, open `data/instruments/names.json` in this mod's folder, find its place and number (shown in grey on the panel) and change `"name"` or `"holds"`. How each is held is in `data/instruments/look.json`.
- Code mod: it needs a rebuild (**Build & Play** in the Mod Manager).

[Back to all mods](../README.md)
