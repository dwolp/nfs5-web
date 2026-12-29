"""fix_ground.py <addon folder>: after fix_skies.py and fix_horizon.py. A converted track's two background colours: block 0 shows under the panorama
(from a road above a valley), so it is the panorama's lowest ground; block 1 is the rear mirror's sky and stays (fix_skies.py)."""
import sys, os, glob, struct, numpy as np
sys.path.insert(0, os.environ['NFS5_HOME'] + r'\track-tools\tools\track')
from ea_refpack import fsh_dir
import nfs5_sky_bin as S
GROUND = {'Empire': (70., 82., 95.), 'Dolphin': (80., 83., 102.)}      # thick haze: the water as it is drawn, not as in the texture
MIRROR = {'Empire': (121., 88., 56.)}            # its two were set by hand to the harbour's grey
for p in sorted(glob.glob(os.path.join(sys.argv[1], 'GameData', 'Track', 'Sky', '*.fsh'))):
    t = os.path.basename(p)[:-4]; raw = open(p, 'rb').read(); _, es = fsh_dir(raw); e = next(x for x in es if x['tag'] == 'horz')
    a = np.frombuffer(raw[e['off'] + 16:e['off'] + 16 + 262144], np.uint8).reshape(256, 256, 4).astype(float)
    if a[..., 3].max() == 0: continue
    g = np.concatenate((a[124:128], a[252:256]))[..., 2::-1].mean((0, 1))      # stored BGRA
    g = np.array(GROUND.get(t, g))
    pb = p[:-4] + '.bin'; d = bytearray(open(pb, 'rb').read())
    for i in range(4):
        struct.pack_into('<6f', d, S.OFF_DETAIL + i * S.DETAIL_SIZE + 8, *(list(g) * 2))
        if t in MIRROR: struct.pack_into('<6f', d, S.OFF_DETAIL + i * S.DETAIL_SIZE + 8 + 0x1C, *(MIRROR[t] * 2))
    open(pb, 'wb').write(d); print(t, g.round().astype(int), end='  ')
