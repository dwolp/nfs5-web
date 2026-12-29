# night colours (.ncl) for the High Stakes tracks, beside the stock ones: bash src/native/tracks/make_nights.sh
cd "${NFS5_HOME:?the work folder, see docs/NATIVE.md}"; export PYTHONIOENCODING=utf-8 PYTHONPATH=$NFS5_HOME/track-tools/tools/track NFS5_DATA=$NFS5_HOME/game
one(){ n=$1; d=$(echo $n | tr A-Z a-z); [ $n = Coastal ] && d=dolphin
  s=; [ -e "$NFS4_TRACKS/$n/trn.frd" ] || s=--synthetic
  ${PY:-python} src/native/tracks/night_one.py $n $s --crp $NFS5_HOME/test-tracks/GameData/Track/$d.crp --out $NFS5_HOME/night-build/Track --scratch $NFS5_HOME/night-build/scratch/$n > night-build/logs/$n.txt 2>&1
  echo "$n $s exit $?: $(tail -1 night-build/logs/$n.txt | cut -c1-200)"; }
export -f one
printf '%s\n' ${@:-Aquatica Atlantic Coastal Country Empire France GT1 GT2 GT3 Germany Hills Hometown Lostcany Park Redrock Rockypas Snowy Summit Uk} | xargs -P 5 -I{} bash -c 'one {}'
