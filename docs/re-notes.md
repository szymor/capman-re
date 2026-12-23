# Reverse-engineering notes: Capman.exe 1.01

Addresses are virtual addresses in `Capman.exe` (image base 0x400000). Names used here are kept in
sync with `docs/symbols.tsv`, which can be applied to a Ghidra project with `ApplySymbols.java`.
`this+0xNN` means a field at that offset in an object.

## Program flow

`WinMain` (0x409280):
- Parses `-ForceNoSound` (`g_noSound` 0x4298f4) and `-Force8Bit` (0x4298f8).
- Sets up the window, sound, DirectDraw at **800×600** (`DDInit` 0x409050), input, and the intro object.
- The main loop runs `PeekMessage`; when idle and the app is active (0x427108), it does one frame:
  - `dt = Timer_Tick(&g_timer)` (0x417900, QueryPerformanceCounter based, seconds, float). **If dt > 0.8 then dt = 0.05.** Stored in `g_dt` (0x429918).
  - It dispatches on `g_state` (0x429854):

    | state | handler | meaning |
    |---|---|---|
    | 0 | `Game_Frame` 0x409a00, **only if dt <= 0.25** | in game |
    | 1 | 0x4097c0 | in-game pause menu over the frozen game |
    | 2 | 0x4097a0 | main menu (`DAT_004298d8`, menu object) |
    | 3 | 0x403870 on `DAT_004298e4` | credits (?) |
    | 4 | 0x408370 on `g_intro` (0x4298e8) | intro; when finished, state = 2 |
  - Then it flips the primary surface (vsync).
- Every gameplay quantity is scaled by `dt`, so the game is frame-rate independent.

## Per-frame game update: `Game_Frame` (0x409a00)

1. `Input_ReadKeyboard(g_keys /*0x429570*/, 256)`: DirectInput keyboard state (DIK scancodes).
2. Clear the back buffer; `Level_Update` (0x40c200); `Level_Draw` (0x40c5c0).
3. **Projectiles**: 50 slots at 0x429670. For each: `Sprite_Update(dt)`, `Sprite_Draw`. If finished (`+0x3d4`): when `type (+0x18) == 0x18`, call `Level_0x40d300(level, x, y)`; then delete.
4. **Players**: 4 slots at 0x429880: `Player_Update` 0x414380, `Player_Draw` 0x415850.
5. **Bugs**: slots at 0x4297f4, count = `level+8` (sum of the 3 bug counts): `Bug_Update` 0x402360, `Bug_Draw` 0x403260.
6. **Effects**: 10 slots at 0x429858: update 0x4074a0, draw 0x407610; deleted when `+8` is set.
7. If `level.capsules (+0x274) == 0` and mode != Deathmatch (`g_gameMode` 0x4297f0 == 2) → `Level_Complete` 0x40a240.
8. Text line at (10, 585) (message for 3 s, or default); `GAME HOST` at (10, 570) when hosting; FPS at (720, 585) when F12 is on (0x429de4).

## Sprite base class (vtable 0x422368)

Every moving thing derives from it. Size ≥ 0x3e4.

| off | type | field |
|---|---|---|
| +0x04 | u8 | id / misc |
| +0x08 | float | y |
| +0x0c | float | x |
| +0x10 | int | visible |
| +0x14 | int | active (updates/moves) |
| +0x18 | u8 | width (px) (subclasses also use it as a type id) |
| +0x19 | u8 | height (px) |
| +0x1c | int | direction 0..31 (0 = up, 8 = right, 16 = down, 24 = left) |
| +0x20 | float | speed, px/s |
| +0x24 | anim[10] | animations, 0x5c bytes each (see below) |
| +0x3bc | surface | sprite sheet |
| +0x3c0..+0x3cc | int ×4 | bounds left, top, right, bottom (wrap and clip rectangle) |
| +0x3d0 | u8 | current animation |
| +0x3d1 | u8 | current frame (index into frames[]) |
| +0x3d4 | int | animation finished |
| +0x3d8 | float | animation time (frames) |
| +0x3dc | float | vy |
| +0x3e0 | float | vx |

Animation record (0x5c bytes, at +0x24 + 0x5c*i): `u8 frames[64]` (+0x00), `u8 lastFrame` (+0x40), `u8 fps` (+0x41), `int loop` (+0x44), `int srcLeft, srcTop, srcRight, srcBottom` (+0x48..+0x54), `u8 columns` (+0x58) = (srcRight − srcLeft) / width. Frame f is at sheet position (srcLeft + (frames[f] % columns)·w, srcTop + (frames[f] / columns)·h).

