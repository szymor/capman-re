# Data formats

## Original Capman 1.01 formats

These are the formats `tools/convert_assets.py` reads. All integers are little-endian. Addresses like `FUN_0040bf50` refer to the Ghidra analysis of `Capman.exe` (image base 0x400000).

### `graphs.dat`: sprite sheets

```
u8      count                    // 11
repeat count:
  u8    index                    // 0..10, in order
  char  name[15]                 // NUL-terminated; leftover bytes are garbage
  u16   width
  u16   height
  u32   unused                   // a stale pointer
  u16   pixels[width*height]     // RGB565, row-major, top-down
```

The colour key is pixel value `0` (pure black). `SetColorKey(DDCKEY_SRCBLT, 0)` is set on every sprite surface (`FUN_00401b30(surface, 0)`).

| idx | name | size | contents |
|---|---|---|---|
| 0 | bigbang | 512×384 | nuke explosion frames |
| 1 | capsulelogo | 200×42 | "Capsule" series logo |
| 2 | background | 400×300 | menu background |
| 3 | logo | 480×120 | CAPMAN title logo |
| 4 | tiles | 456×72 | 19 tiles × 3 wall colours (rows: yellow, red, blue), 24×24 |
| 5 | player | 288×384 | player frames, 24×24, 12 columns × 16 rows |
| 6 | font | 384×42 | ASCII 32..127, 3 rows × 32 glyphs of 12×14 |
| 7 | yellowbugs | 240×144 | 24×24 frames, 10 × 6 |
| 8 | redbugs | 240×144 | 24×24 frames, 10 × 6 |
| 9 | bluebugs | 240×144 | 24×24 frames, 10 × 6 |
| 10 | weapons | 240×144 | pickups, dynamite, mines, explosions, smoke, blood; 24×24 |

Tiles sheet columns: 0 floor, 1–15 wall pieces, 16 capsule, 17 and 18 (to be identified: dark grey and red marks).

### `palette.dat`

A 1×1 8-bit Windows BMP whose only purpose is to carry a 256-colour palette for the 8-bit display mode. The graphics are stored in 16-bit, so the port does not need this file.

### `sounds/**/*.dat`: sound effects

Headerless **μ-law, mono**, loaded with `MIDASloadRawSample(file, 7 /* MIDAS_SAMPLE_ULAW_MONO */, 0)` and played at **44100 Hz** (`MIDASplaySample(..., 0xAC44, volume, 0)`). The audio is set up with `MIDASsetOption(MIDAS_OPTION_MIXRATE, 44100)` and 24 channels.

### `music/*.dat`

Plain ScreamTracker 3 modules (`SCRM` at offset 0x2C): `titlesong`, `gamesong`, `credits`.

### `levels/levelN.lev`, `custom levels/*.lev`: 612 bytes

Read in one block into the level object at `this+0x0C` (`FUN_0040be50`).

| offset | type | meaning |
|---|---|---|
| 0 | `u8 tiles[24][21]` | row-major, 21 columns × 24 rows of 24×24 px (504×576 px, drawn at screen (280, 10) in 800×600) |
| 504 | `i32 x, y` × 4 | player start cells, players 1–4 |
| 536 | `i32 x, y` | bug nest cell (where bugs are born) |
| 544 | `i32 x, y` × 4 | bonus spawn cells; every 2000 ms a random one gets a random bonus of 9 types (`FUN_0040c240`) |
| 576 | `u8` × 3 | bug counts: **red, yellow, blue** (copied to level `+6`, `+4`, `+5`; the sum goes to `+8`; `CreateBugs` 0x409cd0) |
| 579 | `char name[33]` | level name, NUL-terminated |

A point of `(0, 0)` means "unused" (the code checks `x != 0 && y != 0`).

Tile codes:

| code | meaning |
|---|---|
| 0x00 | empty floor |
| 0x01–0x0F | wall piece (tiles sheet column = code; row = wall colour, picked at random per level load) |
| 0x10 | floor with a capsule (counted at level `+0x274`; removed in Deathmatch, `DAT_004297f0 == 2`) |
| 0x14 | floor with a pre-placed mine (most likely); drawn from `weapons` at (216, 120) |

Wall pieces are the 15 neighbour combinations: 1 `┌`, 2 `─`, 3 `┐`, 4 `│`, 5 `┘`, 6 `└`, 7 `╷` (top cap), 8 `╴` (right cap), 9 `╵` (bottom cap), 10 `╶` (left cap), 11 `┴`, 12 `├`, 13 `┬`, 14 `┤`, 15 `┼`. Gaps in the outer wall are tunnels. The original levels sometimes pick pieces by hand, against what the neighbours would give.

## Port formats (`assets/`)

| path | format |
|---|---|
| `gfx/<name>.png` | RGBA PNG. RGB565 is expanded with bit replication; colour key 0 becomes alpha 0. |
| `sfx/**/<name>.wav` | WAV, 16-bit signed PCM, mono, 44100 Hz (μ-law decoded). |
| `music/<name>.s3m` | The original S3M modules, unchanged. |
| `levels/*.txt` | Text levels, see below. |

### Level text format (UTF-8)

```
# comment
name = Capman
size = 21 24                          # columns rows
bugs_yellow = 1                       # bug counts per colour
bugs_red = 1
bugs_blue = 1
player_starts = 1,22  19,1  1,1  19,22
bug_nest = 10,10
bonus_spawns = 1,10  19,10  5,11  15,11
wall_color = random                   # optional: random (default), yellow, red, blue
map:
|┌───────────────────┐|
|│...................│|
...
```

- Header lines are `key = value`; `#` starts a comment. The header ends at `map:`.
- Each map row is wrapped in `|…|`, so trailing spaces survive editors. There must be exactly `rows` rows of `columns` characters.
- Cells: ` ` empty floor, `.` capsule, `m` mine, box-drawing characters for exact wall pieces, and `#` for a wall auto-tiled from its four neighbours (convenient for new levels).
- Coordinates are `x,y` cells, origin top-left. `0,0` means unused.
- Size: 24 rows (fixed), 1 to 32 columns. Narrower levels are drawn centred in the playfield area.
