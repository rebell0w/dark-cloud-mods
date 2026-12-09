"""Companions of Terra: the arrival cutscenes, as programs of each town's own event script.

Each town's game script (gedit/<town>/event.stb) is decompiled with ModManager/dcscript.py, the cot_* helpers and
one program per arrival are appended, and the result is written as the mod's data/gedit/<town>/event.stb.dcs (the
Mod Manager compiles it). The text goes in lang/en_us.json and en_gb.json as gedit.<town>.<town>.<id> (the town's
<town>_N.mes, read with its script).

companions.cpp starts program 900 + scene (TakeSceneEvent) when an arrival begins, waits for it to end and then shows
the scene's closing pages (the dog's name, "has joined") in the villager speech bubble as before.

Shots are placed relative to Toan where the scene starts: d is along his facing, s to his right, h up, so a scene
plays the same wherever he stands. Run: py tools/make_scenes.py  (then build or deploy the mod).
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
MOD = os.path.dirname(HERE)
ROOT = os.path.dirname(os.path.dirname(MOD))  # DarkCloudPC
sys.path.insert(0, os.path.join(ROOT, 'ModManager'))
import dcscript  # noqa: E402
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pet_motion  # noqa: E402

GAME_DATA = os.path.join(ROOT, 'Chronicle', 'port', 'run', 'data')
PI = 3.14159

# Window 1 is the town's speech bubble. Positions are the 3x3 screen grid (1 top left .. 9 bottom right); the
# tail (shippo) points at a spot on the 640x448 screen.
TOP = 2
# The lowest a camera goes: below this the town grass (Modern Grass & Relief) fills the frame.
GRASS = 12.0

HELPERS = r'''
// ---- Companions of Terra: helpers for the arrival cutscenes (tools/make_scenes.py) ----

// Waits on a message window until cross has paged through and closed it.
func cot_mes(int a0) {
    int v1;
    int v2;
    int v3;
    int v4;
    while (1) {
        GET_PADDOWN(&v1);
        CHECK_MES(a0, &v4);
        CHECK_MES_COMPLETE(a0, &v2);
        CHECK_MES_WAIT(a0, &v3);
        if (v1 & 32) {
            if (v3) {
                MES_NEXTPAGE(a0);
            }
            if (v2) {
                MES_CLOSE(a0);
                wait;
                break;
            }
            if (!v3 && !v2) {
                SET_MES_DRAWSPEED(a0, 0.0);
            }
        }
        wait;
    }
    return 0;
}

// Shows message a0 in the speech bubble at screen spot a1, its tail on (a3, a4) when a2, and waits for it.
func cot_say(int a0, int a1, int a2, int a3, int a4) {
    wait;
    SET_MES_SHIPPO(1, a2);
    MES_MAKE(1, a0);
    SET_MES_POS(1, a1);
    SET_MES_AUTOSET(1, a3, a4, a3, a4);
    cot_mes(1);
    SET_MES_POS(1, 0);
    SET_MES_SHIPPO(1, 0);
    return 0;
}

func cot_wait(int a0) {
    while (a0 > 0) {
        a0 = a0 - 1;
        wait;
    }
    return 0;
}

func cot_fade() {
    int v0;
    v0 = 0;
    wait;
    while (!v0) {
        wait;
        CHECK_FADE(&v0);
    }
    return 0;
}

// A spot d along Toan's facing (a3 = sin, a4 = cos of it) and s to his right of Toan's (a0, a1, a2), h up.
func cot_cam(float a0, float a1, float a2, float a3, float a4, float a5, float a6, float a7) {
    SET_CAMERA_POS(a0 + a3 * a5 + a4 * a6, a1 + a7, a2 + a4 * a5 - a3 * a6);
    return 0;
}

func cot_ref(float a0, float a1, float a2, float a3, float a4, float a5, float a6, float a7) {
    SET_CAMERA_REF(a0 + a3 * a5 + a4 * a6, a1 + a7, a2 + a4 * a5 - a3 * a6);
    return 0;
}

func cot_put(int a0, float a1, float a2, float a3, float a4, float a5, float a6, float a7, float a8) {
    SET_NPC_POS(a0, a1 + a4 * a6 + a5 * a7, a2 + a8, a3 + a5 * a6 - a4 * a7);
    return 0;
}

'''


class Scene:
    """One program's text. Locals: v0-v2 Toan's spot, v3-v5 his rotation, v6/v7 sin/cos of his facing,
    v8 a frame counter, v9 t (0..1), v10 eased t, v11 a spare float."""

    def __init__(self, program, name):
        self.program, self.name = program, name
        self.lines = []

    def __call__(self, line):
        self.lines.append('    ' + line)

    # -- placement (d, s, h relative to Toan) --
    @staticmethod
    def spot(d, s, h):
        return f'{_f(d)}, {_f(s)}, {_f(h)}'

    def cam(self, d, s, h):
        self(f'cot_cam(v0, v1, v2, v6, v7, {self.spot(d, s, max(h, GRASS))});')

    def ref(self, d, s, h):
        self(f'cot_ref(v0, v1, v2, v6, v7, {self.spot(d, s, h)});')

    def put(self, actor, d, s, h=0.0):
        self(f'cot_put({actor}, v0, v1, v2, v6, v7, {self.spot(d, s, h)});')

    def face(self, actor, turn):
        """Turns an actor to Toan's facing plus turn (PI: facing him, from in front of him)."""
        self(f'SET_NPC_ROT({actor}, 0.0, v4 + {_f(turn)}, 0.0);')

    def shot(self, cam, ref):
        self.cam(*cam)
        self.ref(*ref)

    def load(self, actor, folder, chr_name, scale, motion=0, cfg='info.cfg'):
        self(f'SET_CURRENT_DIR("{folder}");')
        self(f'LOAD_CHR_FILE("{chr_name}");')
        self('cot_load();')
        self('ACTIVE_FILE_BUFFER(0, 0);')
        self(f'LOAD_CHARA({actor}, "{cfg}");')
        self(f'SET_NPC_SCALE({actor}, {_f(scale)});')
        self(f'SET_NPC_MOTION({actor}, {motion});')
        self(f'NPC_DRAW(1, {actor});')
        self(f'NPC_DRAW_SHADOW(1, {actor});')

    def say(self, mes, tail=None, pos=TOP):
        if tail is None:
            self(f'cot_say({mes}, {pos}, 0, 320, 224);')
        else:
            self(f'cot_say({mes}, {pos}, 1, {int(tail[0])}, {int(tail[1])});')

    def motion(self, actor, motion, speed=None):
        self(f'SET_NPC_MOTION({actor}, {motion}' + (f', {_f(speed)}' if speed else '') + ');')

    def wait(self, frames):
        self(f'cot_wait({frames});')

    def glide(self, frames, cam=None, ref=None, moves=(), extra=()):
        """Over frames, eases the camera from cam[0] to cam[1] (and its target ref) and slides each actor of moves
        ((actor, (d, s, h), (d, s, h), arc)) along, with arc frames of hop; extra: lines run each frame, in which
        v9 is t and v10 the eased t."""
        self('v8 = 0;')
        self(f'while (v8 <= {frames}) {{')
        self(f'    v9 = (float)v8 / {_f(frames)};')
        self('    v10 = v9 * v9 * (3.0 - 2.0 * v9);')
        if cam:
            a, b = ((d, s, max(h, GRASS)) for d, s, h in cam)
            self(f'    cot_cam(v0, v1, v2, v6, v7, {_mix(a, b, "v10")});')
        if ref:
            self(f'    cot_ref(v0, v1, v2, v6, v7, {_mix(ref[0], ref[1], "v10")});')
        for actor, a, b, arc in moves:
            spot = _mix(a, b, 'v9')
            if arc:
                d, s, h = spot.split(', ')
                spot = f'{d}, {s}, {h} + {_f(arc)} * sin(v9 * {_f(PI)})'
            self(f'    cot_put({actor}, v0, v1, v2, v6, v7, {spot});')
        for line in extra:
            self('    ' + line)
        self('    v8 = v8 + 1;')
        self('    wait;')
        self('}')

    def orbit(self, frames, centre, radius, height, start, sweep, ref_h, extra=()):
        """Circles the camera round a spot (d, s) at radius, from angle start through sweep (radians)."""
        cd, cs = centre
        self('v8 = 0;')
        self(f'while (v8 <= {frames}) {{')
        self(f'    v9 = (float)v8 / {_f(frames)};')
        self('    v10 = v9 * v9 * (3.0 - 2.0 * v9);')
        self(f'    v11 = {_f(start)} + {_f(sweep)} * v10;')
        self(f'    cot_cam(v0, v1, v2, v6, v7, {_f(cd)} + {_f(radius)} * cos(v11), {_f(cs)} + {_f(radius)} * sin(v11), {_f(height)});')
        self(f'    cot_ref(v0, v1, v2, v6, v7, {_f(cd)}, {_f(cs)}, {_f(ref_h)});')
        for line in extra:
            self('    ' + line)
        self('    v8 = v8 + 1;')
        self('    wait;')
        self('}')

    def text(self):
        head = [f'func {self.name}() {{',
                '    float v0;', '    float v1;', '    float v2;', '    float v3;', '    float v4;', '    float v5;',
                '    float v6;', '    float v7;', '    int v8;', '    float v9;', '    float v10;', '    float v11;',
                '    print("companions: cutscene ' + str(self.program) + '\\n");',
                '    FADE_OUT(24);',
                '    cot_fade();',
                '    GET_NPC_POS(-1, &v0, &v1, &v2);',
                '    GET_NPC_ROT(-1, &v3, &v4, &v5);',
                '    v6 = sin(v4);',
                '    v7 = cos(v4);',
                '    SET_NPC_MOTION(-1, 0);',
                '    SET_CAMERA_SPEED(0);',
                '    SET_PROJECTION(600);',
                '    CLEAR_EVENT_BUFF();']
        tail = ['    FADE_OUT(30);',
                '    cot_fade();',
                '    FINISH();',
                '    SET_NPC_POS(-1, v0, v1, v2);',
                '    SET_NPC_ROT(-1, v3, v4, v5);',
                '    SET_NPC_MOTION(-1, 0);',
                '    FADE_IN(30);',
                '    return 0;',
                '}']
        return '\n'.join(head + self.lines + tail) + '\n'