`Sprite_Update(dt)` (0x406780), only when active:
- `vx = DIR_X[dir] * speed / 65536`, `vy = DIR_Y[dir] * speed / 65536`; `x += dt*vx`, `y += dt*vy`.
- **Wrap**: if x > right then x = left − w; if x < left − w then x = right (the same for y). This is how the tunnels work.
- `animTime += fps*dt`; `frame = (int)animTime`. If frame > lastFrame: when looping, restart at 0; otherwise hold the last frame and set finished.

`Sprite_Draw` (0x406920): blits the current frame with the colour key, clipped to bounds. `Sprite_SetAnim(i)` (0x406bb0) resets frame/time/finished. `Sprite_DefineAnim` (0x406be0). `Sprite_Init` (0x406b30) sets w, h, anim 0, active = visible = 1. `Sprite_Nudge(dir, dist)` (0x406cf0) moves dist px in dir. `RectOverlap` (0x406d30).

Direction tables, 16.16 fixed point: `DIR_X` at 0x422268 = round(65536·sin(i·11.25°)); `DIR_Y` at 0x4222e8 = −round(65536·cos(i·11.25°)).

## Font (vtable 0x422378)

`Font_Draw(font, surface, x, y, text, ?, ?)` (0x406ed0). Glyphs are 12×14, ASCII 32..127.

## Screen layout (800×600)

- Playfield: the level is pre-rendered into `g_sfcLevel` (504×576) and blitted at **(280, 10)**. It never scrolls.
- Sprite wrap/clip bounds `g_playLeft/Top/Right/Bottom` = **(285, 15)–(779, 581)**, 5 px inside the playfield (`InitGraphics` 0x40a680).
- HUD: each player has a **230×120** status box (`CreateFrameBox(0xe6, 0x78, …)`, at +0x424) in the 280 px left column, with a 24×24 portrait at (192, 13), the name at (15, 17), and `HEALTH` / `SCORE`|`KILLS`|`CAPSULES` / `LIVES`|`DEATHS` at y = 60, 75, 90.
- Bottom text line at (10, 585); `GAME HOST` at (10, 570); FPS at (720, 585).

## Game modes (`g_gameMode` 0x4297f0)

| value | mode | notes |
|---|---|---|
| 0 | 1 player game | lives = 3, score |
| 1 | 2 player hotseat | lives = 3, score; player 2 uses the second key set |
| 2 | Deathmatch (network) | capsules removed at level start; kills / deaths; no level completion |
| 3 | Eatmatch (network) | capsules / deaths |

The level is complete when `level.capsules (+0x274)` reaches 0 (not in Deathmatch). Networked games pick a random level `RandRange(1, 32)` (`StartGameObjects` 0x409f70).

## Level object (`Level_ctor` 0x40bd00, size 0x520)

| off | field |
|---|---|
| +0x04 | yellow bug count (file byte 577) |
| +0x05 | blue bug count (file byte 578) |
| +0x06 | red bug count (file byte 576) |
| +0x07 | wall colour 0 yellow, 1 red, 2 blue (`RandRange(0, 2)` per level start) |
| +0x08 | total bugs |
| +0x0c | the raw 612-byte .lev image (tiles at +0x0c, start points at +0x204, nest at +0x224, bonus spawns at +0x22c, counts at +0x24c, name at +0x24f) |
| +0x270 | u8[4] bonus type present at each bonus spawn (0 = none) |
| +0x274 | i16 capsules left |
| +0x278 | bugs enabled |
| +0x27c, +0x288 | (blood splat counter?) |
| +0x280 | last bonus spawn attempt (ms) |
| +0x284, +0x286 | playfield screen origin x = 280, y = 10 (u16) |
| +0x290 | sprite*[8] fuse/bang sprites (`Level_AddBangSprite`) |
| +0x2b0 | u8[504]? per-cell mine owner (0xff = level mine) |
| +0x2b8 | surface |
| +0x4b4 | bonus sprite rects ×4 (16 bytes each) |
| +0x4f4 | int[4] bonus present at spawn slot |
| +0x504 | u16[4] bonus age counters |
| +0x51a.. | network message buffer for bonus spawns |

