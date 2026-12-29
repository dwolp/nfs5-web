#!/usr/bin/env python3
"""WEATHER1 (native): a box "weather" (Race.Weather, runtime/pu_daytime.c) on the location pages of the quick race, the hot pursuit,
the quick knockout and the knockout, the direction's own box mirrored.  Reads the stock layouts, writes into the add-on folder:
    python tools/weather_layouts.py --game <game folder> --out <add-on folder>"""
import argparse, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from parts_layouts import read_lay, get, put
from lobby_layouts import replace, find, add
BOX = {'pos': '377,71', 'stemleftheight': '17', 'stemrightheight': '', 'transon': 'RIGHT', 'glintybox': '1',
       'accessor': 'Race.Weather', 'stringID': '30132', 'helptext': '30133'}
KO = {'pos': '479,119', 'stemleftheight': '26', 'width': '152'}      # the knockout has three boxes on the right already
ap = argparse.ArgumentParser(); ap.add_argument('--game', required=True); ap.add_argument('--out', required=True); a = ap.parse_args()
for name in ('location.lay', 'locationQK.lay', 'locationsetup.lay'):
    secs = read_lay(os.path.join(a.game, 'FEData/Layouts', name)); ko = name == 'locationsetup.lay'
    d = find(secs, 'accessor', 'Knockout.Direction(SHORT)' if ko else 'Track1.Direction(SHORT)')
    box = list(d)
    for k, v in {**BOX, **(KO if ko else {})}.items(): put(box, k, v)
    add(secs, box, find(secs, 'accessor', 'Knockout.Laps') if ko else d)
    replace(os.path.join(a.out, 'FEData/Layouts', name), secs); print(name)
