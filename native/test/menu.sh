# menu.sh <dir> <clicks> <frames> [ENV]: pictures of the menus (clicks frame:x:y in 640x480)
cd "${NFS5_HOME:?the work folder, see docs/NATIVE.md}"; d=$1; c=$2; f=$3; shift 3; rm -rf test/$d/save test/$d/*.bmp; mkdir -p test/$d/save; cp -r save/. test/$d/save/; cp src/native/test/ini/wide.ini test/$d/
bash src/native/test/run.sh $d NFS5_ADDON=$NFS5_HOME/test-tracks NFS5_ARGS="nointromovies=1" R_CLICK=$c R_SHOT=$f R_QUIT=1 ALARM=${A:-45} "$@" >/dev/null