`Level_Update` (0x40c200): every 2000 ms picks a random spawn slot `RandRange(0, 3)`; if it has a position and is empty, spawns bonus type `RandRange(0, 8)` (`Level_SpawnBonus` 0x40cfa0). Bonus lifetime is checked against `CONST / g_dt` frames.

Cell/pixel: `Level_PixelToCell` subtracts the origin and divides by 24; `Level_IsWallAtPixel` is true for any tile other than 0x00, 0x10 and 0x14, and false outside the grid.

## Bug (`Bug_ctor` 0x401bf0, size 0x434, vtable 0x42220c)

Types: **0 yellow, 1 red, 2 blue** (sheets `g_sfcYellowBugs`, `g_sfcRedBugs`, `g_sfcBlueBugs`; sound callbacks born/damage/die at +0x40c/+0x404/+0x408).

| off | field |
|---|---|
| +0x04 | index |
| +0x3e4 | type |
| +0x3e5 | last attacker (player index, 0xff none) |
| +0x3e8 | base speed: **60 px/s**; armed boss **115 px/s** |
| +0x3ec | turning animation in progress |
| +0x3f0 | dying / being born |
| +0x3f4 | health: **100**; boss **200** |
| +0x3f8 | firing |
| +0x3fc | wished direction (0xff none) |
| +0x400 | Weapon* (only bosses) |
| +0x410 | currently touching a bullet |
| +0x414 | last random decision (ms) |
| +0x418 | armed (boss) |
| +0x41c | Level* |
| +0x420 | AI enabled |

**Boss rule:** a bug whose type equals the level's wall colour gets a weapon, 115 px/s and 200 health.

Animations (24×24, 10 columns): 0–3 walk up/right/down/left (18 frames ping-pong 0..9..1, 15 fps, loop); 4–7 turn (frames 0,1,2,0 at 10 fps); 8 death (frames 0–7 then hold, 12 fps); 9 born (24 frames, 10 fps).

`Bug_Update` (0x402360): `Sprite_Update`; when dying, finish the death anim then `Bug_Respawn`; when being born, finish then set speed and walk. Otherwise, if health ≤ 0 → `Bug_Die`; else `Bug_RandomDecisions`, `Bug_CheckTile`, `Bug_TryTurn`, `Bug_Move`, `Bug_CheckHits`, update its weapon, finish turning animations.

`Bug_RandomDecisions`: with probability 1/(1+int(something)) and at most every 2000 ms picks a wished direction `RandRange(1, 4)` (up/right/down/left). Armed bugs start firing with chance 1/151 per frame and stop with chance 1/51.

`Bug_Move` (0x402d20): looks one pixel ahead (at +1 / +24−1 / +25) for walls; on a hit it snaps to the cell and picks a new direction by testing the two perpendicular cells (12 px along, −4 / +28 across), choosing randomly when both are free.

## Player (`Player_ctor` 0x413cf0, size 0x450, vtable 0x4223cc)

| off | field |
|---|---|
| +0x04 | index 0..3 (sheet rows 0x60·index; colours green, yellow, red, blue) |
| +0x3bc | surface |
| +0x3e4 | i16 lives (3 in single/hotseat, 0 in network modes) |
| +0x3e8 | score / kills / capsules |
| +0x3ec | last attacker (0xff none) |
| +0x3ed | current special: bonus id 4..9 (0 none) |
| +0x3f0 | has keys (local player) |
| +0x400 | i16 health: **200** |
| +0x402 | (1) |
| +0x404 | Weapon* |
| +0x420 | float speed: **100 px/s** |
| +0x424 | status box surface |
| +0x430 | Level* |
| +0x434..+0x439 | DIK keys, from settings bytes 0x429c1e..0x429c23 (player 1) or 0x429c24..0x429c29 (player 2) |

Animations: 0–3 walk (8 frames, 15 fps, loop), 4–7 (5 frames, 10 fps), 8 (7 frames, 10 fps), 9 (4 frames, 8 fps).

## Weapon (`Weapon_ctor` 0x417990, size 0x4c)

Owns **10 bullet sprites** (3×3 px from `weapons` at (0,120) and (3,120), speed **250 px/s**).

| off | field |
|---|---|
| +0x04 | damage? (10) |
| +0x0c | Sprite*[10] bullets |
| +0x34 | type: 0 pistol, 1 shotgun, 2 chaingun |
| +0x38 | fire sound |
| +0x3c | last shot (ms) |
| +0x40 | fire interval ms: **pistol 600, shotgun 700, chaingun 100** |
| +0x44 | rubber bullets (bounce)? |
| +0x48 | Level* |

