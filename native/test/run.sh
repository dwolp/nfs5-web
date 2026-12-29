# run.sh <dir> [ENV=...]: the game silent in test/<dir> of the work folder, its output in log.txt there
d=$1; shift; cd "${NFS5_HOME:?the work folder, see docs/NATIVE.md}"; T="$NFS5_HOME/test/$d"; mkdir -p "$T"
env NFS5_NOPAD=1 NFS5_SAVEDIR="$T/save" DX11Z_INI="$T/dx11z.ini" DX11Z_OUT="$T" NFS5_NOAUDIO=1 "$@" timeout 90 "${EXE:-src/out/nfs5_native.exe}" src/out/PORSCHE.EXE "$NFS5_HOME/game/" > "$T/log.txt" 2>&1; echo "$d exit $?"
