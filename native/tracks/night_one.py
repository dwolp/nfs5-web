"""src/tools/night_colours.py with the public track tools: their convert() has no night switch (it never glues lamps on)"""
import os, sys
sys.path[:0] = [os.path.join(os.path.dirname(os.path.abspath(__file__)), 'shim'), os.environ['NFS5_HOME'] + r'\track-tools\tools\track', os.environ['NFS5_HOME'] + r'\src\tools']
os.chdir(os.environ['NFS5_HOME'] + r'\track-tools')
import nfs4_geometry as g
real = g.convert
g.convert = lambda *a, night=False, **k: real(*a, **k)
import night_colours
sys.exit(night_colours.main())
