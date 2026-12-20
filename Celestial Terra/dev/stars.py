"""stars.py: the constellations (figures from the world of Dark Cloud) as unit vectors for celestial_stars.glsl."""
import math
from pathlib import Path
# name: (longitude, latitude, size in degrees, turn, [(x, y, brightness)])
F = {
 'the Chronicle Sword': (20, 35, 17, 25, [(0,1,1.0),(0,.62,.55),(0,.28,.6),(0,-.1,.75),(-.3,-.22,.7),(.3,-.22,.7),(0,-.38,.5),(0,-.62,.85)]),
 'the Atlamillia': (95, 48, 12, 0, [(0,.8,.9),(.62,.35,.6),(.62,-.35,.6),(0,-.8,.75),(-.62,-.35,.6),(-.62,.35,.6),(0,0,1.15)]),
 'the Cat': (150, 22, 16, -8, [(-.75,.62,.7),(-.55,.2,.5),(-.95,.25,.6),(-.35,.02,.45),(.15,-.02,.5),(.55,-.08,.65),(.8,.3,.55),(1.0,.62,.8),(.5,-.6,.6),(-.35,-.58,.6)]),
 'the Hammer': (205, 40, 15, 35, [(-.5,.8,.8),(.5,.8,.85),(.5,.42,.6),(-.5,.42,.6),(0,.4,.5),(0,-.1,.55),(0,-.8,.9)]),
 'the Lamp': (255, 28, 15, 5, [(-1,.3,.85),(-.6,.0,.55),(-.2,-.3,.6),(.4,-.3,.6),(.6,.05,.55),(.95,.35,.6),(.1,.25,.7),(.1,.7,1.0)]),
 'the Windmill': (310, 52, 13, 18, [(0,0,1.0),(.6,.6,.7),(-.6,.6,.65),(.6,-.6,.65),(-.6,-.6,.7),(0,-1.0,.6)]),
 'the Divine Beast': (75, 5, 22, 0, [(-1,.15,.75),(-.72,.3,.5),(-.4,.1,.6),(0,.2,.9),(.3,.62,.6),(.65,.85,.7),(.1,-.35,.55),(.45,.0,.6),(.8,-.2,.55),(1.05,-.05,.8)]),
 'the Fishing Rod': (345, 8, 16, -30, [(-.8,-.7,.7),(-.4,-.25,.55),(0,.2,.6),(.45,.6,.85),(.5,.1,.45),(.5,-.5,.95)]),
 'the Moon Boat': (180, 68, 12, 0, [(-.9,.3,.8),(-.5,-.15,.6),(0,-.3,.7),(.5,-.15,.6),(.9,.3,.8),(0,.75,1.0)]),
}
out = []
for lon, lat, size, turn, stars in F.values():
    a, b, t = (math.radians(v) for v in (lon, lat, turn))
    c = (math.cos(b)*math.sin(a), math.sin(b), math.cos(b)*math.cos(a)); r = (math.cos(a), 0, -math.sin(a))
    u = (-math.sin(b)*math.sin(a), math.cos(b), -math.sin(b)*math.cos(a)); k = math.tan(math.radians(size/2))
    for x, y, m in stars:
        x, y = k*(x*math.cos(t)-y*math.sin(t)), k*(x*math.sin(t)+y*math.cos(t))
        v = [c[i]+x*r[i]+y*u[i] for i in range(3)]; n = math.sqrt(sum(q*q for q in v)); out.append([q/n for q in v]+[m])
text = '// Celestial Terra mod: the constellations, by their stars (star space; w: brightness). Made by dev/stars.py:\n// ' + ', '.join(F).replace(', the Div', ',\n// the Div') + '.\n'
text += f'const vec4 kFigures[{len(out)}] = vec4[](\n' + ',\n'.join('    vec4(%.5f, %.5f, %.5f, %.2f)' % tuple(v) for v in out) + ');\n'
Path(__file__).parents[1].joinpath('source/tools/kazarov/src/cpp/gfx/shaders/celestial_stars.glsl').write_text(text, newline='\n')
print(len(out))
