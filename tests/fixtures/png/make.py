# Writes tests/fixtures/png/: five small pictures, each written every way PNG allows, plus a
# truth for each saved by Pillow as a plain 8-bit, non-interlaced PNG. Run from the repository
# root as `python3 tests/fixtures/png/make.py tests/fixtures/png`; it checks every file it writes
# against Pillow (or, for the two tRNS files Pillow misreads, ImageMagick) before it finishes.
import struct, sys, zlib
import numpy as np
from PIL import Image

out = sys.argv[1]
W, H = 19, 13  # odd both ways: every Adam7 pass is partial, and low depths end mid-byte

def chunk(tag, body):
    return struct.pack('>I', len(body)) + tag + body + struct.pack('>I', zlib.crc32(tag + body) & 0xffffffff)

def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc: return a
    if pb <= pc: return b
    return c

def filter_row(kind, row, prev, unit):
    out = bytearray()
    for i, v in enumerate(row):
        left = row[i - unit] if i >= unit else 0
        up = prev[i]
        ul = prev[i - unit] if i >= unit else 0
        pred = [0, left, up, (left + up) // 2, paeth(left, up, ul)][kind]
        out.append((v - pred) & 255)
    return bytes(out)

def pack_row(samples, depth):
    # samples: flat list of ints for one row
    if depth == 8: return bytes(samples)
    if depth == 16: return b''.join(struct.pack('>H', s) for s in samples)
    out = bytearray(); acc = 0; n = 0
    for s in samples:
        acc = (acc << depth) | s; n += depth
        if n == 8: out.append(acc); acc = 0; n = 0
    if n: out.append(acc << (8 - n))
    return bytes(out)

ADAM7 = [(0,0,8,8),(4,0,8,8),(0,4,4,8),(2,0,4,4),(0,2,2,4),(1,0,2,2),(0,1,1,2)]

def write_png(path, samples, colour, depth, interlace=False, palette=None, trns=None):
    # samples: H x W x channels int array at the file's own depth
    ch = samples.shape[2]
    bpp = ch * depth
    unit = max(1, bpp // 8)
    raw = bytearray(); row_no = 0
    passes = ADAM7 if interlace else [(0, 0, 1, 1)]
    for (x0, y0, dx, dy) in passes:
        xs = list(range(x0, W, dx)); ys = list(range(y0, H, dy))
        if not xs or not ys: continue
        prev = bytes(len(pack_row([0] * (len(xs) * ch), depth)))
        for y in ys:
            row = pack_row([int(v) for x in xs for v in samples[y, x]], depth)
            kind = row_no % 5  # every filter, in turn, so a decoder must have all five
            raw.append(kind); raw += filter_row(kind, row, prev, unit)
            prev = row; row_no += 1
    data = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', W, H, depth, colour, 0, 0, 1 if interlace else 0))
    if palette is not None: data += chunk(b'PLTE', bytes(palette))
    if trns is not None: data += chunk(b'tRNS', bytes(trns))
    z = zlib.compress(bytes(raw), 9)
    data += chunk(b'IDAT', z[:len(z) // 2]) + chunk(b'IDAT', z[len(z) // 2:])  # two IDATs: they are one stream
    data += chunk(b'IEND', b'')
    open(f'{out}/{path}', 'wb').write(data)

def wide(v):
    # an 8-bit value as 16 bits whose low byte is NOT the high byte again (v * 257 would be), so a
    # decoder that kept the wrong byte gets a different picture rather than the same one
    return v * 256 + (v * 7 + 13) % 256

def check_magick(path, expected):
    # Pillow compares a low-depth grey tRNS against the sample after scaling it, and so misses;
    # ImageMagick reads it as the spec says, so it is the referee for that one file.
    import subprocess
    raw = subprocess.run(['magick', f'{out}/{path}', '-depth', '8', 'rgba:-'], capture_output=True, check=True).stdout
    got = np.frombuffer(raw, np.uint8).reshape(H, W, 4)
    assert (got == expected).all(), path

def check_magick16(path, expected):
    # Pillow also compares a 16-bit truecolour tRNS after cutting the samples to 8 bits; this one is
    # refereed at 16 bits, where ImageMagick's own scaling cannot blur the comparison
    import subprocess
    raw = subprocess.run(['magick', f'{out}/{path}', '-depth', '16', 'rgba:-'], capture_output=True, check=True).stdout
    got = np.frombuffer(raw, '<u2').reshape(H, W, 4)  # ImageMagick writes raw 16-bit little-endian
    assert (got == expected).all(), path

def check(path, expected, mode):
    im = Image.open(f'{out}/{path}')
    # Pillow reads 16-bit grey as 'I;16' and clips it on conversion; the top byte is the 8-bit value
    got = (np.asarray(im) >> 8).astype(np.uint8) if im.mode.startswith('I') else np.asarray(im.convert(mode))
    if mode != 'L' and expected.ndim == 2: expected = np.stack([expected] * len(mode), axis=2)
    assert got.shape == expected.shape and (got == expected).all(), path

yy, xx = np.mgrid[0:H, 0:W]

# ---- colours: four of them, so a 2-bit palette holds the picture exactly
colours = np.array([[230, 40, 40], [30, 180, 60], [40, 60, 220], [255, 255, 255]])
index = ((xx // 3 + yy // 2) % 3).astype(int)
index[xx == (yy * 3) // 2] = 3
rgb = colours[index]
Image.fromarray(rgb.astype(np.uint8)).save(f'{out}/colours.png')
palette = colours.flatten().tolist()
for depth, interlace in [(2, False), (4, False), (8, False), (8, True), (2, True)]:
    name = f'colours-palette{depth}{"-adam7" if interlace else ""}.png'
    write_png(name, index[:, :, None], 3, depth, interlace, palette=palette)
    check(name, rgb, 'RGB')
for interlace in [False, True]:
    name = f'colours-rgb8{"-adam7" if interlace else ""}.png'
    write_png(name, rgb, 2, 8, interlace); check(name, rgb, 'RGB')
    name = f'colours-rgb16{"-adam7" if interlace else ""}.png'
    write_png(name, wide(rgb), 2, 16, interlace); check(name, rgb, 'RGB')

# transparency: blue is see-through, given three ways, against one RGBA truth
rgba = np.concatenate([rgb, np.where(index == 2, 0, 255)[:, :, None]], axis=2)
Image.fromarray(rgba.astype(np.uint8)).save(f'{out}/colours-clear.png')
write_png('colours-palette8-trns.png', index[:, :, None], 3, 8, palette=palette, trns=[255, 255, 0])
check('colours-palette8-trns.png', rgba, 'RGBA')
write_png('colours-rgb8-trns.png', rgb, 2, 8, trns=struct.pack('>HHH', 40, 60, 220))
check('colours-rgb8-trns.png', rgba, 'RGBA')
# At 16 bits the tRNS colour is matched on all sixteen: half the blue pixels are nudged by one in
# their low byte, which keeps their top byte -- so a decoder that compared after cutting to 8 bits
# (Pillow does) would clear them too. They stay opaque in this family's own truth.
near = (index == 2) & ((xx + yy) % 2 == 0)
samples16 = wide(rgb) + np.where(near, 1, 0)[:, :, None] * np.array([1, 0, 0])
rgba16 = np.concatenate([rgb, np.where((index == 2) & ~near, 0, 255)[:, :, None]], axis=2)
Image.fromarray(rgba16.astype(np.uint8)).save(f'{out}/colours-clear16.png')
write_png('colours-rgb16-trns.png', samples16, 2, 16, trns=struct.pack('>HHH', wide(40), wide(60), wide(220)))
check_magick16('colours-rgb16-trns.png', np.concatenate([samples16, rgba16[:, :, 3:] * 257], axis=2))
alpha = ((xx * 13 + yy * 7) % 256)
rgba_soft = np.concatenate([rgb, alpha[:, :, None]], axis=2)
Image.fromarray(rgba_soft.astype(np.uint8)).save(f'{out}/colours-alpha.png')
write_png('colours-rgba16.png', wide(rgba_soft), 6, 16); check('colours-rgba16.png', rgba_soft, 'RGBA')
write_png('colours-rgba8-adam7.png', rgba_soft, 6, 8, True); check('colours-rgba8-adam7.png', rgba_soft, 'RGBA')

# ---- greys: four levels, so 2, 4, 8 and 16 bits all hold the picture exactly
level = (xx + yy * 2) % 4
grey = level * 85
Image.fromarray(grey.astype(np.uint8)).save(f'{out}/greys.png')
for depth, scale in [(2, 1), (4, 5), (8, 85)]:
    name = f'greys-grey{depth}.png'
    write_png(name, (level * scale)[:, :, None], 0, depth); check(name, grey, 'L')
write_png('greys-grey16.png', wide(grey)[:, :, None], 0, 16); check('greys-grey16.png', grey, 'L')
write_png('greys-grey4-adam7.png', (level * 5)[:, :, None], 0, 4, True); check('greys-grey4-adam7.png', grey, 'L')
ink = ((xx + yy) % 2) * 255
Image.fromarray(ink.astype(np.uint8)).save(f'{out}/checks.png')
write_png('checks-grey1.png', (ink // 255)[:, :, None], 0, 1); check('checks-grey1.png', ink, 'L')
write_png('checks-grey1-adam7.png', (ink // 255)[:, :, None], 0, 1, True); check('checks-grey1-adam7.png', ink, 'L')

# grey with alpha, two ways, and grey with one level made transparent by tRNS
la = np.stack([grey, grey, grey, alpha], axis=2)
Image.fromarray(la.astype(np.uint8)).save(f'{out}/greys-alpha.png')
write_png('greys-greyalpha8.png', np.stack([grey, alpha], axis=2), 4, 8); check('greys-greyalpha8.png', la, 'RGBA')
write_png('greys-greyalpha16.png', wide(np.stack([grey, alpha], axis=2)), 4, 16); check('greys-greyalpha16.png', la, 'RGBA')
write_png('greys-greyalpha8-adam7.png', np.stack([grey, alpha], axis=2), 4, 8, True)
check('greys-greyalpha8-adam7.png', la, 'RGBA')
clear = np.stack([grey, grey, grey, np.where(level == 1, 0, 255)], axis=2)
Image.fromarray(clear.astype(np.uint8)).save(f'{out}/greys-clear.png')
write_png('greys-grey2-trns.png', level[:, :, None], 0, 2, trns=struct.pack('>H', 1))
check_magick('greys-grey2-trns.png', clear)
print('ok')
