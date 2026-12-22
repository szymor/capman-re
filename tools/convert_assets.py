#!/usr/bin/env python3
"""Convert the original Capman 1.01 data files into the open formats used by the port.

Usage: tools/convert_assets.py <original-capman-dir> <assets-out-dir>

Needs Python 3 and Pillow. Formats are documented in docs/formats.md.
Outputs:
  gfx/<name>.png      RGBA sprite sheets (RGB565 -> RGB888, colour key 0 -> alpha 0)
  sfx/**/<name>.wav   16-bit signed PCM mono 44100 Hz (decoded from mu-law)
  music/<name>.s3m    ScreamTracker 3 modules (copied unchanged)
  levels/*.txt        levels in the port's text format (UTF-8, walls as box-drawing pieces)
"""
import os
import struct
import sys
import wave

from PIL import Image

LEV_W, LEV_H = 21, 24
LEV_SIZE = 612

# Wall piece index by neighbour mask (U=1, R=2, D=4, L=8), used to auto-tile '#' walls in new
# levels. The original levels pick pieces by hand (not always matching the neighbours), so
# converted levels store the exact piece as a box-drawing character instead.
WALL_BY_MASK = {
    0b0110: 1,   # top-left corner      (R, D)
    0b1010: 2,   # horizontal           (R, L)
    0b1100: 3,   # top-right corner     (D, L)
    0b0101: 4,   # vertical             (U, D)
    0b1001: 5,   # bottom-right corner  (U, L)
    0b0011: 6,   # bottom-left corner   (U, R)
    0b0100: 7,   # top end cap          (D)
    0b1000: 8,   # right end cap        (L)
    0b0001: 9,   # bottom end cap       (U)
    0b0010: 10,  # left end cap         (R)
    0b1011: 11,  # T pointing up        (U, R, L)
    0b0111: 12,  # T pointing right     (U, R, D)
    0b1110: 13,  # T pointing down      (R, D, L)
    0b1101: 14,  # T pointing left      (U, D, L)
    0b1111: 15,  # cross
}

# Box-drawing character for wall pieces 1..15 (end caps use the half-line characters,
# pointing towards the wall they attach to).
WALL_CHARS = '┌─┐│┘└╷╴╵╶┴├┬┤┼'
assert all(WALL_CHARS[WALL_BY_MASK[m] - 1] for m in WALL_BY_MASK)

TILE_EMPTY, TILE_CAPSULE, TILE_MINE = 0x00, 0x10, 0x14
CHAR_BY_TILE = {TILE_EMPTY: ' ', TILE_CAPSULE: '.', TILE_MINE: 'm'}
for _i, _c in enumerate(WALL_CHARS):
    CHAR_BY_TILE[_i + 1] = _c


def die(msg):
    sys.exit('convert_assets: ' + msg)


def ensure_dir(path):
    os.makedirs(path, exist_ok=True)


# ---------------------------------------------------------------- graphics

def rgb565_to_rgba(v):
    r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
    if v == 0:
        return (0, 0, 0, 0)
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2), 255)


def convert_graphics(src, out):
    data = open(os.path.join(src, 'graphs.dat'), 'rb').read()
    count, pos = data[0], 1
    ensure_dir(out)
    for _ in range(count):
        name = data[pos + 1:pos + 16].split(b'\0')[0].decode('ascii')
        w, h = struct.unpack_from('<HH', data, pos + 16)
        pixels = struct.unpack_from('<%dH' % (w * h), data, pos + 24)
        pos += 24 + 2 * w * h
        img = Image.new('RGBA', (w, h))
        img.putdata([rgb565_to_rgba(v) for v in pixels])
        img.save(os.path.join(out, name + '.png'), optimize=True)
        print('gfx   %-12s %dx%d' % (name, w, h))
    if pos != len(data):
        die('graphs.dat: %d trailing bytes' % (len(data) - pos))


# ---------------------------------------------------------------- sound

def ulaw_decode(u):
    u = ~u & 0xFF
    sign, exponent, mantissa = u & 0x80, (u >> 4) & 7, u & 0x0F
    x = (((mantissa << 3) + 0x84) << exponent) - 0x84
    return -x if sign else x


ULAW_TABLE = [ulaw_decode(i) for i in range(256)]


def convert_sounds(src, out):
    root = os.path.join(src, 'sounds')
    for dirpath, _, files in os.walk(root):
        for f in sorted(files):
            if not f.endswith('.dat'):
                continue
            rel = os.path.relpath(os.path.join(dirpath, f), root)
            raw = open(os.path.join(dirpath, f), 'rb').read()
            pcm = struct.pack('<%dh' % len(raw), *(ULAW_TABLE[b] for b in raw))
            dst = os.path.join(out, rel[:-4] + '.wav')
            ensure_dir(os.path.dirname(dst))
            with wave.open(dst, 'wb') as w:
                w.setnchannels(1)
                w.setsampwidth(2)
                w.setframerate(44100)
                w.writeframes(pcm)
            print('sfx   %s (%d samples)' % (rel, len(raw)))