def _f(x):
    if isinstance(x, str):
        return x
    s = f'{float(x):.4f}'.rstrip('0')
    return s + '0' if s.endswith('.') else s


def _mix(a, b, t):
    return ', '.join(_f(x) if x == y else f'{_f(x)} + {_f(y - x)} * {t}' for x, y in zip(a, b))


# ------------------------------------------------------------------------------------------------- the scenes
CALM = 0.05  # keys a frame a sculpted pet's idle and sit play at (companions_town.cpp kCalm)
CAT_WALK = 0.3  # the game cat's walk at its own pace (its info.cfg), for the cat and the familiar


def gait(species, action, scale, per_frame):
    """The pace (keys a frame) at which a sculpted pet's gait keeps its paws planted while it moves per_frame."""
    return per_frame / (pet_motion.reach(species, action) * scale)


# Actor slots: 0 the companion, 1 the friend who speaks. Companion motions (their mod animations): 0 idle,
# 1 sit, 2 walk, 3 brace, 4 run; the owl 0 perch, 2 fly; the bot 0 idle, 1 roll.

CHARA = 'gedit/e01/chara/'
TALK_L = (250, 250)  # the tail's spot for a friend framed left of centre


def dog():
    sc = Scene(900, 'cot_dog')
    sc.load(0, CHARA, 'c04dog.chr', 1.3, 0)
    sc.motion(0, 0, CALM)
    sc.put(0, 150, 6)
    sc.face(0, PI)
    # Over Toan's shoulder, the square ahead; a dog stands far off, ears up.
    sc.shot((-34, 16, 20), (120, 2, 10))
    sc('FADE_IN(30);')
    sc('cot_fade();')
    sc.glide(90, cam=((-34, 16, 20), (-26, 12, 17)), ref=((120, 2, 10), (140, 5, 8)))
    sc.say(9300, tail=(330, 250))
    # Low on the dog: it drops into a play bow, then gallops over.
    sc.shot((122, -12, 5), (150, 6, 7))
    sc.motion(0, 3)
    sc.wait(40)
    sc.motion(0, 4, gait('dog', 'run', 1.3, 128 / 140))
    sc.glide(140, cam=((20, -22, 6), (14, -24, 9)), ref=((150, 6, 8), (22, 2, 8)),
             moves=[(0, (150, 6, 0), (22, 2, 0), 0)])
    # It slows to a trot, then wriggles in a happy play bow at his feet, tail going.
    sc.motion(0, 2, gait('dog', 'walk', 1.3, 9 / 40))
    sc.glide(40, cam=((14, -24, 9), (12, -22, 9)), ref=((22, 2, 8), (13, 0, 6)),
             moves=[(0, (22, 2, 0), (13, 0, 0), 0)])
    sc.motion(0, 3)
    sc.wait(60)
    sc.motion(0, 1, CALM)
    sc.say(9301)
    # Renee, from her doorway; the camera settles on the two of them.
    sc.glide(150, cam=((-24, 32, 24), (-12, 22, 15)), ref=((10, 0, 10), (12, 0, 8)))
    sc.say(9302)
    sc.shot((22, -6, 6), (12, 0, 9))
    sc.motion(0, 0, CALM)
    sc.wait(70)
    return sc


