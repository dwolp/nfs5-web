# Need for Speed: Porsche Unleashed, native for Windows

This branch (`native-win`) is a fork of [12dm1/nfs5-web](https://github.com/12dm1/nfs5-web). It builds the same
recompiled game as a normal Windows program: one exe with its own window, Direct3D 11, sound, keyboard and Xbox
controller. No browser and no server.

To play in the browser instead, or online, go to the original project. Its README, with the full feature list, is also
[here](docs/README-nfs5-web.md).

Almost everything the game does beyond the original comes from nfs5-web. What this branch adds is the Windows program
around it, and Direct3D versions of effects that the browser version draws with WebGPU.

**You need your own copy of the game.** Nothing from the game is in this repository, and there is no finished download.

## What works

- Any resolution up to ultrawide, full screen or in a window, at the display's refresh rate.
- Reflections in paint and glass, headlight beams, real car shadows, wet roads, bloom, spinning rims and speed blur.
- A choice of weather (normal, dry, rain, random) and time of day (day, night) on the location pages.
- With your own copy of *Need for Speed: High Stakes*: its 19 tracks, by day and by night.
- Hot Pursuit. The police here are tuned to keep up with a fast player.
- Menus with the arrow keys, Enter and Esc.
- `settings.ini`, written at the first start, turns the effects on and off.

## Not there, or not tested

- No online play, accounts or cloud saves, no Le Mans or Nürburgring, no 10 min race, no fireworks.
- The pursuit radio is off: its phrase table isn't in the public sources.
- Not tested: a real Xbox controller, a whole Evolution career, the films between the eras.
- Written and tested on one PC (Windows 11, NVIDIA RTX 4070).

## Build

You need Windows, Git Bash, Python 3, the English game with the official v3.5 update, and
[llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) (the `ucrt-x86_64` package for Windows).

Use a work folder without spaces in its path. The scripts expect this layout:

```
work/
  src/            this repository
    deps/         llvm-mingw unpacked here: deps/llvm-mingw-<date>-ucrt-x86_64
  game/           a copy of your game folder (it is only read)
```

```sh
cd work/src
pip install -r requirements.txt
./gen.sh "/path/to/nfspu_v35.zip"       # or the v3.5 Porsche.exe; writes gen/ and out/PORSCHE.EXE
JOBS=8 APP="../Porsche Unleashed.exe" ICON="../game/NFS5.ico" ./link_native.sh
mkdir -p ../engine && cp out/PORSCHE.EXE ../engine/
```

Then start `Porsche Unleashed.exe`. To move the game, take the exe with `engine`, `game`, `extras` (if you made it),
`save` and `settings.ini`. `gen/`, `out/` and `engine/` are made from the game: don't publish them.

## High Stakes tracks, Hot Pursuit, weather and time of day

These need an `extras` folder beside the exe, made from your own games. The scripts are in `native/tracks/`. They were
written for one PC and are kept here as they were used, with the paths made settable. Expect to read them as you go.

1. Clone [nfs5-track-tools](https://github.com/12dm1/nfs5-track-tools) into `work/track-tools`, set its
   `nfs5tools.ini`, and apply `native/tracks/nfs5-track-tools.patch` (made against 0de7a1f). It gives Dolphin Cove's
   lighthouse a see-through beam.
2. `pip install numpy pillow`, then `export NFS5_HOME=C:/work` (forward slashes) and
   `export NFS4_TRACKS=<High Stakes>/Data/Tracks`.
3. In this order, from the work folder:

| Script | What it makes |
|---|---|
| `convert_all.py` | the 19 tracks, in `track-build/all` |
| `make_tracks.sh test-tracks` | a folder the game can read, `test-tracks` |
| `make_layouts.py game test-tracks` | the Hot Pursuit menu pages |
| `make_records.py test-tracks/FEData/Data/nfs5.trk` | lap records for the new tracks |
| `fix_skies.py`, `fix_horizon.py`, `fix_ground.py` | sky and horizon colours; `fix_skies.py` first needs measurements from `native/test/sky19.sh k_ <frames> SKYAVG=<frames>` |
| `src/tools/weather_layouts.py --game game --out test-tracks` | the weather and time of day boxes |
| `src/tools/stock_night.py`, `make_nights.sh` | night colours (`.ncl`) for the original and the converted tracks |
| `src/tools/day_colours.py`, `day_sky.py --clear`, `day_textures.py --clear` | Monte Carlo by day |

4. Put the `.ncl` files, the day skies and the files of `src/tools/night_look` in the matching folders under
   `test-tracks/GameData/Track`, and copy `test-tracks` to `extras`.

## Tests

`native/test/` drives the game without hands: `look.sh` takes pictures of a race, `hp.sh` runs a police chase, `laps.sh`
drives laps on all converted tracks, `menu.sh` clicks through the menus, `fps.sh` measures the frame rate. They need
`NFS5_HOME` and the `test-tracks` folder.

## License

The code is MIT, like nfs5-web ([LICENSE](LICENSE)). `native/tracks/` works with and patches nfs5-track-tools, so that folder is under
GPL-3.0, like those tools ([native/tracks/LICENSE](native/tracks/LICENSE)). The game is Electronic Arts' and is not
part of this repository. Not affiliated with or endorsed by Electronic Arts.

Built with the help of Claude Code.
