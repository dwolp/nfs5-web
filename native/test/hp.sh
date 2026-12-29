# hp.sh <dir> <shown track name part> <frames> [ENV…]: one police chase, with a summary and a picture sheet
cd "${NFS5_HOME:?the work folder, see docs/NATIVE.md}"; d=$1; t=$2; f=$3; shift 3
bash src/native/test/race.sh $d x NETTEST_HP=1 "NETTEST_PICK=Track1.Track=$t" CARLOG=5 R_SHOT=$f ALARM=85 "$@"
echo "== $d"; grep 'picks\|FAULT\|fault' test/$d/log.txt | cut -c1-150; grep '\[pur\]' test/$d/log.txt | sed 1,28d | cut -c1-190 | head -${LINES_:-14}; grep '\[cars\] t=' test/$d/log.txt | tail -1 | cut -c1-260; grep -A8 'MEMORY FAULT:\|HOST FAULT:' test/$d/log.txt | tail -8