def familiar():
    sc = Scene(907, 'cot_familiar')
    sc.load(0, CHARA, 'c04fam.chr', 0.01, 0)
    sc.put(0, 40, 0, 4)
    sc.face(0, PI)
    sc.load(1, 'gedit/e03/chara/', 'c05a.chr', 1.0, 0)
    sc.put(1, 24, -28)
    sc.face(1, PI / 2)
    sc.shot((-30, 12, 22), (40, 0, 10))
    sc('FADE_IN(30);')
    sc('cot_fade();')
    sc.say(9310, tail=(330, 230))
    # Starlight gathers: the familiar grows out of nothing while the camera circles it.
    sc.orbit(180, (40, 0), 30, 14, PI, 1.4, 9,
             extra=['SET_NPC_SCALE(0, 0.01 + 0.99 * v10);', 'cot_put(0, v0, v1, v2, v6, v7, 40.0, 0.0, 4.0 + 6.0 * v10);'])
    sc.say(9311)
    # Ruby steps up.
    sc.shot((40, -2, 14), (24, -28, 14))
    sc.say(9312, tail=TALK_L)
    # It pads down the air to him, still floating, its paws walking.
    sc.motion(0, 2, CAT_WALK * 0.8)
    sc.glide(150, moves=[(0, (40, 0, 10), (14, 4, 7), 0)],
             cam=((-20, 18, 18), (-14, 14, 15)), ref=((30, 0, 10), (12, 2, 9)))
    sc.motion(0, 0)
    sc.wait(50)
    return sc


