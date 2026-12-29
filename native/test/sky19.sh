# sky19.sh <prefix> <frames> [ENV…]: all converted tracks, four at a time
cd "${NFS5_HOME:?the work folder, see docs/NATIVE.md}"; pre=$1; fr=$2; shift 2; i=0
for t in Aquatica "Atlantica" "Country Woods" "Dolphin" "Empire" "Route Adonf" "Landstrasse" "Raceway" "Raceway 2" "Raceway 3" "Celtic" "Hometown" "Lost Canyons" "Kindiak" "Redrock" "Rocky Pass" "Snowy" "Summit" "Durham"; do
  n=$(echo $t | tr -d ' '); A=${A:-55} bash src/native/test/look.sh $pre$n "${t,,}" $fr "$@" >/dev/null & i=$((i+1)); [ $((i%4)) = 0 ] && wait
done; wait
