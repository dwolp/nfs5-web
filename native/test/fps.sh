# fps.sh <exe> <dir> [ENV…]: frame rate of a six-car race on Hometown in a small window (the processor's limit)
cd "${NFS5_HOME:?the work folder, see docs/NATIVE.md}"; export EXE=$1; d=$2; shift 2
INI=src/native/test/ini/full_free.ini A=${A:-52} bash src/native/test/look.sh $d "${TRK:-hometown}" 99999 PERFSTAT=1 NETTEST_OPP=5 "$@" >/dev/null; echo "$EXE $(grep -a 'perf interp' test/$d/log.txt | grep -o '[0-9.]* fps' | tr '\n' ' ')"