def owl():
    sc = Scene(901, 'cot_owl')
    sc.load(0, 'gedit/e02/chara/', 'c04owl.chr', 0.5, 2)
    sc.put(0, 130, 40, 70)
    sc.face(0, PI)
    sc.load(1, 'gedit/e02/chara/', 'p32a.chr', 1.0, 0)
    sc.put(1, 28, -30, 0.6)  # the elder is short: a touch up, so the grass doesn't swallow him
    sc.face(1, PI / 2)
    sc.shot((-10, 8, 12), (90, 30, 50))
    sc('FADE_IN(30);')
    sc('cot_fade();')
    sc.say(9300, tail=(400, 120))
    # It glides down in a long arc to his arm.
    sc.glide(120, cam=((-10, 8, 12), (-22, 20, 16)), ref=((110, 36, 60), (12, 3, 16)),
             moves=[(0, (130, 40, 70), (12, 3, 17), 0)])
    sc.motion(0, 0)
    sc.say(9301)
    # From above, looking down over the tall grass at the little elder (a low shot shows only grass and his head).
    sc.shot((34, -4, 27), (28, -30, 7))
    sc.say(9302, tail=TALK_L)
    sc.shot((22, 10, 18), (12, 3, 16))
    sc.wait(60)
    return sc


def hare():
    sc = Scene(903, 'cot_hare')
    sc.load(0, CHARA, 'c04hare.chr', 0.95, 1)
    sc.motion(0, 1, CALM)
    # Brownboo's walkways are narrow: it starts straight ahead on Toan's path.
    sc.put(0, 52, 0)
    sc.face(0, PI)
    sc.shot((30, -6, 12), (52, 0, 6))
    sc('FADE_IN(30);')
    sc('cot_fade();')
    sc.say(9300, tail=(330, 260))
    # It bounds over: six low bounds, one gallop loop (16 keys) each.
    sc.motion(0, 4, 1.0)
    sc.shot((-18, -14, 14), (34, 0, 6))
    spots = [(52 - (52 - 13) * k / 6, k / 6) for k in range(7)]
    for a, b in zip(spots, spots[1:]):
        sc.glide(16, moves=[(0, (a[0], a[1], 0), (b[0], b[1], 0), 2.5)], ref=((a[0], a[1], 6), (b[0], b[1], 6)))
    sc.motion(0, 1, CALM)
    sc.shot((22, -10, 6), (12, 1, 6))
    sc.say(9301)
    sc.glide(100, cam=((-20, 24, 20), (-12, 16, 15)), ref=((12, 0, 10), (12, 1, 8)))
    sc.say(9302)
    sc.wait(40)
    return sc