## Explosion (`Explosion_ctor` 0x407370, effects list)

Types: **1 mine** (minebang sound, mine bang + smoke), **2 nuke** (bigbang sound, `bigbang` sheet + smoke), **3 dynamite** (dynybang sound). `+4` owner, `+0x10`/`+0x54` the bang sprite(s), `+0x14..+0x50` up to 16 smoke/debris sprites.

## Sound

Two banks: game samples (`Sound_LoadGameSamples` 0x416970) and menu samples (0x416e60). 24 MIDAS channels; samples play at 44100 Hz with volume `g_soundVolume` (0x429dec). One `Snd_*` function per sample (see symbols.tsv); `Snd_Bounce` picks bounce1..3 at random; bug damage functions pick damage1..3.

Music: `titlesong` in menus, `gamesong` in game, `credits` in the credits.

## Random numbers

MSVC `rand()` (0x41a10a): `seed = seed * 214013 + 2531011; return (seed >> 16) & 0x7fff`. `RandRange(lo, hi)` = `rand() % (hi − lo + 1) + lo`.

## Not ported

DirectDraw surface management and restore, the alpha-blend LUT blitter (reimplemented with SDL blending), the DirectInput wrapper, MIDAS, and DirectPlay networking (`Net_*`, 0x411640–0x413250) are replaced by the new platform layer and the server–client protocol.

## Bonuses

`Level_SpawnBonus(slot, t)` stores `t + 1` (1..9) at `level+0x270+slot`. `Player_GotBonus` (0x416020):

| id | bonus | effect | score (single/hotseat) |
|---|---|---|---|
| 1 | pistol | `Weapon_SetType(0)` | +100 |
| 2 | shotgun | `Weapon_SetType(1)` | +100 |
| 3 | chaingun (minigun) | `Weapon_SetType(2)` | +100 |
| 4, 5, 6 | mine / dynamite / nuke (`Player_DropMine` 0x415db0) | stored in `player+0x3ed`; resets speed to 100 and rubber off | +200 |
| 7 | health | +100, capped at **350** | +300 |
| 8 | rubber bullets | `weapon+8 = 1` (bounce); speed reset to 100 | +200 |
| 9 | speed boots | speed **180 px/s** | +200 |

Picking up anything in 4..9 except health replaces the previous special (secondary, rubber or speed): only one is active at a time.

## Settled while porting (phase 4)

- **Specials:** 4 = mine, put on the cell behind the player (only if it is not a wall); 5 = dynamite and 6 = nuke, dropped as fuse sprites (`Level_AddBangSprite`, slots 0..6) that go off after 2.5 s (20 frames at 8 fps) and 4 s (5 fps) as explosion types 3 and 2. Pressing drop before the first move (direction 1) wastes the special.
- **Explosions:** the bang sprite (mine 24 px, dynamite 64 px at (x−20, y−20), nuke 128 px at (x−52, y−52)) kills outright what it overlaps, except mine bangs; each of the 16 smoke sprites does 50 damage once per contact; dynamite smoke stops at walls. Dynamite and nukes set off mines in the 3×3 / 5×5 cells from the bang's top-left cell. Mines do 180 damage to whoever steps on them; the mine's owner gets the credit.
- **Screen shake:** `Level_StartShake` (0x40cc40, was `Level_GetWallColour`) runs for 21 frames when a nuke goes off; `Level_Draw` draws `RandRange(-5,5)` twice per frame for it, so it changes the random sequence.
- **Random draws in sound code:** `Snd_Bounce` draws `RandRange(0,20)` and plays bounce1..3 only for 0..2; bug damage sounds draw `RandRange(0,2)`. These happen only with sound on; the port always makes them.
- **Blood** (setting `0x429c44`, default on) also draws random numbers; splats leave a decal (weapons (192,120), 50 % blend) when their animation ends, and the capsule under it is redrawn.
- **Tiles 17 and 18:** 17 is drawn over an eaten capsule; 18 is blended over it instead when the cell centre is bloody (red > 100).
- **Translucency:** `Blitter_BlitAlpha` averages source and destination (MMX `(s>>1)+(d>>1)`), with the colour key.
- **Extra lives** (co-op, in `Player_DrawStatus`): one at each of 50 000, 120 000, 200 000, 300 000 and 400 000 points, message `EXTRA LIFE !`.
- **Scores:** capsule 10, bug 300, armed bug 1000 (`SCORE +1000 !`), weapon 100, health 300, other bonuses 200. Deathmatch: +1 kill for the attacker; eatmatch: +1 per capsule. Network games reset scores and deaths at each level start.
- **Player movement:** `Player_HandleMove` turns only when both lookahead points 4 px into the next cell are free and snaps to the corridor when a corner is in the way; `Player_AlignToGrid?` keeps the player centred and stops it 2 px before walls. Players blink and cannot be hurt or pick up bonuses until their first move.
- **Bug "turning" flag (+0x3ec)** is really the hurt animation (anims 4..7), set by `Bug_Damage`.
- **Touch damage:** a bug (19×19 box at +5) does 50 damage, again after 1 s of continued contact.
- **Bullet range:** bullets die when their 5-frame animation ends: pistol 8 fps, shotgun 6, chaingun 5 (rubber: one fps less), so 156 / 208 / 250 px at 250 px/s. Shotgun fires 4 pellets; shotgun and chaingun shots jitter ±5 px (cumulative per pellet).
- **Bonus lifetime:** 15 s (`15 / dt` frames).
- **HUD:** status boxes at (25, 20 + 140·index); bottom line shows `V 1.01` or a message for 3 s.

