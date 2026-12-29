# look.sh <dir> <track> <frames> [ENV…]: pictures of a computer-driven race at 1720x720
cd "${NFS5_HOME:?the work folder, see docs/NATIVE.md}"; d=$1; t=$2; f=$3; shift 3; mkdir -p test/$d/save; rm -f test/$d/*.bmp; cp -r save/. test/$d/save/; cp ${INI:-src/native/test/ini/wide.ini} test/$d/dx11z.ini
bash src/native/test/run.sh $d NFS5_ADDON=$NFS5_HOME/test-tracks NETTEST=quickrace NETTEST_AI=1 NETTEST_OPP=2 ${PROFILE:+NETTEST_PROFILE=$PROFILE} NFS5_ARGS="nointromovies=1" "NETTEST_PICK=zMergedList.Car=911 turbo (996);Track1.Track=$t" R_SHOT=$f R_QUIT=1 ALARM=${A:-70} "$@" >/dev/null
ls test/$d | grep -v save | tr '\n' ' '