def cat():
    sc = Scene(904, 'cot_cat')
    sc.load(0, CHARA, 'c04hcat.chr', 1.1, 2)
    # It comes up behind Toan, along the way he came (ground he has just walked, not over the water).
    sc.put(0, -34, 6)
    sc.face(0, 0)
    sc.load(1, CHARA, 'c04b.chr', 1.0, 0, cfg='base.cfg')  # c04b has no info.cfg
    sc.put(1, 26, -28)
    sc.face(1, PI / 2)
    sc.shot((22, -8, 16), (-34, 6, 6))
    sc('FADE_IN(30);')
    sc('cot_fade();')
    sc.say(9300, tail=(330, 260))
    # An unhurried walk up to his heels (about a cat's walking pace) ...
    sc.motion(0, 2, CAT_WALK)
    sc.glide(170, cam=((22, -8, 16), (16, -14, 12)), ref=((-34, 6, 6), (-9, 0, 5)),
             moves=[(0, (-34, 6, 0), (-9, 0, 0), 0)])
    # ... then half way round his legs, rubbing past them, to sit in front of him.
    sc.shot((14, 16, 8), (0, 0, 5))
    sc('v8 = 0;')
    sc('while (v8 <= 190) {')
    sc('    v11 = 3.1416 + (float)v8 / 190.0 * 3.1416;')
    sc('    cot_put(0, v0, v1, v2, v6, v7, 9.0 * cos(v11), 9.0 * sin(v11), 0.0);')
    sc('    SET_NPC_ROT(0, 0.0, v4 + 3.1416 - v11 - 1.5708, 0.0);')
    sc('    v8 = v8 + 1;')
    sc('    wait;')
    sc('}')
    sc.face(0, PI)
    sc.motion(0, 1)
    sc.shot((24, -8, 7), (9, 0, 6))
    sc.say(9301)
    sc.shot((34, 6, 15), (26, -28, 14))
    sc.say(9302, tail=TALK_L)
    sc.wait(40)
    return sc