## Front end (phase 5)

- **Menu** (`Menu_BuildPage` 0x40d740, `Menu_Run` 0x40e670, `Menu_HandleKey` 0x40f940, `Menu_Select` 0x40ff00, `Menu_ChangeValue` 0x40fc60, `Menu_EditName` 0x40fb90, WM_CHAR 0x410950): each page is a blue wall frame filled with (0,0,8), drawn at 50 % at (50, y). Changing page plays the menu-out sound, slides the frame down at 2500 px/s until it is off screen, builds the new page, plays menu-in and slides it up to y 150 (custom levels: 50). Items start at y 50 (main) or 60, 30 px apart, text at x 70; the cursor is a walking player of a random colour that eases to its target. Pages: 0 main, 1 new game, 2 options, 3/4 player keys, 5–9 network (see below), 10 credits, 11 custom levels, 12 best scores. Names: up to 14 characters ≥ 32; Enter toggles editing and the cursor moves behind the name. Volumes step by 4 (0..100, "NO SOUND"/"NO MUSIC" at 0).
- **Key names** for the controls page come from a table in the exe ("ARROW UP", "R CONTROL", "NUMPAD 7", …). Defaults: player 1 arrows, Right Ctrl fire, Right Alt special; player 2 D/C/X/V, Q fire, W special.
- **Best scores** (`UpdateBestScores` 0x40ae40): ten rows of name, score, level; a score enters only if it beats a row (ties do not). Game over and the game-completed screen open the menu on the best-score page with "CONGRATULATIONS! A TOP TEN SCORE!" and the cursor on the new row.
- **Panels** (`PauseMenu_ctor` 0x4132c0, `PauseMenu_Frame` 0x413960): 350×170 (network quit question 350×100), random wall colour, slide up from the bottom and down when closed. Opening one stops the fuse sound; get ready starts the game music.
- **Error screen** (`ErrorScreen_ctor` 0x4071f0): 400×200 red frame, three centred lines, "ERROR !" and "PRESS ENTER TO CONTINUE".
- **Intro** (0x408370), **credits** (0x403870) and the **game-completed screen** (`Completro`): timings, positions and texts as in `intro.c` and `credits.c`; the texts are copied from the exe.
- **Intro in detail:** one sample (`Sound_LoadIntro`), played by `Sound_PlayIntro(channel, volume)` on MIDAS channel 0 for the three stages (volume 0x20, 0x30, 0x40 of 64) and on channel 1 for the echo. Stage timers count from the frame that ended the previous stage, before its blocking `Blitter_FadeOut` (15 palette steps, unthrottled, so as long as the machine makes it; instant under wine). Timeline from the intro's start, F = one fade: black 1.5 s → sound, "JANI IMMONEN PRESENTS:" until 4.0 → fade → sound, capsule logo with "A … SERIES GAME..." from 4.1 until 7.5 → fade → sound and the first echo, CAPMAN logo from 7.6 → echoes every 0.7 s while the logo stage lasts (to 11.0: five, at volume 20, 17, 14, 11, 8) → the logo stays a further 1.0 s → fade → main menu. The back buffer is never cleared, so the logo stays through the last stage. Nothing skips the intro. The jingle's volume ignores the sound slider (only "off" silences it). Before the intro, `InitializeGraphics` writes "LOADING" with one more dot per loaded picture.
- **Bug death:** animation 8 runs 64 frames at 12 fps over a 7-frame area; entries 7… point one frame past it, below the sheet. DirectDraw refuses that blit, so the bug vanishes after the debris frame for the remaining ~4.7 s until it respawns.
- **Music:** `Music_Play` always restarts the song and does nothing while the music volume is 0; songs loop. The title song starts when the main menu fades in and when leaving the credits; GET READY starts the game song; level complete, game over and quitting stop it. Raising the music volume from 0 starts the title song.
- **Game state Esc:** in game Esc opens the pause panel (network games: the quit question); in the credits it returns to the menu.

