#!al
# Generator for the GB18030 mapping tables used by the native codec module.
#
# The tables are derived from a host-authority dump of the GB18030 codec
# (Python ships a complete, normative implementation; ALang itself cannot
# bootstrap one). The dump file is environment input and is NOT committed,
# exactly like the Unicode UCD files the lang/common table generator
# consumes.
#
# Input (not committed): a text dump with one mapping per line,
#   "<gb_hex> <cp_hex>"
# where gb_hex is the GB18030 byte sequence (2 or 4 bytes) and cp_hex is
# the decoded Unicode code point. Unmapped sequences are simply absent
# (their decode fails on the host). Surrogate results are filtered at
# derivation time.
#
# Bootstrap the dump on a POSIX host with a complete Python 3:
#   python3 - > /tmp/gb18030_dump.txt <<'PY'
#   for lead in range(0x81, 0xFF):
#       for tr in list(range(0x40, 0x7F)) + list(range(0x80, 0xFF)):
#           try:
#               cp = bytes([lead, tr]).decode('gb18030')
#               print("%02x%02x 0x%x" % (lead, tr, ord(cp)))
#           except Exception:
#               pass
#   for idx in range(126*10*126*10):
#       b = bytes([0x81 + idx//12600, 0x30 + (idx//1260) % 10,
#                  0x81 + (idx//10) % 126, 0x30 + idx % 10])
#       try:
#           cp = b.decode('gb18030')
#           print("%s 0x%x" % (b.hex(), ord(cp)))
#       except Exception:
#           pass
#   PY
#
# Output (committed, generated):
#   modules/codec/gb18030_tables.h
#     GBK_TO_UNICODE[23940]      two-byte space (index = (lead-0x81)*190
#                                + trailIdx; trail walks 0x40..0x7E then
#                                0x80..0xFE), 0 = unmapped
#     GB18030_RANGE_LIN/CP/LEN   four-byte linear ranges (consecutive
#                                linear-index -> consecutive-codepoint
#                                runs; the astral plane falls out as one
#                                contiguous run)
#
# Usage:
#   output/bin/al modules/codec/gen_gb18030_tables.al <dump_file> modules/codec
#
# The single-byte 0x80 (U+20AC euro) mapping is a fixed GB18030 constant
# and lives in the codec module, not in these tables.

import fs
import sys

function Die(msg) {
    <: %"generator error: {msg}\n"
    assert(false, msg)
}

# Trail byte -> its slot inside one lead's 190-entry row (0x7F excluded).
function TrailIdx(tr) {
    if tr <= 0x7E {
        return tr - 0x40
    }
    # 0x80..0xFE occupies slots 63..189; an 0x81 bias collided trail 0x80
    # with trail 0x7E's slot and dropped one mapping from both directions.
    return 63 + (tr - 0x80)
}

# Linear index of a four-byte sequence (GB18030 spec formula).
function LinIdx(b) {
    return ((b[0] - 0x81) * 10 + (b[1] - 0x30)) * 1260 +
        (b[2] - 0x81) * 10 + (b[3] - 0x30)
}

function HexNibble(c) {
    if c >= "0" && c <= "9" {
        return c.byte(0) - 48
    }
    if c >= "a" && c <= "f" {
        return c.byte(0) - 87
    }
    if c >= "A" && c <= "F" {
        return c.byte(0) - 55
    }
    Die("bad hex digit: " + c)
    return 0
}

# Parse one hex byte pair like "d6" -> 214.
function HexByte(s) {
    return HexNibble(s[0]) * 16 + HexNibble(s[1])
}

# Format one uint16 as exactly four uppercase hex digits.
function Hex4(n) {
    digits = "0123456789ABCDEF"
    return "" + digits[int(n / 4096) % 16] + digits[int(n / 256) % 16] +
        digits[int(n / 16) % 16] + digits[n % 16]
}