def fox():
    sc = Scene(905, 'cot_fox')
    sc.load(0, CHARA, 'c04fox.chr', 1.0, 0)
    sc.motion(0, 0, CALM)
    sc.put(0, 80, 34)
    sc.face(0, PI + 0.5)
    sc.load(1, 'gedit/e04/chara/', 'c10a.chr', 1.0, 0)
    sc.put(1, 28, -30)
    sc.face(1, PI / 2)
    sc.shot((50, 10, 6), (80, 34, 7))
    sc('FADE_IN(30);')
    sc('cot_fade();')
    sc.say(9300, tail=(330, 250))
    # It edges out of the shade, then trots over.
    sc.motion(0, 2, gait('fox', 'walk', 1.0, 27.8 / 140))
    sc.glide(140, moves=[(0, (80, 34, 0), (56, 20, 0), 0)], ref=((80, 34, 7), (56, 20, 7)))
    sc.face(0, PI + 0.3)
    sc.motion(0, 4, gait('fox', 'run', 1.0, 45.3 / 70))
    sc.shot((-16, 24, 10), (40, 10, 6))
    sc.glide(70, moves=[(0, (56, 20, 0), (14, 3, 0), 0)], ref=((56, 20, 6), (14, 3, 6)))
    sc.face(0, PI)
    sc.motion(0, 1, CALM)
    sc.shot((24, -8, 7), (13, 3, 7))
    sc.say(9301)
    sc.shot((36, 6, 15), (28, -30, 15))
    sc.say(9302, tail=TALK_L)
    sc.wait(40)
    return sc


def bot():
    sc = Scene(906, 'cot_bot')
    sc.load(0, 'dun/monstor/', 'c04bot.chr', 0.45, 0)
    sc.put(0, 90, 0)
    sc.face(0, PI)
    sc.load(1, 'gedit/e05/chara/', 'c18p.chr', 1.0, 0)
    sc.put(1, 30, -28)
    sc.face(1, PI / 2)
    sc.shot((-30, 14, 18), (90, 0, 8))
    sc('FADE_IN(30);')
    sc('cot_fade();')
    sc.say(9300, tail=(330, 250))
    sc.motion(0, 1)
    sc.glide(130, cam=((50, -22, 8), (22, -22, 9)), ref=((90, 0, 6), (14, 0, 6)),
             moves=[(0, (90, 0, 0), (14, 0, 0), 0)])
    sc.motion(0, 0)
    sc.shot((36, -16, 14), (14, 0, 8))
    sc.say(9301)
    sc.shot((38, 6, 15), (30, -28, 15))
    sc.say(9302, tail=TALK_L)
    sc.wait(40)
    return sc


# Text: (id, English). The speaker's name heads a line said by someone, as the companions' bubbles do.
def said(who, line):
    return '{highlight}' + who + '{/color}\n' + line


