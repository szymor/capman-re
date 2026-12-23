# Capman → C + SDL3 port: plan

## Decisions

| Topic | Decision |
|---|---|
| Fidelity | As close to the original as the decompiled code allows: logic, constants, timing, AI. Rewritten as clean C, not pasted decompiler output. |
| Multiplayer | Original DirectPlay networking dropped. Replaced by an authoritative **server–client** architecture: headless `capman-server` plus the game as a client. Single-player runs an **embedded server** on a thread, connected over loopback, so there is one code path. Max 4 players per match, up to 2 local players per client. Transport: ENet (UDP). Inputs go up; snapshots and events come down; local-player prediction and interpolation of remote entities. Connect by `host:port`, optional LAN discovery, joining a running match allowed. |
| Level editor | Capedit is not ported. |
| Levels | New readable text format (UTF-8 tile grid plus header, see `docs/formats.md`). **Fixed height of 24 rows (as in the original), up to 32 columns wide** (768×576 px). Narrower levels are drawn centred; no scrolling camera. All original levels (21×24) are converted, and a couple of new wide test levels are added. |
| Layout | **1066×600 design canvas**, the original 800×600 widened to 16:9. The HUD stays a 280 px left column, as in the original. The playfield area to its right holds up to 32×24 tiles; narrower levels are drawn centred in it. Background facts: the original runs at **800×600** (`FUN_00409050(800,600)`). The playfield (21×24 tiles of 24 px = 504×576) is drawn at a fixed position (280, 10), with a 280 px HUD column on the left. It never scrolls. (The 640×480 screenshot in the help files comes from an older version.) |
| Rendering | Native window resolution. Game draws in design coordinates; a final present step scales. Filters: **sharp-bilinear** (the default), pixel art, integer nearest, bilinear. A load-time pixel-art upscaler (Scale2x / xBRZ) and CRT/shader filters were considered and **dropped**. At 1080p the scale is 1.8×, at 1440p 2.4×, at 4K 3.6×, so a non-integer filter (sharp-bilinear) matters. The default is picked after a side-by-side comparison of real scenes. |
| Audio | SDL3_mixer: S3M music through libxmp, plus WAV sound effects. |
| Assets | Treated as abandonware and committed to the repo, **converted once to open formats** (PNG, WAV, S3M, text levels) in `assets/`. The original `capman/` folder is gitignored and only used as the conversion source and reference. |
| Settings | Own format (simple `key = value` text file in the user's config dir). |
| Platform / build | Linux and Windows (mingw-w64), CMake, C11, `-Wall -Wextra`. |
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

### 2. Program structure ✅
Main loop, tick rate, state machine, RNG, classes and data structures, gameplay constants. Notes go in `docs/re-notes.md`.

### 3. Platform layer (client) ✅
`src/client/`: video (1066×600 canvas render target; filters Sharp = sharp-bilinear, Pixel art = `SDL_SCALEMODE_PIXELART`, Integer, Smooth), input (scancode state with pressed/repeat edges), audio (SDL3_mixer; S3M through XMP; sound effects on the original's 8 channels, so a new sound cuts the previous one on its channel), bitmap font (port of `Font_Draw`), asset path lookup. PNGs load with SDL 3.4's `SDL_LoadPNG` (no SDL3_image). `src/sim/level.c` parses the text levels; `tests/test_level.c` checks all 33 against the original `.lev` files byte for byte. The client is a test bench for now (see `src/client/main.c`); test hooks: `CAPMAN_WINDOW=WxH`, `CAPMAN_FILTER=n`, `CAPMAN_LEVEL=n`, `CAPMAN_SCREENSHOT=file.png`. Gamepads: see phase 7.

### 4. Simulation library (`capman_sim`) ✅
`src/sim/game.{h,c}` and `src/sim/sprite.{h,c}`: a function-by-function port of `Game_Frame` and everything it calls (level update, players, bugs, weapons, bullets, mines, dynamite, nukes, blood, bonuses, scoring, extra lives). Pure C, no SDL, deterministic: fixed 60 Hz step and a simulated millisecond clock replace the measured frame time and `timeGetTime()`; the MSVC `rand()` sequence is consumed in the original order (including the draws the original made inside sound and drawing code). Modes: co-op (the original's single player and hotseat, 1–4 players), deathmatch, eatmatch. Drawing-only effects (level surface updates, sounds, messages) are events for the client. `tests/test_sim.c` plays all levels in all modes with random input under the sanitizers and checks invariants and determinism. The client (`src/client/render.c`, `main.c`) runs the sim in-process with a fixed-step loop; menus, the pause/level-complete panels and the game-completed screen are placeholders until phase 5/7.

### 5. Embedded server and protocol ✅
Server loop over `capman_sim`, versioned binary protocol, loopback transport. Single-player fully playable at this point: menus, HUD, options, best scores, credits, pause, hotkeys.

Done: `src/net/` (wire format, protocol messages, transport interface, loopback, client with snapshot interpolation), `src/server/` (60 Hz step loop on a thread, game flow, join in progress with a replay of level events), and the front end ported from the original: intro, main menu with all its pages (new game with name editing, options with a scaling row instead of colour depth, key setup, custom levels with a preview, best scores), credits, in-game panels (pause, get ready, level complete, game over), the game-completed screen, settings and best scores in `settings.cfg` under the SDL preferences directory. `tests/test_net.c` round-trips every message, rejects truncated and out-of-range ones, and plays bots over loopback in every mode with late joiners.

### 6. Headless server and network multiplayer ✅
`capman-server` binary, ENet transport, lobby, join-in-progress, prediction and interpolation, 2 local players per client.

Done: protocol version 2 (one input per sim step with the last eight resent in every packet, player motion in snapshots for prediction, host and lobby state in the roster, `C_START`). The server queues inputs per client and consumes one per step. The first client is the host; when it leaves, the lowest slot takes over. Only the host's confirmations move the game on, and only the host starts the game from the lobby. The ENet transport (`src/net/enet_host.c`) uses a reliable channel and an unreliable one, with a hard 5 s connect deadline. LAN discovery (`src/net/discovery.c`) is a UDP query and answer on port 26501. The client predicts its own players by replaying unacknowledged inputs through `game_predict_move` on a walls-only copy of the level, and the interpolation delay follows measured jitter. `capman-server` takes the port, mode, bugs, blood, deathmatch minutes, level range or file, name, seed, and whether to answer discovery. In the client, the multiplayer pages follow the original's layout: MULTIPLAYER GAME, NETWORK SETTINGS (an address and port replace the DirectPlay connection rows), and the games list from a LAN search. Also ported: the CURRENT PLAYERS lobby, the quit question on Esc, the network summary panel (winner/loser; only the host continues), GAME HOST, and the error screens for failed connections. The 5 s game timer of the original is now in the sim: deathmatch levels change every N minutes, and co-op gets a new bug every 30 s when bugs are on. `tests/test_net.c` also plays bots over ENet on localhost with prediction checks, tests the lobby, host handover and discovery, and parses addresses. Test hooks: `CAPMAN_HOST=port`, `CAPMAN_JOIN=host[:port]`, `CAPMAN_SCREENSHOT_MS=n`.

### 7. Wide levels and polish ✅
New wide test levels, the scaling comparison and choice of default, settings UI.

Done:
- **New test levels** in `assets/levels`: `custom_wide_awake.txt` (32 columns, the full playfield, with side and end tunnels), `custom_twin_chambers.txt` (28 columns) and `custom_narrow_escape.txt` (13 columns, to check that narrow levels are centred). They appear in the custom level list. `test_level` checks their size, starts and nest, and `test_sim` plays them in every mode.
- **Client:** the custom level thumbnail is centred whatever the width. `capman level.txt` plays a level file at once.
- **Scaling comparison:** a real scene at 1920×1080 and 2560×1440 in every filter. Integer can only use 1× at 1080p, so the game fills a small part of the screen. Smooth is blurry. Sharp (sharp-bilinear) and Pixel art (`SDL_SCALEMODE_PIXELART`) are practically identical: crisp, with a one-pixel blend at the edges. **The default stays Sharp.** The load-time pixel-art upscaler (Scale2x/xBRZ) is dropped: the result gives no reason for it. CRT/shader filters are dropped too.
- **Settings UI:** the options page gains a FULLSCREEN row (kept in step with F11 / Alt+Enter). The network settings came with phase 6.
- **Gamepads** (SDL gamepad API, up to 4, numbered in connection order): each player's controls page has a GAMEPAD column beside the keys, a GAMEPAD row (NONE or 1–4, shows NOT CONNECTED when that pad is absent) and a LEFT STICK row (MOVES or OFF). Defaults: player 1 pad 1, player 2 pad 2, D-pad moves, A fires, B is the special, the left stick moves. While binding, a key or any pad button (triggers included) is taken; Start cancels. In the menus and panels the D-pad and stick move the cursor (with key repeat), A is Enter, B and Start are Esc; in a game Start opens the quit question. Saved as `playerN_pad`, `playerN_pad_stick` and `playerN_pad_<action>` with SDL button names. Test hook: `CAPMAN_PAD="ms button, ms +button, ms -button, ms axis=value"` drives an SDL virtual gamepad.

### 8. Verification ✅
Side-by-side comparison with the original under wine; play all levels; ASan/UBSan builds.

Done. The original runs under wine on a private Xvfb display (`:77`, 800×600×16, a wine virtual desktop, Direct3D renderer `gl`, `-ForceNoSound`), driven with xdotool and recorded with ffmpeg on that display only. Two pitfalls: the `gdi` renderer hangs the game on its first page change, and with no virtual desktop the game stays inactive. Findings:
- **Main menu:** frame, title and items match pixel for pixel.
- **Level start:** with the same wall colour, the playfield is pixel-identical (offset 421,12 in the port's canvas). The HUD box differed: `DrawFrameBox` stretch-blits whole 24×24 wall pieces into 12×12 cells (DirectDraw takes every other pixel), while the port cut 12×12 quarters. **Fixed**: a half-size tile sheet is sampled the same way, and the box now matches.
- **GET READY:** the original closes it only on Enter or Esc (`FUN_00413b10`); moving does nothing. The port also started on a move. **Fixed.** The panel is centred on the level in the port and on the 800 px screen in the original, by design.
- **Speeds** (measured from recordings): player 100 px/s, bug 60 px/s, armed bug ≈117 px/s. The port uses 100, 60 and 115.
- **Sanitizers:** the ASan+UBSan client plays levels 1, 9, 17, 25 and 32, the three new levels in hotseat, and a two-client network deathmatch against an ASan server, with no errors. The only report is a 232-byte leak inside SDL's video/audio start-up. `test_sim` plays all 36 levels in all modes under the sanitizers.

- **Level complete and game over** (two test levels made for this, played the same way in both under scripted keys): the text, layout and flow match. Level complete shows "<name> / COMPLETED! / PRESS ENTER TO CONTINUE" over the frozen game, and Enter restarts a custom level with a new wall colour, keeping score and lives. Game over appears about 0.7 s after the last death starts, and with a score too low for the best scores, Enter goes straight back to the main menu. Death and respawn timing match within a frame of the recording. Behind a frozen panel the original (`State_PauseMenu` 0x4097c0) draws only the level, players and bugs with their bullets, without shake, bonuses, explosions, smoke, blood or messages; the port drew everything. **Fixed.** Panel border colours are random in both (`RandRange(0,2)`).
- **Test hooks:** `CAPMAN_KEYS="ms key, ms +key, ms -key"` plays SDL key events at set times (a bare name is a 50 ms tap). `CAPMAN_RECORD=ms` with `CAPMAN_SCREENSHOT_DIR` saves a BMP frame every ms milliseconds.

- **Bullets and bonuses** (test levels with bonus spawns beside the player and long corridors to fire along; bullet lifetimes found from where each bullet was last seen and where the player was when it fired):

  | | original under wine | port |
  |---|---|---|
  | pistol | 0.60–0.63 s, 150 px | 0.617 s, 150 px |
  | shotgun | 0.84 s, 211 px | 0.833 s, 204 px |
  | chaingun | 0.97–1.0 s, 242 px | 0.983 s, 242 px |
  | rubber pistol | 0.71–0.74 s, 177 px | 0.700 s, 171 px |

  All within one recorded frame (33 ms). Bullets fly at 250 px/s in both, and the speed bonus gives 180 px/s in both. Neither fires while the player still faces its spawn direction. A bonus is tried every 2.00 s in the original; the port waited 2.017 s, and its chaingun fired every 116.7 ms against the original's ~104 ms. The original's `timeGetTime()` tests (`since + ms < now`) pass within a frame of the interval, but on 60 Hz steps they always cost a whole extra step. **Fixed**: the sim's millisecond timers now wait exactly the interval (100/600/700 ms between shots, 2000 ms between bonus tries). Bonuses last 15 s in the port. Under wine they vanish after 3–7 s, because the original removes one on the first frame where its age in frames passes 15 / that frame's time, and the uncapped frame rate under wine has uneven frames. At a steady frame rate that is 15 s, as in the port.
- **Test hooks:** key names in `CAPMAN_KEYS` may contain spaces ("Right Ctrl").
- **Blasts, bug weapons, spawn animation** (two more test levels: mines around a dynamite and a nuke spot, and yellow walls for armed bugs):
  - Dynamite: the fuse burns 2.5 s (20 frames at 8 fps). The blast's first frame is drawn at (x−20, y−20) of the fuse, as the port has it. It sets off the mines in the 3×3 cells around the fuse.
  - Nuke: the fuse burns 4.0 s (5 fps). The blast is centred on the fuse and sets off the mines in exactly 5×5 cells counted right and down from the cell of the blast box's top-left corner, so the area is off-centre: in the test, columns 5–9 and rows 9–13 around a fuse in column 9, row 13. The port does the same.
  - Bugs: a bug is armed when its type matches the wall colour (on yellow walls, yellow bugs shoot). Their bullets fly at 250 px/s and live as long as the pistol's. Bug firing and turning are random per frame (`RandRange(0,150)`), so they depend on the frame rate; the port uses 60 fps.
  - The player's spawn animation is frames 0–3 of its sheet row at 8 fps in both.

### 9. Windows build and CI ✅
- **Portability:** `src/net/cthreads.h` gives the C11 thread calls over winpthreads where the C library has no `<threads.h>` (mingw). LAN discovery uses Winsock on Windows. ENet is optional (`-DCAPMAN_REQUIRE_ENET=OFF`): without it the game builds with network play turned off, and creating or joining a network game says so. The client is a GUI program (no console window); `capman-server` finds `assets\levels` beside its exe and asks Windows for 1 ms sleeps. `cmake --install` puts everything in one folder on Windows, and `bin/` plus `share/capman/assets` elsewhere.
- **Cross-compiling from Linux:** `cmake/mingw-w64-x86_64.cmake` is the toolchain file; `tools/package-windows.sh` builds, installs and adds the DLLs the programs import, into `dist/capman-win64` and `dist/capman-win64.zip`. In an MSYS2 shell the same script builds natively. The Windows tests pass under wine, and the packaged game runs under wine (offscreen) with gamepad input.
- **Limits of this machine's mingw packages:** there is no mingw ENet, and the mingw SDL3_mixer is built without libxmp, so a package made here has **no network play and no music** (sound effects work; the music is S3M). A mingw ENet and an SDL3_mixer with libxmp lift both; MSYS2's packages have them.
- **CI:** `.github/workflows/build.yml` (GitHub Actions): Linux in an Arch container (SDL 3.4 is not in Ubuntu), plain and with ASan/UBSan, build and ctest; Windows under MSYS2 UCRT64 with SDL3, SDL3_mixer and ENet, build, ctest and the package as an artifact. The repository has no remote yet, so the workflow has not run.

### 10. Review of the intro, dead bugs, music and version ✅
- **Intro**, recorded under wine and compared frame by frame: all three stages are pixel-identical (positions, text, logos), and the stage times match (2.5 s, 3.5 s, 3.5 + 1.0 s after a 1.5 s black start). Audio follows the decompiled code (see `docs/re-notes.md`): one jingle sample, three stage plays at rising volume plus five fading echoes of the logo; the port plays them at the same moments. **Fixed**: in the port every play came out at full volume, because the volume keys' handler set the sound volume every frame through `MIX_SetTagGain`, which overwrites each channel's gain; the port now multiplies each sound's own gain by the volume itself. Checked on the port's real output (SDL's `disk` audio driver): the stage plays peak at 0.50, 0.75 and 1.0 of the sample, and the last echo at 8/64. The sample is 3 s long, so the echoes restart over each other and over the last stage play, as in the original. Differences kept: the port fades in the last 0.4 s of a stage instead of a blocking fade after it (the original's fade lasts as long as the machine takes), Esc/Enter/Space skip the intro, and the jingle follows the sound volume. The original's "LOADING..." line while loading pictures is not shown; the port loads too fast for it.
- **Dead bug bar:** the death animation ends on a frame below the sprite sheet, as in the original, where DirectDraw then drew nothing. SDL's GPU renderers do not clip such a source rectangle, and repeated the sheet's bottom pixel row as a 24 px vertical streak for the 4.7 s until the bug respawns. **Fixed**: blits clip their source to the image.
- **Music:** two silent stretches the original did not have. The network lobby stopped the menu song (the original set network games up in its menus, with the title song playing). A player joining a level already under way never saw GET READY, so its song never started. **Fixed** both; also the menu restarts the title song when it fades in, as `Menu_Run` does.
- **START NEW GAME** for a 1-player game leaves out the PLAYER 2 NAME row (a deliberate difference: the original shows it for both modes, where it does nothing in a 1-player game). The hotseat page keeps it.
- **Custom level thumbnail:** the port drew it at a quarter of the level's size on black, with capsules and without mines. The original (`Gfx_LoadThumbnail` 0x40b110) draws it at **half** size, 12 px a tile (252×288 for 21 columns) at (450, 200), on floor tiles, without capsules and with mines. Compared under wine on `testi` and a level with mines: the same picture. Then, by request, made bigger than the original's: the thumbnail is built at full size and scaled smoothly to fill the free area right of the list (at most 420 px tall, about 17.5 px a tile), centred on the screen's middle like the list box, whatever the level's width. The logo fades out (about 0.33 s) while the box slides towards this page, and back in when leaving it.
- **Credits compared** with the original under wine (215 s recorded at 5 fps against the port sampled every 4 s): the same stages in the same samples, from the logo to the contact list, with the same texts, positions, letter spacing, scroll speeds and keys. One difference, **fixed**: the original's credit box is opaque black inside (`DD_FillRect` black, blitted without a colour key); the port's was see-through, at first all of it, then (after the first fix) a 1 px line between the fill and the frame, which the original leaves unfilled but black. The whole box now goes down opaque. The logo and title cards are now pixel-identical inside the frame. Left: under the three dots of "SERIES GAME..." the port draws a dim red row (6 px) that the original shows black.
- **Error window:** the original's (`ErrorScreen_ctor` 0x4071f0) is see-through inside (`CreateFrameBox` fill 0, the colour key) and drawn opaque, so the menu behind it shows through untouched. By request, a deliberate difference: it is filled like the other windows and drawn at 80% (they use half strength), since it usually covers the menu box, whose text would show through.
- **Version:** the HUD's bottom line (and `capman-server`'s banner) shows the git commit (its short hash), with `+` for uncommitted changes, instead of "V 1.01". `cmake/version.cmake` writes it at every build.

### 11. Network conditions (in progress)
- **Simulator:** `src/net/lagsim.c` wraps any transport and shapes what it sends: one-way delay, jitter (exponential, on a first-in-first-out path, so delayed packets bunch up; a share may overtake), random loss per fragment, timed loss bursts, bandwidth with a drop-tail queue, periodic stalls and blackouts. It keeps ENet's guarantees as `enet_host.c` uses them: reliable packets are resent after RTT + 4 × variation (doubling) and arrive in order; unreliable ones may be lost, and an older one is dropped once a newer one has arrived. It runs on any clock, so tests are repeatable. Not modelled: ENet's own throttling and its disconnect timeout.
- **Counters:** the server counts per client the inputs used, skipped (trimmed from the jitter buffer, and how many of those differed from the next input), never received, and steps starved (the last input held), plus the longest queue (`server_client_stats`). The client counts rendered frames that ran past the newest snapshot (`view_holds`).
- **`tests/test_lag.c`** (ctest `lag`, under a second): 60 s deathmatches with three bots behind a simulated path and a reference bot on a perfect link, then every link made perfect: every client's level must then equal the reference's, on the same frame. Also checked: on a good path no input is skipped and under 1% of steps starve, one bad client leaves the others' numbers clean, and with random loss only no input goes missing. Everything else is printed as a table (`build/test_lag assets/levels [scenario]`).
- **Findings** (per lagged client, 60 s):

  | path | input round trip p50/p95 | inputs skipped / steps starved | turns or shots lost | prediction exact | frames held |
  |---|---|---|---|---|---|
  | broadband 10 ms ± 1 | 38 / 40 ms | 0 / 0.1% | 0 | 100% | 0.6% |
  | Wi-Fi/DSL 30 ms ± 10, 1% loss | 110 / 129 ms | 1–3% / 2–3% | 5–8 | 87–97% | 8–9% |
  | mobile 75 ms ± 25, 1% loss, bursts | 223 / 270 ms | 18–22% / 18–22% | 48–74 | 69–80% | 16–21% |
  | 150 ms one way, steady | 348 / 358 ms | 0 / 0.6% | 0 | 98–100% | 4% |
  | 500 ms Wi-Fi stall every 10 s | 79–93 ms | 4% / 4% | 2–27 | 99% (16 px misses) | 7–8% |
  | 2 s blackout | 77 ms | 113 inputs never received | 0–3 | 99.8% | 6–7% |
  | host upload 256 kbit/s for 3 | 348 ms | 0 / 0.1% | 0 | 99.8% | 18% |

  - Nothing desynchronised in any scenario, joins and rejoins under lag included, and every client recovered from the blackout. A client on a bad path does not affect the others. Clock drift of ±0.1% and +1% is absorbed (a fast clock adds a step or two of input delay).
  - **Jitter was the weak spot** (the table above is from before the fix). `INPUT_KEEP` = 2 was a jitter buffer of two steps (33 ms). Inputs that arrived bunched were cut down to two (skipped), and the gaps after them starved the server (the last input held). On the mobile path that was about one step in five, so turns and shots were lost and the client's prediction was corrected often.
  - **Other players stuttered** when snapshots were late: the interpolation delay was one step plus twice the mean lateness, capped at 100 ms, which was too little for a jittery path (16–21% of frames held on mobile).
  - **Bandwidth was high:** each client took about 150 kbit/s down (a ~310-byte snapshot every step) and 26 kbit/s up. A home host with 3 remote players needed about 450 kbit/s of upload; at 256 kbit/s, 46% of the snapshots were dropped and the round trip rose to 350 ms.
- **Jitter buffer, fixed:** each client's input queue now adapts (`server.c`, before `Client`).
  - Its target, the inputs left queued after a step, goes up by one after a 1 s window in which the server ran out of the client's inputs twice or more (a stall counts once), up to 8 (133 ms), and down by one after 5 calm windows.
  - Only a standing queue is trimmed: the least left over in a window, beyond the target plus one. It goes one input per step, an input identical to the next one first, so bunched arrivals are kept and a turn or shot is lost only when no repeat can go instead.
  - More than 8 beyond the target (after a stall) are stale and cut at once. The queue holds 32.
  - Running out stays cheap: the last input is held, usually rightly, and the late one is used a step later.
  - Tuned on the scenarios: raising the target on every empty step pushed it to the top after any stall; trimming to the exact target made steady paths run out after every trim; a stale cut of 5 lost more turns on mobile, 10 kept more lag after stalls. (Re-tuned below on the corrected simulator: the stale cut is now 4.)
  - New checks: on the jittery paths each client loses at most 5 turns or shots a minute and runs out on under 5% of steps (the old server fails them 7 times).

  | path (averages per client) | round trip p50/p95 | turns or shots lost / min | steps short | prediction exact |
  |---|---|---|---|---|
  | Wi-Fi/DSL | 109/129 → 136/156 ms | 6 → 1 | 2.5% → 0.4% | 91% → 98% |
  | mobile | 223/270 → 309/354 ms | 64 → 1 | 20% → 1.4% | 76% → 91% |
  | one mobile client among broadband | 100/118 → 127/143 ms | 21 → 0 | 6.4% → 0.5% | 90% → 97% |
  | 500 ms stall every 10 s | 88/100 → 94/192 ms | 17 → 5 | 4% → 4% | 99% → 98% |
  | broadband, steady 150 ms, blackout, bandwidth cap, clocks | unchanged | 0 | unchanged | unchanged |

  The price is input delay on jittery paths (about 90 ms more on mobile). Your own player is predicted, so you do not feel it; the others see your moves that much later.
- **View delay, fixed:** other objects are drawn as far behind the server as the newest snapshot lagged at the 98th percentile of the last 2 s (sampled as the most per 1/60 s, whatever the display rate), plus 3 ms, from one step up to 300 ms (`client.c`, `VIEW_DELAY_MAX`). Lost snapshots count as well as late ones. Changes are eased in by playing at 90–110% speed, so nothing jumps back.
  - Tuned on the scenarios: a 4 s window and fast growth kept 176 ms of delay all the time on the path with a 500 ms stall every 10 s, though a stall cannot be covered anyway.
  - New checks: under 12% of frames held on the jittery paths, and under 1% held with under 30 ms of delay on good ones (50 ms since snapshots go out 30 times a second).

  | path | frames held | others drawn behind by |
  |---|---|---|
  | broadband | 0.7% → 0.1% | 20 ms |
  | Wi-Fi/DSL | 8.6% → 2.6% | 57 ms |
  | mobile | 18% → 7.8% | 165 ms |
  | steady 150 ms | 4.1% → 1.4% | 30 ms |
  | 500 ms stall every 10 s | 7.6% → 4.9% | 84 ms |
  | 2 s blackout | 6.6% → 5.1% | 46 ms |
  | host upload 256 kbit/s | 18% → 2.8% | 51 ms |

  At a 144 Hz display rate the results are about the same (slightly fewer frames held for a little more delay). Left on mobile: bursts of loss longer than what 300 ms covers, and the blackout's 2 s, which nothing can cover.

  Correction: the simulator held back every packet behind a lost reliable packet's retransmission, which leaves a timeout later, so the lossy paths above (mobile, Wi-Fi/DSL, blackout) looked worse than they are. Fixed with the events change below; on the corrected simulator the same code holds 3.4% of frames on mobile with 110 ms of delay, 2.1% / 49 ms on Wi-Fi/DSL and 4.0% / 42 ms over the blackout.
- **Bandwidth, fixed (protocol version 3):**
  - Snapshots are encoded against the newest one the client has acknowledged (`C_INPUT` now carries its frame). Only what changed is sent: player stats when changed, the motion in seven groups, the bonus slots when changed, and per sprite a byte of which parts changed, with one-byte moves and the id implied when it follows the previous one. An unchanged sprite costs one byte instead of 14.
  - The server keeps the last 32 snapshots it sent each client and sends a full one when the acknowledged one is older; the client keeps 32 and decodes into a scratch view, so a snapshot it cannot decode leaves its history untouched.
  - The motion state, which only serves a client's prediction of its own players, is now sent to that client only (the others are drawn from the sprites).

  | per client | before | after |
  |---|---|---|
  | down, broadband | 148 kbit/s | 53 kbit/s |
  | up | 26 kbit/s | 28 kbit/s (the acknowledgement) |
  | host with 256 kbit/s for 3: snapshots dropped, round trip | 46%, 347 ms | 0.2%, 56 ms |

  - Everything else in the scenarios is unchanged (the same games, inputs and predictions). `test_net` round-trips full and delta snapshots, refuses a wrong or missing base and every truncation; `test_lag` checks that no client ever gets a snapshot whose base it lacks. A real host and client over ENet play together (checked offscreen under ASan).
  - Left: headers. A snapshot is now about 56 bytes, and the 40 bytes of UDP/IP and ENet headers on each of 60 packets a second are about 40% of the traffic. Events do not add packets (the server flushes once per update, so they already shared the snapshot's datagram); only fewer snapshots would cut them (done below).
- **Events in the snapshots (protocol version 4):**
  - Game events (sounds, capsules eaten, mines, blood) were reliable messages on their own channel: one lost packet held back every later event until ENet resent it, and after an outage ENet's backoff kept them late for longer.
  - Now each event is numbered and every snapshot carries the ones the client has not confirmed (`C_INPUT` carries the last one it applied), oldest first, up to 512. A lost snapshot's events come in the next; the client skips any it has applied, so each is applied once. The server keeps the last 4096; a client further behind gets the level again, as on a join.
  - Levels stay reliable, on their own channel: `S_LEVEL` carries a level id, which snapshots repeat, and the client ignores (and does not confirm) snapshots of a level it does not have yet. Before a new level the server sends each client, reliably, the old level's events it has not confirmed, so none are lost at a level change. A joining client's replay stays reliable; `S_LEVEL` says how many replay events follow, and live events wait for them.

  | slowest 1% of events | before | after |
  |---|---|---|
  | Wi-Fi/DSL | 83–313 ms | 72–88 ms |
  | mobile | 480–2321 ms | 198–222 ms |
  | after the 2 s blackout | 708 ms | 37–42 ms |

  - The median is the same everywhere, and so is the drawing (frames held, delay). The cost is traffic: 2 kbit/s up for the acknowledgement, and 1–6 kbit/s down on long or lossy paths, where unconfirmed events are repeated for a round trip.
  - `test_lag` checks that every bot got each event exactly once per level and reports how late events arrive; a new scenario starts a level every 4 s on mobile (it fails if the old level's unconfirmed events are not sent before the new one). `test_net` round-trips the events in snapshots and the level's sync fields.
- **30 snapshots a second over a network:** remote clients get a snapshot every other step (`NET_SNAPSHOT_EVERY`), all on the same frames; a local client (`NetHost.local`: the player of a game on this machine, hosted or not) still gets one every step, as there is no bandwidth to save. The simulation, inputs and prediction stay at 60 Hz.

  | per remote client | 60 a second | 30 a second |
  |---|---|---|
  | down, broadband / mobile | 54 / 67 kbit/s | 29 / 34 kbit/s |
  | others drawn behind, broadband / mobile | 20 / 108 ms | 36 / 119 ms |
  | frames held, Wi-Fi/DSL / mobile | 2.1% / 3.2% | 2.3% / 3.7% |
  | frames held, host upload 256 kbit/s for 3 | 4.5% | 1.0% |

  - Input round trip, prediction and how late events arrive are unchanged. The cost is the drawing: others are shown 11–16 ms further behind. The good-path check in `test_lag` allows 50 ms of view delay instead of 30.
  - A host now needs about 90 kbit/s of upload for three remote players (450 at the start of this phase). Up is now the larger direction: 30 kbit/s, an input packet every step carrying the last 8 inputs.
- **Inputs every other step over a network:** a remote client sends `C_INPUT` every other step (`NET_INPUT_EVERY`), carrying the last 16 inputs (8 before); a local client still sends every step. With 8, the bursts of loss on mobile lost all the packets of an 8-input window much more often at 30 packets a second (12–24 inputs missing per bot instead of 0–1); 16 covers 8 packets in a row again.

  | per remote client | every step, 8 inputs | every other step, 16 inputs |
  |---|---|---|
  | up | 30 kbit/s | 17 kbit/s |
  | input round trip, broadband / mobile | 38 / 308 ms | 55 / 306 ms |
  | inputs missing on mobile, per bot | 0–1 | 0–6 |
  | steps starved on mobile | 1.5% | 2.2% |

  - The cost is a step of input delay on steady paths: the server uses inputs at a steady delay, and that delay must cover the input that waited a step to be sent, so its partner waits too. Your own player is predicted, so you do not feel it; the others see your moves 17 ms later. On jittery paths the jitter buffer already held that much, so nothing changes there. Prediction is unchanged. Protocol version 5 (an older server refuses 16 inputs).
- **Jitter buffer re-tuned** on the corrected simulator, with inputs in pairs: 540 settings (window 30/60/120 steps, 1–3 shortfalls to raise the target, 2–10 calm windows to lower it, stale cut 4–16, slack 0–2) over every scenario on two seeds, the choice checked on four more.
  - Most turns and shots lost to the buffer came from the stale cut after a stall, which dropped the oldest inputs blindly. It now drops repeats first, like the trim: lost changes per run (all bots, all scenarios) 31.5 → 1.5 with the same latency. `test_lag` allows 2 per bot on the jittery paths instead of 5 (the old cut fails it).
  - With that, nothing beats the old window, shortfall, calm and slack settings on every measure, so they stay. A smaller stale cut (8 → 4) became cheap and clears the backlog after a stall sooner:

  | over all lagged bots, 4 seeds the sweep did not use | stale cut 8 | stale cut 4 |
  |---|---|---|
  | input round trip, p50 / p95 | 158 / 182 ms | 154 / 172 ms |
  | p95 after 500 ms stalls | 188 ms | 124 ms |
  | steps starved | 1.22% | 1.39% |
  | predictions exact | 96.5% | 96.9% |

- **View delay re-tuned** on the corrected simulator: 2,072 settings (percentile 0.90–1.0, window 24–512 samples, margin 0–10 ms, easing rates 0.02–2.0) over every scenario on two seeds; candidates checked on four more.
  - Easing faster than 10% of the time passed only hides holds: at 100% the view stops instead of running past the newest snapshot, which looks the same but is not counted. The 90–110% playback limit stays.
  - Within it, the delay is now the most the newest snapshot lagged over the last second (`NC_LATE` 64), plus 3 ms, instead of the 98th percentile over 2 s. No sort per sample any more.

  | 4 seeds the sweeps did not use | 98th percentile, 2 s | most, 1 s |
  |---|---|---|
  | frames held, all lagged bots | 2.08% | 1.54% |
  | others drawn behind, all lagged bots | 64.9 ms | 66.7 ms |
  | Wi-Fi/DSL: held, behind | 2.3%, 59 ms | 1.2%, 68 ms |
  | mobile: held, behind | 3.5%, 116 ms | 2.7%, 126 ms |
  | 500 ms stalls: held, behind | 4.9%, 96 ms | 4.4%, 68 ms |
  | broadband: held, behind | 0.2%, 36 ms | 0.1%, 37 ms |

  - Fewer frames held in every scenario; the price is about 10 ms more delay on Wi-Fi and mobile. A 24-sample window with a 6 ms margin had a lower average delay but held more on mobile.

## Layout
```
CMakeLists.txt
src/sim/       game logic library (no SDL)
src/net/       protocol, transports (loopback, ENet)
src/server/    server loop + headless main
src/client/    SDL3 client: video, audio, input, menus, HUD, rendering
tools/         asset converters and dumpers, package-windows.sh
cmake/         mingw-w64 toolchain file
.github/       CI workflow
assets/        converted game data
docs/          formats.md, re-notes.md
```
