# Capman

A port of **Capman 1.01** (Jani Immonen, 1999), a freeware Windows maze game, to C11 and SDL3. It runs on
Linux and Windows. Gameplay, timing and AI follow the original as closely as its decompiled code allows.
The front end is redrawn for a 16:9 window, and networking is new: an authoritative server
replaces DirectPlay.

The original's graphics, sounds, music and levels are included, converted to PNG, WAV, S3M and text levels
in `assets/`, so a checkout is all you need to play.

## Building

You need:

- CMake 3.20 or newer, a C11 compiler and pkg-config
- SDL3 3.4 or newer and SDL3_mixer 3.2 or newer (with libxmp for the S3M music)
- ENet 1.3 or newer, for network play

On Arch Linux:

```bash
sudo pacman -S --needed base-devel cmake pkgconf sdl3 sdl3_mixer enet
```

Then build:

```bash
cmake -S . -B build
cmake --build build --parallel
```

This builds `build/capman` (the game) and `build/capman-server` (the headless server). Two build options:

- `-DCAPMAN_REQUIRE_ENET=OFF` builds without network play when ENet is missing, instead of failing.
- `-DCAPMAN_SANITIZE=ON` builds with AddressSanitizer and UndefinedBehaviorSanitizer.

To install, run `cmake --install build`, which puts the binaries in `bin/` and the assets in `share/capman/assets`.

### Windows

`tools/package-windows.sh` builds a Windows package, `dist/capman-win64.zip`, holding `capman.exe`,
`capman-server.exe`, the assets and the DLLs. It works in two places:

- **In an MSYS2 UCRT64 or MINGW64 shell:** it builds natively. Install the `gcc`, `cmake`, `pkgconf`, `sdl3`,
  `sdl3-mixer` and `enet` packages for that environment first.
- **On Linux:** it cross-compiles with mingw-w64. SDL3, SDL3_mixer and ENet must be installed for
  mingw-w64. `MINGW_PREFIX` says where they are; the default is `/usr/x86_64-w64-mingw32`.

The script passes `-DCAPMAN_REQUIRE_ENET=OFF`, so a package built without ENet has no network play. Add
`-DCAPMAN_REQUIRE_ENET=ON` to make a missing ENet an error.

If ENet for mingw-w64 is not packaged for your distribution, a static build of its source works. Unpack
ENet 1.3.18, compile it, and point the script at the result:

```bash
mkdir -p ~/enet-win/lib/pkgconfig && cp -r enet-1.3.18/include ~/enet-win/
for f in callbacks compress host list packet peer protocol unix win32; do
  x86_64-w64-mingw32-gcc -O2 -Ienet-1.3.18/include -c enet-1.3.18/$f.c -o /tmp/enet-$f.o
done
x86_64-w64-mingw32-ar rcs ~/enet-win/lib/libenet.a /tmp/enet-*.o
printf 'prefix=%s\nName: libenet\nDescription: ENet\nVersion: 1.3.18\nCflags: -I${prefix}/include\nLibs: -L${prefix}/lib -lenet -lws2_32 -lwinmm\n' \
  ~/enet-win > ~/enet-win/lib/pkgconfig/libenet.pc
PKG_CONFIG_PATH_CUSTOM=~/enet-win/lib/pkgconfig tools/package-windows.sh \
  -DCAPMAN_REQUIRE_ENET=ON -DCMAKE_FIND_ROOT_PATH=$HOME/enet-win
```

`PKG_CONFIG_PATH_CUSTOM` is for the `x86_64-w64-mingw32-pkg-config` wrapper; without the wrapper, use
`PKG_CONFIG_PATH`. `CMAKE_FIND_ROOT_PATH` lets the cross build look for libraries there too. The tests
run under Wine, when it is installed: `ctest --test-dir build-win`.

## Playing

```bash
build/capman
```

The game finds its assets next to the binary, in `../share/capman/assets`, or in the source tree. Set
`CAPMAN_ASSETS=DIR` to point it elsewhere. A few command-line shortcuts skip the menu:

| Command | Starts |
|---|---|
| `capman 5` | a one-player game at level 5 (1–32) |
| `capman -2` | a two-player game on one keyboard (hotseat) |
| `capman mylevel.txt` | a game on that level file, played over and over |

**Default keys** (change them in OPTIONS):

| | Up | Down | Left | Right | Fire | Special |
|---|---|---|---|---|---|---|
| Player 1 | ↑ | ↓ | ← | → | Right Ctrl | Right Alt |
| Player 2 | D | C | X | V | Q | W |

Gamepads work too. Elsewhere: Esc or P pauses (in a network game, Esc asks whether to quit), F11 or
Alt+Enter switches to fullscreen, and F1 cycles the
scaling filter. F5 and F6 lower and raise the sound volume, and F7 and F8 the music.