TOWNS = {
    'e01': ([dog, familiar], {
        9300: 'Woof! Woof!\nBarking rings out from across\nthe square.',
        9301: 'A dog bounds across the square\nand leaps up at {name1},\ntail wagging wildly.'
              '{page}It is the dog he grew up with,\nback from the Atla at last.',
        9302: said('Renee', 'It waited for you all this\ntime, dear. Even sealed away,\nit never stopped looking for you.'),
        9310: 'A soft chime rings out by\nDran\'s Windmill, though no bell\nhangs there.',
        9311: 'Starlight gathers into a\ntwo-tailed cat. Its memories\nrestored, it has slipped out of time!',
        9312: said('Ruby', 'A familiar! A mage\'s friend\nfrom long ago. Its starlight\nwards off curses and other ills.'),
    }),
    'e02': ([owl], {
        9300: 'Hoo... hoo...\nA soft call drifts down from\nbeside the Wise Owl shop.',
        9301: 'A small brown owl glides down\nand lands on {name1}\'s arm.'
              '{page}Its wing has mended, and its\nnest is safe in Matataki.',
        9302: said('Mr. Moustache', 'Hoo-hoo! That one has been\nwatching for you. Take it along\nand it will spy out treasure.'),
    }),
    's04': ([hare], {
        9300: 'A silver hare sits up among\nthe Moon Fruits, ears high.',
        9301: 'It is the one from the forest,\nhome at last, and it bounds\nstraight to {name1}.',
        9302: said('Moon Fruit Keeper', 'You found it! And look, it\nfollows you. Take it along:\nMoon Hares bring luck!'),
    }),
    'e03': ([cat], {
        9300: 'Mrrow?\nA meow drifts up from the docks\nby Ruty\'s fish store.',
        9301: 'A slate-grey cat pads up the\npier and winds round {name1}\'s\nlegs. The Shipwreck cat is home!',
        9302: said('Xiao', 'Meow! It says it knows every\nspot where the fish bite.\nLet\'s take it with us!'),
    }),
    'e04': ([fox], {
        9300: 'Yip! Yip!\nA small bark sounds from the\nshade by the oasis.',
        9301: 'A sandy little fox with\nenormous ears trots out of the\nshade. The temple fox is home!',
        9302: said('Ungaga', 'A desert fox always knows\nwhere the water is. Take it,\nand the sun won\'t dry you out.'),
    }),
    'e05': ([bot], {
        9300: 'Beep... beep-boop!\nA whirring sound comes from\nthe Lookout.',
        9301: 'A little moon robot clanks\nup, its eye blinking. The Moon\nSea parts, put back together!',
        9302: said('Osmond', 'Good as new! It\'ll watch your\nweapons and catch one before\nit breaks.'),
    }),
}

LOAD_SYNC = '''
func cot_load() {
    int v0;
    v0 = 1;
    while (v0) {
        wait;
        LOAD_SYNC(&v0);
    }
    return 0;
}
'''


def build_town(town, scenes):
    rel = f'gedit/{town}/event.stb'
    out = os.path.join(MOD, 'data', 'gedit', town, 'event.stb.dcs')
    dcscript.decompile_file(os.path.join(GAME_DATA, *rel.split('/')), out, rel)
    with open(out, encoding='utf-8') as f:
        text = f.read()
    made = [make() for make in scenes]
    for sc in made:
        if f'program {sc.program} =' in text:
            raise SystemExit(f'{rel} already has program {sc.program}')
    programs = ''.join(f'program {sc.program} = {sc.name};\n' for sc in made)
    text = text.replace('main = main;\n', 'main = main;\n' + programs, 1)
    text = text.replace('// Edit it, then save it', '// Companions of Terra: the arrival cutscenes (' +
                        ', '.join(sc.name for sc in made) + ') added at the end by tools/make_scenes.py.\n'
                        '// Edit it, then save it', 1)
    text += HELPERS + LOAD_SYNC + '\n' + '\n'.join(sc.text() for sc in made)
    with open(out, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    return out


def write_lang():
    for lang in ('en_us', 'en_gb'):
        path = os.path.join(MOD, 'lang', lang + '.json')
        with open(path, encoding='utf-8') as f:
            table = json.load(f)
        for town, (_, lines) in TOWNS.items():
            for mes, line in lines.items():
                table[f'gedit.{town}.{town}.{mes}'] = line
        with open(path, 'w', encoding='utf-8', newline='\n') as f:
            json.dump(table, f, ensure_ascii=False, indent=4)
            f.write('\n')


def main():
    bad = 0
    for town, (scenes, _) in TOWNS.items():
        out = build_town(town, scenes)
        try:
            script = dcscript.read(dcscript.build(out))
            print(f'{out}: ok, {len(script.programs)} programs')
        except Exception as e:  # noqa: BLE001 - report every town
            print(f'{out}: {e}')
            bad += 1
    write_lang()
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
