# allpics.sh <prefix> "<name|pick>..." [ENV]: two pictures a track, four at a time
cd "${NFS5_HOME:?the work folder, see docs/NATIVE.md}"; export p=$1; l=$2; shift 2; export E="$*"
echo "$l" | tr ' ' '\n' | xargs -d '\n' -P 4 -I{} bash src/native/test/onepic.sh '{}'
