#!/usr/bin/env python3
"""Turn DOOM1.WAD into the C source file that gets compiled into the sketch.

    python3 tools/make_wad.py [path/to/DOOM1.WAD]

Without an argument the script looks for DOOM1.WAD in the sketch folder. It
writes src/doom/doom_wad_data.c, which is in .gitignore: do not commit it.
Needs only Python 3.6 or later, no packages.

What it does to the WAD:
  - Level geometry is stored the way the engine keeps it in memory (see
    line_t and seg_t in src/doom/r_defs.h), so that it can stay in flash.
  - Sound, music and the status bar and menu graphics are left out.
  - Every lump starts at a multiple of 4 bytes.

The conversion follows GbaWadUtil from the GBADoom project.
"""
import hashlib
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
OUTPUT = os.path.join(ROOT, 'src', 'doom', 'doom_wad_data.c')

SHAREWARE_19 = 'f0cefca49926d00903cf57551d901abe'
MAX_SIZE = 3400 * 1024          # what the 4 MB partition table has room for

MAP_LUMPS = ['THINGS', 'LINEDEFS', 'SIDEDEFS', 'VERTEXES', 'SEGS', 'SSECTORS',
             'NODES', 'SECTORS', 'REJECT', 'BLOCKMAP']

DROP_PREFIXES = ('DS', 'DP', 'D_', 'ST', 'M_', 'WI', 'AMMNUM', 'BRDR_')
DROP_NAMES = {'GENMIDI', 'DMXGUS', 'ENDOOM', 'HELP1', 'HELP2', 'CREDIT'}
KEEP_NAMES = {'WIMAP0'}

FRACBITS = 16
NO_INDEX = 0xffff
ML_TWOSIDED = 4


class WadError(Exception):
    pass


def read_wad(data):
    if len(data) < 12 or data[:4] not in (b'IWAD', b'PWAD'):
        raise WadError('this is not a WAD file')
    if data[:4] == b'PWAD':
        raise WadError('this is an add-on WAD; the game itself (DOOM1.WAD) is needed')
    count, table = struct.unpack_from('<II', data, 4)
    if table + 16 * count > len(data):
        raise WadError('the file is cut off, please download it again')
    lumps = []
    for i in range(count):
        pos, size, name = struct.unpack_from('<II8s', data, table + 16 * i)
        if size and pos + size > len(data):
            raise WadError('the file is cut off, please download it again')
        name = name.split(b'\0')[0].decode('latin-1').upper()
        lumps.append([name, data[pos:pos + size] if size else b''])
    return lumps


def records(data, fmt):
    size = struct.calcsize(fmt)
    return [struct.unpack_from(fmt, data, i) for i in range(0, len(data) - size + 1, size)]


def wad_name(raw):
    return raw.split(b'\0')[0].upper()


def texture_numbers(lumps):
    numbers = {}
    total = 0
    for wanted in ('TEXTURE1', 'TEXTURE2'):
        for name, data in lumps:
            if name == wanted:
                count = struct.unpack_from('<I', data)[0]
                for i in range(count):
                    offset = struct.unpack_from('<I', data, 4 + 4 * i)[0]
                    numbers.setdefault(wad_name(data[offset:offset + 8]), total)
                    total += 1
    if not total:
        raise WadError('the WAD has no wall textures')
    if total > 1023:
        raise WadError('too many wall textures for this engine')
    return numbers


def convert_map(name, parts, textures):
    """parts: lump name -> data. Changes it in place."""
    vertexes = records(parts['VERTEXES'], '<hh')
    lines = records(parts['LINEDEFS'], '<HHHhhHH')
    sides = records(parts['SIDEDEFS'], '<hh8s8s8sh')
    segs = records(parts['SEGS'], '<HHhHhh')
    fix = lambda v: v << FRACBITS

    parts['VERTEXES'] = b''.join(struct.pack('<ii', fix(x), fix(y)) for x, y in vertexes)

    out = []
    flags_of = []
    for number, (v1, v2, flags, special, tag, side0, side1) in enumerate(lines):
        x1, y1 = vertexes[v1]
        x2, y2 = vertexes[v2]
        dx, dy = x2 - x1, y2 - y1
        if side1 == NO_INDEX:
            flags &= ~ML_TWOSIDED
        flags_of.append(flags)
        # slopetype_t: horizontal, vertical, positive, negative
        slope = 1 if dx == 0 else 0 if dy == 0 else 2 if (dx > 0) == (dy > 0) else 3
        out.append(struct.pack(
            '<4iI2i2H4iHhhh',
            fix(x1), fix(y1), fix(x2), fix(y2), number, fix(dx), fix(dy), side0, side1,
            fix(max(y1, y2)), fix(min(y1, y2)), fix(min(x1, x2)), fix(max(x1, x2)),
            flags, special, tag, slope))
    parts['LINEDEFS'] = b''.join(out)

    def texture(raw):
        raw = wad_name(raw)
        return 0 if raw.startswith(b'-') else textures.get(raw, 0)

    parts['SIDEDEFS'] = b''.join(
        struct.pack('<6h', xoff, yoff, texture(top), texture(bottom), texture(mid), sector)
        for xoff, yoff, top, bottom, mid, sector in sides)

    out = []
    for v1, v2, angle, line, side, offset in segs:
        own = lines[line][5 + side]
        other = lines[line][5 + (side ^ 1)]
        front = sides[own][5] if own != NO_INDEX else NO_INDEX
        back = NO_INDEX
        if flags_of[line] & ML_TWOSIDED and other != NO_INDEX:
            back = sides[other][5]
        out.append(struct.pack(
            '<5iI4H', *[fix(c) for c in vertexes[v1] + vertexes[v2]], fix(offset),
            (angle & 0xffff) << 16, own, line, front, back))
    parts['SEGS'] = b''.join(out)


