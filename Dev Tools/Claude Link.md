# Claude Link

Dev Tools lets an AI helper such as Claude Code see your running game and run console commands in it. It uses three
plain text files in the game's run folder (`Chronicle\port\run`, where `dev_autoexec.txt` lives). Nothing goes over the
network: anything on your PC that can write files there can use it.

| File | Who writes it | What it holds |
|---|---|---|
| `claude_in.txt` | you / Claude | console commands, one a line (`#` comments, `wait N` frames), run like `exec` |
| `claude_state.txt` | the game, twice a second | frame, console state, queued commands, and what `where` says |
| `claude_out.txt` | the game | every console line of this run, commands (`> warp norune`) and their answers |

The game takes `claude_in.txt` (renames it, runs it, deletes it), so each file runs once. Commands run only once a
town, dungeon or cutscene is up, and after a `warp` the rest wait for the new map, as `DC_CONSOLE_EXEC` does.

## Pairing Claude Code

1. Turn on Dev Tools in the Mod Manager and Build & Play.
2. Open Claude Code in your Dark Cloud folder (the one with `Chronicle` and `mods`) and say:

   > Read `mods/Dev Tools/Claude Link.md`. While I play, you can read `Chronicle/port/run/claude_state.txt`
   > and `claude_out.txt`, and run console commands by writing them to `Chronicle/port/run/claude_in.txt`.

Then ask things like "where am I?", "warp me to Wise Owl floor 3 and give me 5 Fruits of Eden" or "freeze
everything and put the camera on me". When Claude changes a mod's data (models, textures, props) while you play from
Build & Play, the Mod Manager reloads the room by itself. Code changes still need Build & Play again.

## For Claude

- Write `claude_in.txt` whole in one go (write a temp file, then rename it to `claude_in.txt`); if the file is still
  there, the game has not taken the last batch yet: wait or add to it.
- `help` lists the commands, `help <command>` explains one; the answers land in `claude_out.txt`.
- The console changes the player's save once they save: say so before giving items, story or flags.
- Not in the co-op build (its console is a different one).