## Network game (phase 6)

- **Menu pages** (DirectPlay in the original):
  - 6 MULTIPLAYER GAME (400×380): CREATE NEW GAME, JOIN EXISTING GAME, GAMETYPE (DEATHMATCH/EATMATCH), GAME NAME, LOCAL PLAYERS (1/2), PLAYER 1 NAME, PLAYER 2 NAME, CHOOSE CUSTOM LEVEL and NETWORK SETTINGS/OPTIONS, at y 60..300. Values are at x 220. The port adds COOPERATIVE as a game type.
  - 5 NETWORK SETTINGS (550×320): CONNECTION TYPE, IP ADDRESS / DOMAIN (an empty address shows "SEARCH GAMES"), CURRENT MODEM, DIAL NUMBER, COM PORT NUMBER, BUGS IN MULTIPLAYER GAME, and DEATHMATCH NEW LEVEL IN ("%d mins", 2..30 in steps of 2, wrapping, default 4). The port keeps the address, bugs and minutes rows, adds a port row, and drops the modem rows.
  - 8 session list (270×500, like the custom level list): "DEATHMATCH GAMES:" or "EATMATCH GAMES:". The original enumerated sessions every 3 s.
  - 9 CURRENT PLAYERS: (340×240, `Menu_DrawWaitStart` 0x40f580). Names are at x 70 from y 60, 20 px apart. At y 200 it shows "PRESS ENTER TO START GAME" for the host or "WAITING FOR GAME TO START.." for the others.
- **Defaults** (`Settings_Defaults`): sound 100, music 20, blood on, deathmatch 4 min, bugs off, 1 local player.
- **Summary panel** (level complete in a network game, panel type 0x13): "SUMMARY OF:", the level name, "WINNER: %s" and "LOSER: %s". `FormatSummary` 0x40acb0 sorts the present players by score (kills or capsules) in ascending order: the winner is the last and the loser the first, and on a tie the higher slot wins. The host sees "PRESS ENTER TO CONTINUE"; the others see "WAITING FOR NEW LEVEL.." and "PRESS ESC TO QUIT GAME".
- **In game:** GET READY shows "LEVEL:" without a number, the host sees "GAME HOST" at (10,570), Esc opens the QUIT GAME ? Y/N panel instead of pausing, and network games do not enter the best scores.
- **5 s timer** (WndProc `WM_TIMER`, re-armed when a panel closes and killed when one opens):
  - Deathmatch, on the host: the counter adds 5 s. "NEW LEVEL..10 SECS" and "NEW LEVEL..5 SECS" are shown before the limit, and at the limit the level is complete.
  - Co-op with bugs: "NEW BUG..10 SECS" at 20 s and "NEW BUG..5 SECS" at 25 s. At 30 s `RecreateBugs` adds a bug of a random type (with the born sound) if there are at most 23, and the counter restarts.
  - The counter is reset when a level is complete, and when a capsule is eaten, but only with blood on (the jump at 0x40caa8 skips the reset otherwise). The port keeps this quirk.
- **Errors:** "Connection Failed !", "Can't join game", "Failed to make connection", "Can't make connection", "Check your network settings", "New Game must have a name"; "CONNECTING..." while joining.

## Checked against the original (phase 8)

