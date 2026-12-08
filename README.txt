DARK CLOUD MODS FOLDER
======================
Each mod is one folder in here (or install a .zip from the Mod Manager).
Making mods: read MODDING_GUIDE.md in this folder.

  My Mod\
    mod.json      name, version, author, description (optional)
    data\         game files to replace or add, laid out like Chronicle\port\run\data
                  e.g.  data\dun\pack\maindat.pac
    patches\      code changes: unified diffs (*.patch) against the Chronicle source
    source\       code changes: whole source files copied over Chronicle (same paths)

Turn mods on/off by double-clicking them in the Mod Manager.
Lower in the list wins when two mods replace the same file.
Your original game data and source are never lost: content mods are layered into
port\run\data_modded, and code changes are undone from backups before each build.
