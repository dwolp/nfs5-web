"""fix_horizon.py <addon folder> [show]: the panorama behind a converted track reaches down into the valley. High Stakes ends it a little under
the eye; from a road above a valley the flat background showed there, on some tracks under a band of smeared last rows. The smear goes, the ring's
bottom goes down to LOW (400 m away), and the picture's lower rows carry its ground on: mirrored, then fading into the mean ground colour.
Run once on fresh files (a ring that reaches LOW already is left alone)."""
import sys, os, glob, struct, numpy as np
sys.path.insert(0, os.environ['NFS5_HOME'] + r'\track-tools\tools\track')
from ea_refpack import fsh_dir
import nfs5_sky_bin as S
LOW = -77.0
D = os.path.join(sys.argv[1], 'GameData', 'Track', 'Sky'); show = len(sys.argv) > 2
for p in sorted(glob.glob(D + r'\*.fsh')):
    t = os.path.basename(p)[:-4]; raw = bytearray(open(p, 'rb').read()); _, es = fsh_dir(bytes(raw))
    e = next(x for x in es if x['tag'] == 'horz'); assert e['fmt'] == 'ARGB8888' and (e['w'], e['h']) == (256, 256)
    o = e['off'] + 16; img = np.frombuffer(bytes(raw[o:o + 262144]), np.uint8).reshape(256, 256, 4).astype(float)
    pb = p[:-4] + '.bin'; d = bytearray(open(pb, 'rb').read()); s = S.SkyBin(bytes(d))
    if img[..., 3].max() == 0: print('%-9s no panorama' % t); continue
    if s.horizon_bottom <= LOW: print('%-9s reaches down already' % t); continue
    H = s.horizon_top; H2 = H + s.horizon_bottom - LOW; keep = int(round(128 * H / H2)); out = np.zeros_like(img); smear = []
    for b in range(2):
        a = img[b * 128:(b + 1) * 128]; n = 128
        while n > 64 and np.abs(a[n - 1, :, :3] - a[n - 2, :, :3]).mean() < 1.5: n -= 1        # rows that repeat the one above
        if n < 128: n -= 2                                                                     # the repeated row itself: noise from the edge
        smear.append(128 - n)
        # the picture in its new height: rows averaged, colours weighted by their cover
        r = np.zeros((128, 256, 4)); al = a[..., 3:] / 255.0
        good = keep * n // 128
        for y in range(good):
            y0, y1 = y * 128.0 / keep, (y + 1) * 128.0 / keep; w = np.clip(np.minimum(np.arange(128) + 1, y1) - np.maximum(np.arange(128), y0), 0, 1)[:, None, None]
            c = (w * al).sum(0); r[y, :, :3] = (w * al * a[..., :3]).sum(0) / np.maximum(c, 1e-6); r[y, :, 3:] = np.where(c / w.sum() >= 0.5, 255, 0)
        ground = r[good - 14:good, :, :3].mean((0, 1))
        for k in range(128 - good):
            f = min(1.0, k / max(1.0, 0.6 * (128 - good))); src = r[max(good - 1 - k, good - 30), :, :3]
            r[good + k, :, :3] = src * (1 - f) + ground * f; r[good + k, :, 3] = 255
        out[b * 128:(b + 1) * 128] = r
    print('%-9s bottom %.0f -> %.0f, height %.0f -> %.0f, smeared rows %s' % (t, s.horizon_bottom, LOW, H, H2, smear))
    if show: continue
    raw[o:o + 262144] = np.clip(np.round(out), 0, 255).astype(np.uint8).tobytes(); struct.pack_into('<2f', d, 0x14, LOW, H2)
    open(p, 'wb').write(raw); open(pb, 'wb').write(d)
