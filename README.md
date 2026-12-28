# tcal

A GTK 4 training calendar for `.fit` files. The spec is in [tcal.md](tcal.md).

## Build

```sh
sudo apt install g++ cmake ninja-build pkg-config libgtk-4-dev libshumate-dev \
                 libsoup-3.0-dev libsqlite3-dev libcairo2-dev
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
./build/tcal
```

## Install

For your user only, with a start menu entry and icon:

```sh
cmake --install build --prefix ~/.local
```

For all users, run `sudo cmake --install build` (installs to `/usr/local`).

## Use

```
tcal [--dir FOLDER] [--db FILE] [--offline]
```

- The folder defaults to the last one chosen with the folder button, else `~/Desktop/fits`.
  Subfolders are not scanned.
- New and changed files are imported at startup and with the refresh button.
- The database is `~/.local/share/tcal/tcal.db`. Deleting a `.fit` file keeps its
  summary there; only its map and charts in the Details tab become unavailable.
- Units are metric. Cadence is shown in spm for running, walking and hiking.

## Network

Map tiles come from openstreetmap.org, which therefore sees the areas you view.
Tiles for route images are cached in `~/.cache/tcal/tiles`. `--offline` stops the
route-image downloads (not the Details map); missing images are drawn on the next
online import. Keep to the
[tile usage policy](https://operations.osmfoundation.org/policies/tiles/).

## Demo data

```sh
./build/make_samples /tmp/tcal-demo
./build/tcal --dir /tmp/tcal-demo --db /tmp/tcal-demo.db
```
