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
