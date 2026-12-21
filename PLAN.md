# Capman → C + SDL3 port: plan

## Decisions

| Topic | Decision |
|---|---|
| Fidelity | As close to the original as the decompiled code allows: logic, constants, timing, AI. Rewritten as clean C, not pasted decompiler output. |
| Multiplayer | Original DirectPlay networking dropped. Replaced by an authoritative **server–client** architecture: headless `capman-server` plus the game as a client. Single-player runs an **embedded server** on a thread, connected over loopback, so there is one code path. Max 4 players per match, up to 2 local players per client. Transport: ENet (UDP). Inputs go up; snapshots and events come down; local-player prediction and interpolation of remote entities. Connect by `host:port`, optional LAN discovery, joining a running match allowed. |
| Level editor | Capedit is not ported. |
| Levels | New readable text format (UTF-8 tile grid plus header, see `docs/formats.md`). **Fixed maximum size for 16:9: 53×28 tiles of 24 px.** Smaller levels are drawn centred; no scrolling camera. All original levels (21×24) are converted, and a couple of new wide test levels are added. |
| Layout | **1280×720 design canvas** (16:9). HUD is a 48 px top strip with 4 compact player boxes; the playfield below is 1272×672 max. Note: the original showed a 640×480 window onto a 504×576 level and **scrolled** to follow the player. The port shows the whole level instead, so tiles look smaller relative to the screen than in the original. The canvas size is one constant if this needs tuning. |
| Rendering | Native window resolution. Game draws in design coordinates; a final present step scales. Planned filters: **sharp-bilinear** (default candidate), integer nearest, bilinear, one pixel-art upscaler (Scale2x / MMPX / xBRZ, applied to sprites at load time). Optional CRT/shader filters later. At 1080p the scale is 1.5×, at 1440p 2×, at 4K 3×. The default is picked after a side-by-side comparison of real scenes. |
| Audio | SDL3_mixer: S3M music through libxmp, plus WAV sound effects. |
| Assets | Treated as abandonware and committed to the repo, **converted once to open formats** (PNG, WAV, S3M, text levels) in `assets/`. The original `capman/` folder is gitignored and only used as the conversion source and reference. |
| Settings | Own format (simple `key = value` text file in the user's config dir). |
| Platform / build | Linux, CMake, C11, `-Wall -Wextra`. |
| Git | Work on `master`. |
| Order | Single-player on the embedded server first, then the headless server and multiplayer. |

## What we start from

The original is a binary-only Win32 game (Capman v1.01, 1999, Jani Immonen):

- `Capman.exe`: MSVC C++, DirectDraw 4 at 640×480 (8/16-bit), DirectInput, DirectPlay 4.
- `midas11.dll`: MIDAS Digital Audio System.
- Data: `graphs.dat` (named-resource archive), `palette.dat` (BMP palette), `sounds/**/*.dat` (raw PCM), `music/*.dat` (S3M), `levels/*.lev` (612 B tile grids), `settings.dat`.
- `help/`: HTML manual, used as the gameplay spec.

## Phases

### 0. Setup ✅
Ghidra headless project in `ghidra/` (gitignored, so it doesn't disturb the GUI). Full decompilation exported to `re/capman_decomp.c` (gitignored, regenerate with `ExportDecompiled.java`). Reference runs under wine still to do.

### 1. Data formats and conversion ✅
Formats in `docs/formats.md`. `tools/convert_assets.py capman assets` produces `assets/` (PNG, WAV, S3M, text levels). `settings.dat` is not needed, since the port has its own settings format.

### 2. Program structure
Main loop, tick rate, state machine, RNG, classes and data structures, gameplay constants. Notes go in `docs/re-notes.md`.

### 3. Platform layer (client)
SDL3 window and renderer, present step with the scaling filters, input (rebindable keys, gamepad optional), SDL3_mixer audio, timing, file paths.

### 4. Simulation library (`capman_sim`)
Pure C game logic, deterministic fixed tick, no SDL video or audio: level, player, bugs, weapons, pickups, explosions, scoring, game modes (single, Deathmatch, Eatmatch).

### 5. Embedded server and protocol
Server loop over `capman_sim`, versioned binary protocol, loopback transport. Single-player fully playable at this point: menus, HUD, options, best scores, credits, pause, hotkeys.

### 6. Headless server and network multiplayer
`capman-server` binary, ENet transport, lobby, join-in-progress, prediction and interpolation, 2 local players per client.

### 7. Wide levels and polish
New wide test levels, the scaling comparison and choice of default, settings UI.

### 8. Verification
Side-by-side comparison with the original under wine; play all levels; ASan/UBSan builds.

## Layout
```
CMakeLists.txt
src/sim/       game logic library (no SDL)
src/net/       protocol, transports (loopback, ENet)
src/server/    server loop + headless main
src/client/    SDL3 client: video, audio, input, menus, HUD, rendering
tools/         asset converters and dumpers
assets/        converted game data
docs/          formats.md, re-notes.md
```
