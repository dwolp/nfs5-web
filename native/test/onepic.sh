cd "${NFS5_HOME:?the work folder, see docs/NATIVE.md}"; t=$1; n=${t%%|*}; d=$p$n
EXE=${EXE:-src/out/nfs5_native.exe} A=${ALARMS:-66} bash src/native/test/look.sh $d "$(echo ${t##*|} | tr _ ' ')" ${F:-2500,3100} $E >/dev/null
echo "$n: $(grep -a '\[tod\] Track1' test/$d/log.txt | tail -1 | cut -c1-60) faults $(grep -ac FAULT test/$d/log.txt) $(grep -a 'do not fit' test/$d/log.txt | cut -c1-80 | tail -1)"
