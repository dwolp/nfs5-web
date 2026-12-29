"""The Hot Pursuit entry: FEData/Layouts of the add-on folder from the game's own pages.
python make_layouts.py <game folder> <add-on folder>"""
import os, re, sys
game, out = sys.argv[1:3]
src = os.path.join(game, 'FEData', 'Layouts'); dst = os.path.join(out, 'FEData', 'Layouts'); os.makedirs(dst, exist_ok=True)
def sections(name):
    t = open(os.path.join(src, name), encoding='latin1', newline='').read().replace('\r\n', '\n')
    return [s.split('\n', 1)[1].strip('\n') for s in re.split(r'(?m)^(?=\[section\.\d+\])', t) if s.strip()]
def write(name, secs):
    with open(os.path.join(dst, name), 'w', encoding='latin1', newline='') as f:
        f.write('\n'.join('[section.%d]\n%s\n' % (i, s) for i, s in enumerate(secs)).replace('\n', '\r\n'))
# the setup page: the quick race's without its two opponent boxes (the mode has two rivals of about the player's speed)
qr = sections('QuickRace.lay')
hp = [s for s in qr if 'accessor=OpponentCar.Car(SHORT)' not in s and 'accessor=Game.NumOpponents' not in s]
assert len(hp) == len(qr) - 2 and sum('stringID=15006' in s for s in hp) == 1
write('HotPursuit.lay', [s.replace('stringID=15006', 'stringID=30103') for s in hp])
# the Single Player page: one more button, between the tournaments and "back"
sp = sections('singleplayer.lay')
quick = next(s for s in sp if 'callback=SETTYPEQUICKRACE' in s)
new = quick
for a, b in (('pos=243,254', 'pos=243,326'), ('stringID=15704', 'stringID=30101'), ('destination=quickrace', 'destination=hotpursuit'),
             ('callback=SETTYPEQUICKRACE', 'callback=SETTYPEHOTPURSUIT'), ('helptext=1156', 'helptext=30102'), ('transon=LEFT', 'transon=RIGHT')):
    assert a in new, a
    new = new.replace(a, b)
sp.insert(sp.index(next(s for s in sp if 'callback=SETTYPEKNOCKOUT' in s)), new)
write('singleplayer.lay', sp)
print('HotPursuit.lay, singleplayer.lay ->', dst)