Settings are saved in `settings.cfg` in the per-user data folder: `~/.local/share/capman/` on Linux and
`%APPDATA%\capman\` on Windows. Your own levels go in its `levels/` subfolder, and appear in the custom
level list beside the shipped ones. The level format is described in `docs/formats.md`.

### Network games

Up to 4 players can share a match, with up to 2 of them on one computer. Everything is in the
MULTIPLAYER GAME menu:

- **Host:** choose CREATE NEW GAME. Your game runs a server that others can join. It listens on the port
  set in NETWORK SETTINGS (default UDP 26500).
- **Join:** set IP ADDRESS / DOMAIN in NETWORK SETTINGS to `host` or `host:port`, then choose JOIN
  EXISTING GAME. With the address empty, the game searches your local network instead and lists the
  games it finds. If the server has a password, enter it as JOIN PASSWORD in NETWORK SETTINGS first.

The first player to join is the game host. Only the host can start the game and continue after a level
(and, in coop, close GET READY). If the host leaves, the player who has been there longest takes over.

## Running a headless server

`capman-server` runs a match with no window, for players who all join from their own game:

```bash
build/capman-server --mode deathmatch --name "My server"
```

| Option | Meaning | Default |
|---|---|---|
| `--port N` | UDP game port | 26500 |
| `--mode M` | `coop`, `deathmatch` or `eatmatch` | `deathmatch` |
| `--bugs yes\|no` | bugs in the level | yes in coop, no otherwise |
| `--blood yes\|no` | blood | yes |
| `--minutes N` | deathmatch: a new level every N minutes (2–30) | 4 |
| `--first N`, `--last N` | level range. Coop plays them in order; the other modes pick random levels up to `--last` | 1, 32 |
| `--level FILE` | play this level file over and over | |
| `--levels DIR` | where `level01.txt`..`level32.txt` are | found next to the binary |
| `--name NAME` | name shown in LAN search | the host name |
| `--seed N` | random seed | from the clock |
| `--no-discovery` | do not answer LAN searches | |
| `--auto-continue N` | after N seconds (1–3600) of waiting for the host's Enter, go on without it | wait, as the original |
| `--kick-idle N` | remove a player whose keys have not changed for N seconds of play (10–86400) | never |
| `--ban FILE` | refuse the addresses listed in FILE (see below) | no list |
| `--password TEXT` | players must give this password to join (see below) | anyone may join |
| `--supervise` | start the server again whenever it crashes (see below) | a crash ends it |

`capman-server --help` prints the options. The server logs joins, leaves and level changes to standard
output, and stops cleanly on Ctrl+C (SIGINT) or SIGTERM. LAN search uses UDP port 26501. Players on
the internet join by address and need only the game port. Behind a router, forward that UDP port to the
server.

A public server might use most of the options below:

```bash
CAPMAN_SERVER_PASSWORD='friends only' build/capman-server --mode deathmatch --name "Capman night" \
  --no-discovery --auto-continue 15 --kick-idle 120 --ban bans.txt --supervise
```

### Running unattended

The server keeps running across matches without anyone tending it:

- A match starts as soon as the first player joins. When the last player leaves the match stops, and the
  next player to join starts a new one.
- If the host player leaves, the player who has been there longest becomes the host.
- In coop, after game over or the last level, the host's Enter starts a new game. Deathmatch and
  eatmatch never end: they move on to another random level.

By default it does **not** move from one level to the next by itself. Each level plays on its own: in
deathmatch for `--minutes`, in eatmatch until the capsules are gone. Then the summary screen waits for the
host player's Enter, as in the original. In coop the host's Enter also closes GET READY before every level
and continues after game over. Until the host presses Enter, the others can only wait or leave, so on a
public server an idle host holds everyone up at the end of each level.

`--auto-continue N` fixes that: after N seconds of waiting, the server goes on as if the host had pressed
Enter, and logs "continuing without the host". Time spent paused does not count. The host can still press
Enter sooner. A game started from the game's own menu always waits, as the original did.

`--kick-idle N` removes a player who has walked away, so they no longer take up a place or stand still as
a target. Only time in play counts: not GET READY, the summaries or pauses. A removed player is taken back
to the menu with "Removed from the game: Idle for too long", and can join again. If the host is removed,
the player who has been there longest takes over. A computer with two players on it counts as idle only
when neither of them moves.

### Keeping players out

`--ban FILE` keeps players out by their IPv4 address. The file holds one address (`203.0.113.7`) or range
(`203.0.113.0/24`) a line, with `#` comments:

```
# a player who kept spawn-killing
203.0.113.7
# their whole provider's block
198.51.100.0/24
```

The server reads the file again within 2 seconds of a change, so you can edit it while the server runs.
Anyone already in the game whose address is added is removed. A banned player sees "Banned from this
server". The log shows each player's address when they join, and each address refused or removed.
Lines that are not an address or range are reported and skipped. A ban file that cannot be read stops
the server from starting. Bans are by address only: players behind one shared address (a household, some
mobile networks) are banned together, and a player with a new address gets in again.

