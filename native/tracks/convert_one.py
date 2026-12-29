"""convert_one.py <High Stakes folder> <out>: one track again (after a change in the converter)"""
import sys, os
TT = os.environ['NFS5_HOME'] + r'\track-tools'
sys.path.insert(0, os.path.join(TT, 'tools', 'track')); os.chdir(TT)
import convert_track as ct
if __name__ == '__main__':
    out = os.path.abspath(sys.argv[2]); os.makedirs(out, exist_ok=True)
    b, reg = ct.make_ambient_builder(); ct.convert_one(sys.argv[1], out, ambient_builder=b)
