#!/usr/bin/env python3
"""Decode a shim band dump (boot-arg glband=N) into a PNG and noise statistics.

  herolte-band-image.py band-0.raw out.png [--scale N] [--flip] [--stats]

The file is what eagl.c's band_dump() copied from the top of the display
IOSurface after the GPU had finished and the display had been told (see
gpu/hakios-gl/src/eagl.c): header "HEROBAND", then `rows` rows of `stride`
bytes in the surface's own pixel format. Pull it from the iOS root in TWRP
with tools/herolte-hfs-read.py:

  ANDROID_SERIAL=... tools/herolte-hfs-read.py get \
      /private/var/herolte/band-0.raw band-0.raw
"""
import argparse
import struct
import sys
import zlib

MAGIC = b'HEROBAND'
HEADER = struct.Struct('<8s2Q12I')       # must match band_dump()'s header

# IOSurface four-character codes, little-endian bytes [0..3] per pixel.
CHANNELS = {
    'BGRA': ((2, 1, 0), 4),
    'RGBA': ((0, 1, 2), 4),
    'ARGB': ((1, 2, 3), 4),
    'ABGR': ((3, 2, 1), 4),
    'BGRX': ((2, 1, 0), 4),
    'RGBX': ((0, 1, 2), 4),
    'xRGB': ((1, 2, 3), 4),
    'XBGR': ((3, 2, 1), 4),
}


def fourcc(value):
    # 'BGRA' is 'B' << 24 | 'G' << 16 | 'R' << 8 | 'A': the characters, high byte first.
    b = struct.pack('>I', value)
    return ''.join(chr(c) if 32 <= c < 127 else '.' for c in b)


def png(path, width, height, rgb):
    """A truecolour PNG from `rgb`, a list of rows of (r, g, b) tuples."""
    raw = bytearray()
    for row in rgb:
        raw.append(0)
        for r, g, b in row:
            raw += bytes((r, g, b))

    def chunk(kind, data):
        body = kind + data
        return struct.pack('>I', len(data)) + body + struct.pack('>I', zlib.crc32(body) & 0xffffffff)

    with open(path, 'wb') as fh:
        fh.write(b'\x89PNG\r\n\x1a\n')
        fh.write(chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)))
        fh.write(chunk(b'IDAT', zlib.compress(bytes(raw), 9)))
        fh.write(chunk(b'IEND', b''))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('raw')
    ap.add_argument('png')
    ap.add_argument('--scale', type=int, default=2, help='integer magnification (default 2)')
    ap.add_argument('--flip', action='store_true', help='write the rows bottom-up')
    ap.add_argument('--stats', action='store_true', help='print per-row noise figures')
    args = ap.parse_args()

    data = open(args.raw, 'rb').read()
    if len(data) < HEADER.size:
        sys.exit(f'{args.raw}: too short ({len(data)} bytes)')
    (magic, tick, signature, version, frame, texture, surface, width, height, rows,
     stride, pixel_format, invert, slot, reserved) = HEADER.unpack_from(data)
    if magic != MAGIC:
        sys.exit(f'{args.raw}: not a band dump (magic {magic!r})')
    fmt = fourcc(pixel_format)
    order, bpp = CHANNELS.get(fmt, ((2, 1, 0), 4))
    if stride < width * bpp:
        sys.exit(f'{args.raw}: stride {stride} < width {width} x {bpp}')
    need = stride * rows
    body = data[HEADER.size:HEADER.size + need]
    if len(body) < need:
        print(f'warning: {len(body)} of {need} pixel bytes present; decoding what is there', file=sys.stderr)
        rows = len(body) // stride

    print(f'{args.raw}: frame {frame}, texture {texture}, surface {surface}, {width}x{height}, '
          f'top {rows} rows, stride {stride}, format {fmt} ({pixel_format:#x}), invert {invert}, slot {slot}')
    if fmt not in CHANNELS:
        print(f'warning: unknown pixel format, assuming BGRA', file=sys.stderr)

    scale = max(1, args.scale)
    out = []
    stats = []
    for y in range(rows):
        row = body[y * stride:y * stride + width * bpp]
        px = [tuple(row[x * bpp + c] for c in order) for x in range(width)]
        luma = [0.299 * r + 0.587 * g + 0.114 * b for r, g, b in px]
        mean = sum(luma) / len(luma)
        var = sum((v - mean) ** 2 for v in luma) / len(luma)
        step = sum(abs(luma[i] - luma[i - 1]) for i in range(1, len(luma))) / (len(luma) - 1)
        stats.append((y, mean, var, step))
        big = []
        for r, g, b in px:
            big.extend([(r, g, b)] * scale)
        out.extend([big] * scale)
    if args.flip:
        out.reverse()
    png(args.png, width * scale, rows * scale, out)
    print(f'wrote {args.png}: {width * scale}x{rows * scale}')

    if args.stats:
        print(' row    mean     var  |dx|')
        for y, mean, var, step in stats:
            print(f'{y:4d} {mean:7.2f} {var:7.1f} {step:5.2f}')


if __name__ == '__main__':
    main()