- **GET READY** (panel 0x12) closes on Enter or Esc only; the game is frozen behind it.
- **HUD boxes** (`DrawFrameBox` 0x40b830, `CreateFrameBox` with param 3 = 0): whole wall pieces scaled 24→12 by a stretch Blt, which samples source pixels 0, 2, 4, …
- **WinMain** polls `PeekMessage` and runs frames only while the active flag 0x427108 (from `WM_ACTIVATEAPP`) is set. The `-ForceNoSound` and `-Force8Bit` command-line switches exist.
- **Measured speeds:** player 100 px/s, bugs 60 px/s, armed bug ≈115 px/s.
- **Frozen game behind a panel** (`State_PauseMenu` 0x4097c0): when not networked, or for the summary panel 0x13, it clears the screen, blits `g_sfcLevel` at 280,10 (no shake, no bonuses, which `Level_Draw` would add), then `Player_Draw` and `Bug_Draw` (each with its weapon's bullets), and "V 1.01" on the bottom line. Projectiles, blood, explosions and smoke are not drawn. In a network game the other panels run `Game_Frame` behind them.
- **Level complete** (panel 0x13): Enter continues; a custom level starts again with a new random wall colour. **Game over:** the panel opens when the last player's death animation ends; with no best score, Enter returns to the main menu. A blood decal that lands in the same frame may or may not reach the level first, as frame timing decides.
- **Bullets** (`Weapon_ctor` 0x417990 animation table, `Weapon_Fire` 0x417c00): measured lifetimes match the table (5 frames at 8/7/6/5/5/4 fps → pistol 0.625 s, rubber pistol 0.714 s, shotgun 0.833 s, chaingun 1.0 s) at 250 px/s. Bullets start at the player's position + 10. `Player_HandleFire` 0x414720 does not fire while the player faces direction 1 (just spawned).
- **Timers:** `Weapon_Fire`, the bonus spawn in `Level_Update` and the bug decisions test `timeGetTime()` as `since + ms < now`. Under wine the chaingun fires every ~104 ms and bonuses are tried every ~2.002 s. The port's `elapsed()` waits exactly `ms`, since on 60 Hz steps the strict test would always add 16.7 ms.
- **Bonus lifetime:** the age counts frames and is compared with `15 / g_dt` of the current frame (`g_dt` is the frame time from `Timer_Tick` 0x417900, QueryPerformanceCounter). That is 15 s at a steady frame rate, but any slow frame ends the bonus early: under wine, 3–7 s.
- **Panel border colour:** `RandRange(0,2)` over the three wall colours (yellow, red, blue).

## Network conditions (phase 11)

The port's own network code, tested with `tests/test_lag.c` over simulated internet paths (`src/net/lagsim.c`: delay, jitter, loss, bursts, bandwidth caps, stalls, a blackout). Numbers and tables are in `PLAN.md`, phase 11; the findings that shaped the protocol:

- **Inputs:** a remote client sends `C_INPUT` every other step, each carrying the last 16 inputs, so a lost packet costs nothing unless 8 in a row are lost. Sending every step with 8 inputs used 30 kbit/s; at half the packets, 8 inputs lost turns in mobile bursts of loss. The price of the halving is a step (17 ms) of input delay on steady paths.
- **Jitter buffer** (server): the target queue adapts per client, rising after windows in which it ran out twice and falling after calm ones. Only a standing queue is trimmed, and both the trim and the cut of a stale backlog after a stall drop an input identical to the next one first, so a turn or shot is lost only when there is no repeat to drop. Cutting the backlog blindly had lost almost all the turns the buffer lost.
- **Snapshots:** encoded against the newest one the client acknowledged (only what changed; motion only to its owner) and sent 30 times a second to remote clients (every step to a local one). About 150 kbit/s per client fell to 29.
- **Events** (sounds, capsules, mines) ride in the snapshots, numbered, until the client confirms them, instead of a reliable channel: one lost packet used to hold every later event back until ENet resent it (up to 2 s on mobile). Before a new level the unconfirmed ones go reliably, so none is lost or applied twice.
- **Drawing others:** they are drawn as far behind as the newest snapshot lagged at most over the last second, eased in at 90–110% speed. Faster easing only turns a hold into a pause, which looks the same.
- **The simulator itself** first held every packet behind a lost reliable packet's retransmission, which made lossy paths look worse than ENet is; anything tuned before that fix was tuned again.

## Open questions

None left from the comparison. Checked under wine since: dynamite and nuke blast areas and fuses, bug weapons, the player's 'born' frames (0..3 at 8 fps) and the dynamite bang position (x−20, y−20), which had been read from partly garbled decompiler output.

