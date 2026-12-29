"""The lamps of a High Stakes track: [track glows] of its trn.ini, glow<n>=[a,r,g,b], blink, .., .., size; a light's type is FFFF000n.
(night_colours.py wants this module; the public track tools do not have it.)"""
import os, re
def glow_ini(src):
    names = {f.lower(): f for f in os.listdir(src)}
    return os.path.join(src, names.get('trn.ini') or names.get('tr.ini') or 'trn.ini')
def track_glows(ini):
    out, on = {}, False
    for line in open(ini, encoding='latin1'):
        s = line.strip()
        if s.startswith('['): on = s.lower() == '[track glows]'
        m = re.match(r'glow(\d+)\s*=\s*\[(\d+),(\d+),(\d+),(\d+)\]\s*,\s*(\d+)\s*,[^,]*,[^,]*,\s*([\d.]+)', s) if on else None
        if m: out[int(m[1])] = tuple(int(m[k]) for k in range(2, 7)) + (float(m[7]),)
    return out
def light_glow(glows, s): return glows.get(s & 0xFFFF) if s >> 16 == 0xFFFF else None