def convert_music(src, out):
    ensure_dir(out)
    for f in sorted(os.listdir(os.path.join(src, 'music'))):
        raw = open(os.path.join(src, 'music', f), 'rb').read()
        if raw[0x2C:0x30] != b'SCRM':
            die('music/%s is not an S3M module' % f)
        open(os.path.join(out, f[:-4] + '.s3m'), 'wb').write(raw)
        print('music %s' % f)


# ---------------------------------------------------------------- levels

def autotile(grid, w, h, strict=True):
    """Return the wall piece index for every wall cell ('#') of a list-of-strings grid."""
    def is_wall(x, y):
        return 0 <= x < w and 0 <= y < h and grid[y][x] == '#'
    pieces = {}
    for y in range(h):
        for x in range(w):
            if grid[y][x] != '#':
                continue
            mask = (is_wall(x, y - 1) * 1 | is_wall(x + 1, y) * 2 |
                    is_wall(x, y + 1) * 4 | is_wall(x - 1, y) * 8)
            if mask not in WALL_BY_MASK:
                if not strict:
                    continue
                raise ValueError('isolated wall at %d,%d' % (x, y))
            pieces[(x, y)] = WALL_BY_MASK[mask]
    return pieces


def fmt_points(points):
    return '  '.join('%d,%d' % p for p in points)


def convert_level(path, dst):
    raw = open(path, 'rb').read()
    if len(raw) != LEV_SIZE:
        die('%s: expected %d bytes, got %d' % (path, LEV_SIZE, len(raw)))
    tiles = raw[:LEV_W * LEV_H]
    ints = struct.unpack_from('<18i', raw, LEV_W * LEV_H)
    points = [(ints[i], ints[i + 1]) for i in range(0, 18, 2)]
    starts, nest, bonus = points[0:4], points[4], points[5:9]
    red, yellow, blue = raw[576:579]   # file order (level +6, +4, +5 in the game)
    name = raw[579:].split(b'\0')[0].decode('latin-1')

    grid = []
    for y in range(LEV_H):
        row = ''
        for x in range(LEV_W):
            t = tiles[y * LEV_W + x]
            if t in CHAR_BY_TILE:
                row += CHAR_BY_TILE[t]
            else:
                die('%s: unknown tile 0x%02x at %d,%d' % (path, t, x, y))
        grid.append(row)

    # Report where hand-picked pieces differ from auto-tiling (informational).
    walls = [''.join('#' if c in WALL_CHARS else c for c in row) for row in grid]
    diffs = sum(1 for (x, y), piece in autotile(walls, LEV_W, LEV_H, strict=False).items()
                if tiles[y * LEV_W + x] != piece)

    with open(dst, 'w', encoding='utf-8') as f:
        f.write('# Capman level, converted from %s\n' % os.path.basename(path))
        f.write('name = %s\n' % name)
        f.write('size = %d %d\n' % (LEV_W, LEV_H))
        f.write('bugs_yellow = %d\nbugs_red = %d\nbugs_blue = %d\n' % (yellow, red, blue))
        f.write('player_starts = %s\n' % fmt_points(starts))
        f.write('bug_nest = %d,%d\n' % nest)
        f.write('bonus_spawns = %s\n' % fmt_points(bonus))
        f.write('map:\n')
        for row in grid:
            f.write('|%s|\n' % row)
    return '%s (%d hand-picked wall pieces)' % (name, diffs)


def convert_levels(src, out):
    ensure_dir(out)
    for i in range(1, 100):
        path = os.path.join(src, 'levels', 'level%d.lev' % i)
        if not os.path.exists(path):
            break
        name = convert_level(path, os.path.join(out, 'level%02d.txt' % i))
        print('level %2d %s' % (i, name))
    custom = os.path.join(src, 'custom levels')
    for f in sorted(os.listdir(custom)):
        if f.endswith('.lev'):
            name = convert_level(os.path.join(custom, f),
                                 os.path.join(out, 'custom_' + f[:-4].lower() + '.txt'))
            print('level %s %s' % (f, name))


def main():
    if len(sys.argv) != 3:
        die(__doc__)
    src, out = sys.argv[1], sys.argv[2]
    convert_graphics(src, os.path.join(out, 'gfx'))
    convert_sounds(src, os.path.join(out, 'sfx'))
    convert_music(src, os.path.join(out, 'music'))
    convert_levels(src, os.path.join(out, 'levels'))


if __name__ == '__main__':
    main()