def convert(lumps):
    textures = texture_numbers(lumps)
    names = [name for name, _ in lumps]
    for needed in ('PLAYPAL', 'COLORMAP', 'PNAMES', 'TITLEPIC', 'E1M1', 'S_START', 'F_START'):
        if needed not in names:
            raise WadError('the WAD has no %s lump; use DOOM1.WAD from shareware Doom' % needed)

    out = []
    section = False
    i = 0
    while i < len(lumps):
        name, data = lumps[i]
        if i + 1 < len(lumps) and lumps[i + 1][0] == 'THINGS':
            group = lumps[i + 1:i + 11]
            if [n for n, _ in group] != MAP_LUMPS:
                raise WadError('level %s is incomplete' % name)
            parts = dict(group)
            try:
                convert_map(name, parts, textures)
            except (IndexError, struct.error):
                raise WadError('level %s is damaged' % name)
            out.append((name, b''))
            out += [(n, parts[n]) for n in MAP_LUMPS]
            i += 11
            continue
        i += 1
        if name == 'PNAMES':
            count = struct.unpack_from('<I', data)[0]
            data = data[:4] + b''.join(
                wad_name(data[4 + 8*k:12 + 8*k]).ljust(8, b'\0') for k in range(count))
        elif name in ('S_START', 'P_START', 'F_START'):
            section = True          # sprites, wall patches, floors: keep them all
        elif name in ('S_END', 'P_END', 'F_END'):
            section = False
        elif not section and name not in KEEP_NAMES \
                and (name in DROP_NAMES or name.startswith(DROP_PREFIXES)):
            continue
        out.append((name, data))
    return out


def write_wad(lumps):
    body = bytearray()
    table = bytearray()
    start = 12 + 16 * len(lumps)
    for name, data in lumps:
        table += struct.pack('<II8s', start + len(body), len(data), name.encode('latin-1'))
        body += data
        body += bytes(-len(body) % 4)
    return struct.pack('<4sII', b'IWAD', len(lumps), 12) + bytes(table) + bytes(body)


def c_source(wad):
    # One big string literal: compilers read it far faster than a list of numbers.
    escape = []
    for value in range(256):
        char = chr(value)
        if 32 <= value < 127 and char not in '"\\?' and not char.isdigit():
            escape.append(char)
        else:
            escape.append('\\%03o' % value)
    parts = ['/* Made by tools/make_wad.py from your DOOM1.WAD. Copyrighted game data:\n'
             '   do not commit or publish this file. */\n'
             'const unsigned int doom_wad_size = %d;\n'
             'const unsigned char doom_wad_data[%d] __attribute__((aligned(4))) =\n'
             % (len(wad), len(wad) + 1)]
    for i in range(0, len(wad), 64):
        parts.append('"' + ''.join([escape[b] for b in wad[i:i + 64]]) + '"\n')
    parts.append(';\n')
    return ''.join(parts)


def find_wad():
    for folder in (ROOT, os.getcwd(), HERE):
        for entry in sorted(os.listdir(folder)):
            if entry.lower() == 'doom1.wad':
                return os.path.join(folder, entry)
    raise WadError('DOOM1.WAD not found. Copy it to %s\nor run: python3 tools/make_wad.py '
                   'path/to/DOOM1.WAD' % ROOT)


def main():
    if len(sys.argv) > 2 or sys.argv[1:2] in (['-h'], ['--help']):
        print(__doc__)
        return 0
    try:
        path = sys.argv[1] if len(sys.argv) == 2 else find_wad()
        with open(path, 'rb') as f:
            data = f.read()
        print('Reading %s (%d bytes)' % (path, len(data)))
        if hashlib.md5(data).hexdigest() != SHAREWARE_19:
            print('Note: this is not the v1.9 shareware DOOM1.WAD this port was tested with.')
        lumps = convert(read_wad(data))
        wad = write_wad(lumps)
        if len(wad) > MAX_SIZE:
            raise WadError('%d bytes of game data do not fit in flash (limit %d); use the '
                           'shareware DOOM1.WAD' % (len(wad), MAX_SIZE))
        with open(OUTPUT, 'w', newline='\n') as f:
            f.write(c_source(wad))
    except (WadError, OSError) as error:
        print('Error: %s' % error, file=sys.stderr)
        return 1
    print('Wrote %s (%d bytes of game data)' % (OUTPUT, len(wad)))
    print('Now upload the sketch from Arduino IDE.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
