# rivals.sh <dir> <track> [ENV…]: a plain race against four like cars; how the others keep up
cd "${NFS5_HOME:?the work folder, see docs/NATIVE.md}"; d=$1; t=$2; shift 2
bash src/native/test/race.sh $d x CARLOG=1 TIMESCALE=2 "NETTEST_PICK=zMergedList.Car=911 turbo (996);OpponentCar.Car=similar;Track1.Track=$t" ALARM=75 "$@" >/dev/null
