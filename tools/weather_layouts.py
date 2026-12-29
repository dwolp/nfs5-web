#!/usr/bin/env python3
"""WEATHER1 (native): the boxes "weather" and "time of day" (Race.Weather, Track1.TimeOfDay: runtime/pu_daytime.c) on the location pages of the quick race, the hot pursuit,
the quick knockout and the knockout, the direction's own box mirrored.  Reads the stock layouts, writes into the add-on folder:
    python tools/weather_layouts.py --game <game folder> --out <add-on folder>"""
import argparse, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from parts_layouts import read_lay, get, put
from lobby_layouts import replace, find, add
BOX = {'pos': '377,71', 'stemleftheight': '17', 'stemrightheight': '', 'transon': 'RIGHT', 'glintybox': '1',
       'accessor': 'Race.Weather', 'stringID': '30132', 'helptext': '30133'}
KO = {'pos': '479,119', 'stemleftheight': '26', 'width': '152'}      # the knockout has three boxes on the right already
TOD = {'pos': '428,95', 'stemleftheight': '13', 'accessor': 'Track1.TimeOfDay', 'stringID': '30124', 'helptext': '30125'}
KO_TOD = {'pos': '479,143', 'stemleftheight': '50', 'width': '152', 'accessor': 'Knockout.TimeOfDay'}
ap = argparse.ArgumentParser(); ap.add_argument('--game', required=True); ap.add_argument('--out', required=True); a = ap.parse_args()
for name in ('location.lay', 'locationQK.lay', 'locationsetup.lay'):
    secs = read_lay(os.path.join(a.game, 'FEData/Layouts', name)); ko = name == 'locationsetup.lay'
    d = find(secs, 'accessor', 'Knockout.Direction(SHORT)' if ko else 'Track1.Direction(SHORT)')
    box = list(d)
    for k, v in {**BOX, **(KO if ko else {})}.items(): put(box, k, v)
    add(secs, box, find(secs, 'accessor', 'Knockout.Laps') if ko else d)
    tod = list(box)
    for k, v in {**TOD, **(KO_TOD if ko else {})}.items(): put(tod, k, v)
    add(secs, tod, box if ko else find(secs, 'accessor', 'Track1.Traffic'))
    replace(os.path.join(a.out, 'FEData/Layouts', name), secs); print(name)
