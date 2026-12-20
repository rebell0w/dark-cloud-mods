"""id -> (item number in the game, name). From the port's itemdata.cpp; the ones it leaves open are set by hand from the menu texts."""
import re
from paths import GAME
FIX = dict(c01w00='Dagger (broken)', c01w05='Crysknife', c01w19='Almighty Pass', c01w28='Drain Seeker', c01w37='Cross Hinder', c01w42='Atlamillia Sword (event copy)', c04w00='Wooden Slingshot (broken)', c04w09='Divine Beast Title', c04w10='Angel Shooter', c04w11='Flamingo', c04w12='Matador', c04w13='Super Steve', c04w14='Angel Gear',
           c06w13='Plate Hammer', c06w14='Trial Hammer', c06w15='Inferno', c05w12='Pocklekul', c05w13='Thorn Armlet', c05w14='Secret Armlet', c10w00='Fighting Stick (broken)', c10w12='5 Foot Nail', c10w13='Cactus', c18w00='Machine Gun (broken)', c18w07='G Crusher', c18w10='Supernova', c18w11='Snail', c18w12='Swallow')
def names():
    s = open(GAME+'/Chronicle/port/src/game/itemdata.cpp', encoding='utf8').read(); t = {int(a): b.strip() for a, b in re.findall(r'id (\d+)\s+([^*]*?)\*/', s)}; out = {}
    for pre, first, n in (('c01w', 257, 43), ('c04w', 299, 15), ('c06w', 314, 16), ('c05w', 331, 15), ('c10w', 347, 14), ('c18w', 363, 13)):
        for i in range(n): k = f'{pre}{i:02d}'; out[k] = (first+i if k != 'c01w42' else 0, FIX.get(k) or re.sub(r'\[broken\d*\]', ' (broken)', t.get(first+i+1, '')))
    return out
NAMES = names()
