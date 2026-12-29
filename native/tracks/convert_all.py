"""Convert all High Stakes tracks side by side (one process per track), then the two shared steps once."""
import sys, os, json, time
from multiprocessing import Pool
TT = os.environ['NFS5_HOME'] + r'\track-tools'
sys.path.insert(0, os.path.join(TT, 'tools', 'track'))
os.chdir(TT)
import convert_track as ct
OUT = os.environ['NFS5_HOME'] + r'\track-build\all'
def one(name):
    t = time.time()
    b, reg = ct.make_ambient_builder()
    before = dict(reg.map)
    log = os.path.join(os.environ['NFS5_HOME'] + r'\track-build\logs', name + '.txt')
    out = sys.stdout
    sys.stdout = open(log, 'w', encoding='utf-8')
    try:
        s = ct.convert_one(name, OUT, ambient_builder=b)
        return name, s, reg.map == before, time.time() - t, None
    except BaseException as e:
        import traceback
        return name, None, reg.map == before, time.time() - t, traceback.format_exc()
    finally:
        sys.stdout.close(); sys.stdout = out
if __name__ == '__main__':
    os.makedirs(os.environ['NFS5_HOME'] + r'\track-build\logs', exist_ok=True); os.makedirs(OUT, exist_ok=True)
    names = sorted(d for d in os.listdir(ct.HS) if os.path.exists(os.path.join(ct.HS, d, 'tr.frd')))
    names_big = sorted(names, key=lambda n: -os.path.getsize(os.path.join(ct.HS, n, 'tr.frd')))
    res = {}
    with Pool(8) as p:
        for name, s, same, dt, err in p.imap_unordered(one, names_big, chunksize=1):
            print('%-9s %5.0fs bank numbers unchanged=%s %s' % (name, dt, same, err or 'ok'), flush=True)
            res[name] = s
    stats = [res[n] for n in names]
    if not all(stats): sys.exit('some tracks failed')
    print('sound banks', ct.write_sound_archive(stats, OUT))
    for r in ct.register(stats, OUT): print(r)
    print('DONE')