function main(argv) {
    # sys.argv[0] is the script path; user args start at 1.
    if argv.len < 3 {
        Die("usage: gen_gb18030_tables.al <dump_file> <out_dir>")
    }
    dumpPath = argv[1]
    outDir = argv[2]

    gbk = []
    i = 0
    while i < 23940 {
        gbk.append(0)
        i += 1
    }
    # Four-byte mappings as parallel arrays [lin0, cp0, lin1, cp1, ...],
    # kept sorted by linear index (the dump walk is ascending already).
    lin = []
    cp = []

    f = fs.open(dumpPath, "r")
    lines = 0
    while true {
        row = f.readLine(false)
        if row == void {
            break
        }
        row = row.trim()
        if row == "" || row[0] == "#" {
            continue
        }
        parts = row.split(" ")
        if parts.len != 2 {
            Die("bad dump line: " + row)
        }
        hexBytes = parts[0]
        cpVal = int(parts[1])
        if hexBytes.len == 4 {
            lead = HexByte(hexBytes[0] + hexBytes[1])
            trail = HexByte(hexBytes[2] + hexBytes[3])
            idx = (lead - 0x81) * 190 + TrailIdx(trail)
            if idx < 0 || idx >= 23940 {
                Die("two-byte index out of range: " + row)
            }
            if cpVal >= 0x10000 {
                Die("two-byte mapping above the BMP: " + row)
            }
            gbk[idx] = cpVal
        } elif hexBytes.len == 8 {
            b = [HexByte(hexBytes[0] + hexBytes[1]),
                HexByte(hexBytes[2] + hexBytes[3]),
                HexByte(hexBytes[4] + hexBytes[5]),
                HexByte(hexBytes[6] + hexBytes[7])]
            idx = LinIdx(b)
            if cpVal >= 0xD800 && cpVal <= 0xDFFF {
                continue
            }
            if cpVal == 0 {
                Die("zero code point mapping: " + row)
            }
            if lin.len > 0 && idx <= lin[lin.len - 1] {
                Die("four-byte dump not ascending: " + row)
            }
            lin.append(idx)
            cp.append(cpVal)
        } else {
            Die("bad unit size in dump line: " + row)
        }
        lines += 1
    }
    f.close()
    if lines == 0 {
        Die("dump file has no mappings: " + dumpPath)
    }

    # Collapse the sorted (lin, cp) pairs into runs of consecutive index
    # and consecutive code point. Surrogates were dropped above, so they
    # break runs naturally.
    rLin = []
    rCp = []
    rLen = []
    i = 0
    while i < lin.len {
        start = i
        while i + 1 < lin.len && lin[i + 1] == lin[i] + 1 &&
            cp[i + 1] == cp[i] + 1 {
            i += 1
        }
        rLin.append(lin[start])
        rCp.append(cp[start])
        rLen.append(i - start + 1)
        i += 1
    }

    # Reverse table for encoding: (cp, two-byte code) pairs sorted by cp.
    # Encoded as cp*0x10000 + code so a plain int sort orders by cp.
    rev = []
    i = 0
    while i < 23940 {
        if gbk[i] != 0 {
            lead = 0x81 + int(i / 190)
            t = i % 190
            trail = 0x40 + t
            if t >= 63 {
                trail = 0x80 + (t - 63)
            }
            rev.append(gbk[i] * 0x10000 + lead * 0x100 + trail)
        }
        i += 1
    }
    rev.sort()

    out = outDir + "/gb18030_tables.h"
    w = fs.open(out, "w")
    w.write("// gb18030_tables.h -- generated by gen_gb18030_tables.al from a\n")
    w.write("// host-authority GB18030 dump (see the generator header). Do not\n")
    w.write("// edit by hand; regenerate and commit instead.\n")
    w.write("#pragma once\n\n")
    w.write("#include <cstdint>\n\n")
    # The generated arrays keep their packed layout; guard them from
    # clang-format like the lang/common Unicode tables do.
    w.write("// clang-format off\n")
    w.write("// GB18030 two-byte space (GBK): index = (lead-0x81)*190 + trailIdx;\n")
    w.write("// trailIdx walks 0x40..0x7E (63) then 0x80..0xFE (127). 0 = unmapped.\n")
    w.write("static const uint16_t GBK_TO_UNICODE[23940] = {\n")
    i = 0
    while i < 23940 {
        w.write("0x" + Hex4(gbk[i]) + ",")
        if i % 12 == 11 {
            w.write("\n")
        }
        i += 1
    }
    w.write("\n};\n\n")
    w.write("// GB18030 four-byte linear ranges: linear index -> Unicode code\n")
    w.write("// point runs. Decode/encode binary-searches these ranges; runs\n")
    w.write("// break at unmapped slots and surrogates.\n")
    w.write(%"static const int32_t GB18030_RANGE_COUNT = {rLin.len};\n")
    w.write("static const int32_t GB18030_RANGE_LIN[] = {")
    i = 0
    while i < rLin.len {
        w.write(str(rLin[i]) + ",")
        i += 1
    }
    w.write("};\n")
    w.write("static const int32_t GB18030_RANGE_CP[] = {")
    i = 0
    while i < rCp.len {
        w.write(str(rCp[i]) + ",")
        i += 1
    }
    w.write("};\n")
    w.write("static const int32_t GB18030_RANGE_LEN[] = {")
    i = 0
    while i < rLen.len {
        w.write(str(rLen[i]) + ",")
        i += 1
    }
    w.write("};\n\n")
    w.write("// Unicode -> GBK two-byte reverse table, sorted by code point\n")
    w.write("// (binary search at encode time). CP holds the Unicode code point,\n")
    w.write("// CODE the 16-bit GBK form (lead<<8|trail). Shortest-form encoding\n")
    w.write("// checks ASCII, the 0x80 euro, then this table, then the ranges.\n")
    w.write(%"static const int32_t GBK_REVERSE_COUNT = {rev.len};\n")
    w.write("static const uint16_t GBK_REVERSE_CP[] = {")
    i = 0
    while i < rev.len {
        w.write("0x" + Hex4(int(rev[i] / 0x10000)) + ",")
        if i % 12 == 11 {
            w.write("\n")
        }
        i += 1
    }
    w.write("};\n")
    w.write("static const uint16_t GBK_REVERSE_CODE[] = {")
    i = 0
    while i < rev.len {
        w.write("0x" + Hex4(rev[i] % 0x10000) + ",")
        if i % 12 == 11 {
            w.write("\n")
        }
        i += 1
    }
    w.write("};\n")
    w.write("// clang-format on\n")
    w.close()
    <: %"gen_gb18030_tables: {lines} mappings, {rLin.len} four-byte ranges -> {out}\n"
    return 0
}

return main(sys.argv)
