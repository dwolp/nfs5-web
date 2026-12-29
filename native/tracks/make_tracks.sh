# track-build/all (converted tracks) -> a folder the game reads over game\: bash src/native/tracks/make_tracks.sh <out folder>
set -e
cd "${NFS5_HOME:?the work folder, see docs/NATIVE.md}"; out=$1; [ -e "$out" ] && { echo "$out exists already"; exit 1; }
cp -r track-build/all "$out"
mv "$out/FEData/Data/nfs5ext.trk" "$out/FEData/Data/nfs5.trk"          # the game's own names for the two lists
mv "$out/GameData/Sounds/trackext.viv" "$out/GameData/Sounds/track.viv"
w=$(cygpath -m "$PWD/$out"); export PYTHONIOENCODING=utf-8; cd track-tools
${PY:-python} tools/track/nfs5_texanim.py --all --install "$w"
${PY:-python} tools/track/install_ai_data.py --install "$w"
cd ..; find "$out" -name '*.pre_ai' -delete                             # backups of our own fresh files
find "$out" -type f | wc -l; du -sh "$out"
