# race.sh <dir> <track name as in the menu> [ENV=...]: a computer-driven quick race
cd "${NFS5_HOME:?the work folder, see docs/NATIVE.md}"; d=$1; t=$2; shift 2; mkdir -p test/$d/save; rm -rf test/$d/save; mkdir -p test/$d/save; cp -r save/. test/$d/save/; cp src/native/test/ini/race.ini test/$d/
bash src/native/test/run.sh $d NFS5_ADDON=$NFS5_HOME/test-tracks NETTEST=quickrace NETTEST_AI=1 NETTEST_OPP=4 NETTEST_PICK="Track1.Track=$t" CARLOG=5 PERFSTAT=1 NFS5_ARGS="nointromovies=1" "$@"
