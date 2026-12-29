"""fix_skies.py <addon folder> <folder with k_<name>/log.txt> [show]: the background behind a converted track's sky (what the rear mirror
and any gap in the scenery show) in the colour of the sky itself. The converter takes High Stakes' sun strip for it: bright orange on
Dolphin Cove, under a violet sky. The sky as drawn is measured by the game (SKYAVG=<frames>, test/sky19.sh): the median near the horizon."""
import sys, os, struct, re, statistics as st
sys.path.insert(0, os.environ['NFS5_HOME'] + r'\track-tools\tools\track')
import nfs5_sky_bin as S
N = {'aquatica': 'Aquatica', 'Atlantica': 'Atlantic', 'CountryWoods': 'Country', 'Dolphin': 'Dolphin', 'Empire': 'Empire', 'RouteAdonf': 'France',
     'Landstrasse': 'Germany', 'Raceway': 'Gt1', 'Raceway2': 'Gt2', 'Raceway3': 'Gt3', 'Celtic': 'Hills', 'Hometown': 'Hometown', 'LostCanyons': 'Lostcany',
     'Kindiak': 'Park', 'Redrock': 'Redrock', 'RockyPass': 'Rockypas', 'Snowy': 'Snowy', 'Summit': 'Summit', 'Durham': 'Uk'}
# Empire City: the background also shows as a strip of harbour water below the skyline, where the sky's orange looks like sand
HAND = {'Empire': (62., 64., 70.)}
root, logs = sys.argv[1:3]
for n, f in N.items():
    t = open(os.path.join(logs, 'k_' + n, 'log.txt'), encoding='latin1').read()
    v = [tuple(map(int, m)) for m in re.findall(r'\[skyavg\] frame \d+ band [23]: (\d+) (\d+) (\d+)', t)]
    if not re.search(r"picks: Track1.Track row \d+/", t): print(f, 'another track was driven: skipped'); continue
    if not v: print(f, 'not measured'); continue
    col = [float(st.median(x[i] for x in v)) for i in range(3)]
    col = list(HAND.get(f, col))
    p = os.path.join(root, 'GameData', 'Track', 'Sky', f + '.bin'); d = bytearray(open(p, 'rb').read()); b = S.SkyBin(bytes(d)).detail[0].blocks
    print('%-9s was %s / %s follow fog %d %d -> %s   %s' % (f, *(tuple(int(q) for q in k['colour_a']) for k in b), b[0]['follow_fog'], b[1]['follow_fog'], tuple(map(int, col)),
          re.findall(r"picks: Track1.Track (row \d+)/\d+ '([^']*)", t)))
    if len(sys.argv) > 3: continue
    for i in range(4):
        for k in range(2):
            struct.pack_into('<6f', d, S.OFF_DETAIL + i * S.DETAIL_SIZE + 8 + k * 0x1C, *(col * 2))
    open(p, 'wb').write(d)