`--password TEXT` makes players enter the password as JOIN PASSWORD in the game's NETWORK SETTINGS
before joining. Without it they see "This game needs a password", and with a wrong one, "Wrong password".
The log names each address refused. Passwords are case-sensitive, up to 31 characters (the game's menu
takes 24). To keep the password out of the process list, where other users of the machine could read
it, set it in the `CAPMAN_SERVER_PASSWORD` environment variable instead:

```bash
CAPMAN_SERVER_PASSWORD='friends only' build/capman-server --mode coop
```

The password travels unencrypted, like the rest of the game's traffic, and the game saves it as plain text
in `settings.cfg`. It keeps strangers out of a game; it is no place for a password you use anywhere else.
A game hosted from the game's own menu has no password.

### Restarting after a crash

`--supervise` keeps the server up through crashes. `capman-server` then runs the server as a child
process and starts it again when it crashes, after 1 second, then 2, 4 and so on up to a minute while it
keeps crashing soon after starting. The log says why each time:

```
capman-server: the server crashed (signal 11) after 340 s; restarting in 1 s
```

A crash drops the players in the game, who join again. Ctrl+C or SIGTERM still stops it, and so does a
clean exit of the child. The child does not outlive the supervisor. Options that are wrong, or a port in
use, stop it at once rather than over and over. Under systemd or Docker, their own restart setting
(`Restart=on-failure`, `--restart on-failure`) does the same job, and `--supervise` is not needed.

### What it lacks

- One match per server, of at most 4 players. Run more servers on other ports for more.
- No admin commands, and no player limit below 4.
- Nothing starts it when the machine boots. Use systemd, Docker, Task Scheduler or the like for that.

## Developing

| Folder | Contents |
|---|---|
| `src/sim` | the game logic (levels, sprites, players, bugs, weapons). Pure C, no SDL |
| `src/net` | the protocol and transports: ENet, an in-process loopback, LAN discovery, a lag simulator |
| `src/server` | the authoritative server, used both embedded in the game and in `capman-server` |
| `src/client` | the SDL3 game: menus, drawing, sound, input, prediction |
| `tests` | the tests, run with CTest |
| `tools` | asset conversion, Windows packaging, Ghidra scripts |
| `docs` | the level format, reverse-engineering notes and symbol names |

Even single-player games run on the server, in a thread over the loopback, so there is one code path for
every mode. Inputs go up to the server; snapshots and events come back down. The client predicts its
own players and draws everyone else slightly behind, interpolated between snapshots.

### Tests

```bash
ctest --test-dir build --output-on-failure
```

| Test | Checks |
|---|---|
| `level` | the level files load, and match the original's levels when `capman/` is present |
| `sim` | the game logic, played out deterministically |
| `net` | the protocol's encoding, and whole games through the server, in-process and over ENet |
| `lag` | games through the server over simulated internet paths: broadband, Wi-Fi, mobile, long distance, stalls, a blackout, a capped host and more. It fails on any desync, and prints a table of round trips, traffic, lost inputs, prediction and stutter |

`build/test_lag assets/levels [scenario]` runs one lag scenario by name and prints its table. `tools/test-server.sh build/capman-server` runs the built server for real, as CI does: it
crashes its child under `--supervise`, expects a restart, and stops it. For an
ASan/UBSan build, configure a second build folder with `-DCAPMAN_SANITIZE=ON`.

### Running the game from scripts

The game reads environment variables, so it can be tested without a person at the keyboard. The full
list is at the top of `src/client/main.c`. With SDL's offscreen video and dummy audio drivers no window
opens at all:

```bash
SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy CAPMAN_SCREEN=menu \
  CAPMAN_SCREENSHOT=menu.png CAPMAN_SCREENSHOT_MS=2000 build/capman
```

Some other variables:

- `CAPMAN_KEYS` and `CAPMAN_PAD` play scripted key presses and gamepad input.
- `CAPMAN_AUTOPLAY=1` plays with random input and closes panels at once.
- `CAPMAN_HOST=port` and `CAPMAN_JOIN=host[:port]` start or join a network game straight away.
- `CAPMAN_SEED` fixes the random seed.

### Background

- **`PLAN.md`:** the decisions, the phases of the port and the measurements behind the network code.
- **`docs/re-notes.md`:** what was learned from the original executable.
- **`docs/formats.md`:** the level format and the original's data formats.

`tools/convert_assets.py <original-capman-dir> <assets-out-dir>` regenerates `assets/` from the original
game, which is not in the repository. The Ghidra scripts in `tools/ghidra` apply `docs/symbols.tsv` to a
Ghidra project and export decompiled code.
