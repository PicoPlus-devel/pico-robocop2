#!/usr/bin/env python3
"""Writes robocop2/r2_deco146_table.h, the DECO 146's read table, from MAME.

    tools/mkdeco146.py /path/to/mame/src/mame/dataeast/deco146.cpp [commit] > robocop2/r2_deco146_table.h

MAME's port_table has, per read address (offset / 2), the RAM word (byte
offset) or input port it returns, the input nibble each output nibble comes
from with its rotation (NIBxRy, or BLANK_), and whether the XOR and the mask
(NAND) registers apply. The table here codes each nibble as 0 (blank) or
1 + 4 * nibble + rotation, the way robocop2/r2_deco146.c reads it, and the
two flags as bit 0 (XOR) and bit 1 (NAND). `commit` is the MAME commit the
file comes from, for the header (ea0662dec1316990a89ded890d4f6a11bb24797e for
the table in the repository).
"""
import re
import sys

PORTS = {'INPUT_PORT_A': -1, 'INPUT_PORT_B': -2, 'INPUT_PORT_C': -3}


def nibble_code(tok):
    if tok == 'BLANK_':
        return 0
    m = re.fullmatch(r'NIB([0-3])(?:R([1-3])|__)', tok)
    if not m:
        sys.exit(f'unknown nibble {tok}')
    return 1 + 4 * int(m.group(1)) + int(m.group(2) or 0)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    src = open(sys.argv[1]).read()
    commit = sys.argv[2] if len(sys.argv) > 2 else 'unknown'
    body = src[src.index('port_table[] = {'):]
    body = body[:body.index('};')]
    rows = re.findall(r'\{\s*([^,{]+?)\s*,\s*\{([^}]*)\}\s*,\s*([01])\s*,\s*([01])\s*\}', body)
    if len(rows) != 1024:
        sys.exit(f'{len(rows)} entries, expected 1024')
    out = ['/* Generated from the port table of MAME\'s src/mame/dataeast/deco146.cpp (MAME',
           f' * commit {commit}; license BSD-3-Clause,',
           ' * copyright-holders David Haywood, Charles MacDonald) - do not edit.',
           ' * Per read address (its offset / 2): the RAM word (byte offset) or input',
           ' * port (-1 A, -2 B, -3 C) it returns, the code of each input nibble\'s',
           ' * place in the output (r2_deco146.c), and bit 0 xor, bit 1 nand. */',
           'static const r2_d146_entry_t d146_table[1024] = {']
    for loc, nibs, xor, nand in rows:
        loc = PORTS[loc] if loc in PORTS else int(loc, 0)
        codes = [nibble_code(t.strip()) for t in nibs.split(',') if t.strip()]  # one row ends in a comma
        if len(codes) != 4:
            sys.exit(f'bad nibbles {nibs}')
        out.append('    {%d, {%s}, %d},' % (loc, ', '.join(map(str, codes)), int(xor) | int(nand) << 1))
    out.append('};')
    print('\n'.join(out))


if __name__ == '__main__':
    main()
