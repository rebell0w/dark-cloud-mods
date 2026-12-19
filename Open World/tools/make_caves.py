"""Writes the caves' event scripts and their dungeon files into data/dun: py make_caves.py <a folder with the game's
dun/script/d01, d02 and d04/event.stb.dcs, as ModManager/dcscript.py get writes them>.

A cave is an extra dungeon (More Dungeons) of three floors on the tables of one of the game's. Its script is that
dungeon's without its story: the floor's start and the way on are written here, and what nothing calls any more is left
out. The last floor has the cave's treasure beside the way out until it is taken (flag, open_world_caves.cpp) and leads
back out to the land."""
import json, os, re, sys

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "data", "dun")
# id, name, the game's dungeon, its folder, floor map, first floor (from 0), the town it is by, treasure, flag
CAVES = [
    ("ow_grotto", "Windmill Grotto", 0, "d01", "d01main_a", 4, 0, 181, 8140),
    ("ow_hollow", "Hollow of the Old Owl", 1, "d02", "d02main_a", 4, 1, 180, 8141),
    ("ow_smugglers", "Smugglers' Cave", 0, "d01", "d01main_b", 10, 2, 178, 8142),
    ("ow_shrine", "Buried Shrine", 3, "d04", "d04main_b", 9, 3, 178, 8143),
]
# What the game's own floor start runs, by dungeon: the map put up, its doors, how the party comes in.
PARTS = {"d01": ("sub_30", "sub_45", "program_150"), "d02": ("sub_24", "sub_34", "program_150"), "d04": ("sub_11", "sub_49", "program_101")}
# The treasure's place from the way out's: so much higher, so far before it (out of reach of its gate) and to the side. It opens from the way out's side.
BOX = {"d01": ("0.0", "75.0", "14.0"), "d02": ("-4.0", "110.0", "22.0"), "d04": ("48.0", "160.0", "14.0")}
KEEP = {90, 5, 15, 16, 100, 150, 160, 161, 250, 350, 351, 360, 361, 365, 366, 370}

START = """func program_100() {
    int v0;
    int v1;
    float v2;
    float v3;
    float v4;
    GET_FLOOR_LEVEL(&v0);
    GET_OLD_FLOOR_LEVEL(&v1);
    if (v1 == -1) {
        wait;
        OPEN_ENTRANCE_WINDOW(&v0);
        wait;
    } else {
        v0 = v0 + 1;
    }
    if (v0 < %(first)d) {
        v0 = %(first)d;
    }
    if (v0 > %(last)d) {
        v0 = %(last)d;
    }
    SET_FLOOR_LEVEL(v0);
    SET_DUNGEON_MAP("%(map)s", 1);
    %(put)s();
    SET_RANDOM_MAP();
    LOAD_MONSTOR();
    %(doors)s();
    if (v0 == %(last)d) {
        SGET_GAME_FLAG(%(flag)d, &v1);
        if (!v1) {
            GET_OBJHDL(0, -1, "out_2");
            GET_OBJHDL_POS(0, &v2, &v3, &v4);
            SET_IBOX(v2 + %(side)s, v3 + %(up)s, v4 - %(before)s, %(item)d);
        }
    }
    %(enter)s();
    SET_NPC_POS(-1, 0.0, 0.0, %(stand)s);
    SET_NPC_MOTION(-1, 0);
    RESET_CAMERA_ANGLE(3.14);
    GO_DUNGEON();
    wait;
    return 0;
}
"""


def functions(text):
    return {m.group(1): m.group(0) for m in re.finditer(r"^func (\w+)\(.*?^}\n", text, re.M | re.S)}


def main(source):
    for cave, name, base, folder, floor_map, first, town, item, flag in CAVES:
        text = open(os.path.join(source, folder, "event.stb.dcs"), encoding="utf8").read()
        funcs = functions(text)
        put, doors, enter = PARTS[folder]
        last = first + 2
        funcs["program_100"] = START % {"first": first, "last": last, "map": floor_map, "put": put, "doors": doors, "enter": enter,
                                        "flag": flag, "item": item, "up": BOX[folder][0], "before": BOX[folder][1], "side": BOX[folder][2], "stand": "100.0" if folder == "d04" else "40.0"}
        # The way on: from the last floor out to the land, else as the game has it.
        way = funcs["program_160"]
        v = re.search(r"OPEN_ESCAPE_WINDOW\(&(v\d+)\);", way).group(1)
        way = way.replace("OPEN_ESCAPE_WINDOW(&%s);" % v, "GET_FLOOR_LEVEL(&%s);\n    if (%s >= %d) {\n        %s = 2;\n    } else {\n        OPEN_ESCAPE_WINDOW(&%s);\n    }" % (v, v, last, v, v))
        funcs["program_160"], n = re.subn(r"MAP_JUMP\([^)]*\);", "MAP_JUMP(%d);" % (town + 1), way)
        assert n == 1, (cave, n)
        programs = [(int(a), b) for a, b in re.findall(r"^program (\d+) = (\w+);", text, re.M) if int(a) in KEEP]
        used, look = [], ["main"] + [b for _, b in programs]
        while look:
            f = look.pop()
            if f not in used:
                used.append(f)
                look += [g for g in re.findall(r"\b(\w+)\(", funcs[f].split("{", 1)[1]) if g in funcs]
        # An event number somebody still turns on must have its program.
        have = {a for a, _ in programs}
        for f in used:
            for a in re.findall(r"RUN_SCRIPT_NO\((\d+)", funcs[f]):
                assert int(a) in have, (cave, f, a)
        os.makedirs(os.path.join(OUT, "script", cave), exist_ok=True)
        with open(os.path.join(OUT, "script", cave, "event.stb.dcs"), "w", encoding="utf8", newline="\n") as out:
            out.write("// Open World: the %s. Written by tools/make_caves.py from the game's %s script.\n" % (name, folder))
            out.write("script event;\nmain = main;\n" + "".join("program %d = %s;\n" % p for p in programs) + "\n")
            out.write("\n".join(funcs[f] for f in funcs if f in used))
        os.makedirs(os.path.join(OUT, "extra"), exist_ok=True)
        with open(os.path.join(OUT, "extra", cave + ".json"), "w", encoding="utf8", newline="\n") as out:
            json.dump({"name": name, "base": base, "script": "dun/script/%s/event.stb" % cave, "town": town}, out, indent=2)
            out.write("\n")
        print(cave, len(used), "functions, floors", first + 1, "to", last + 1)


main(sys.argv[1])
