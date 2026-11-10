#!al
# Generator for the Unicode character-class tables used by the lexer and the
# error renderer (terminal display-width caret).
#
# Inputs  (downloaded from unicode.org, not committed):
#   Unicode 16.0.0 DerivedCoreProperties.txt  -> XID_Start / XID_Continue
#   Unicode 16.0.0 EastAsianWidth.txt         -> W (Wide) / F (Fullwidth)
#
# Outputs (committed, generated):
#   lang/common/xid_tables.h   kXidStartRanges / kXidContinueRanges + IsXidStart/IsXidContinue
#   lang/common/eaw_tables.h   kEawWideRanges + UnicodeDisplayWidth
#
# Usage:
#   output/bin/al lang/common/gen_unicode_tables.al <ucd_dir> <out_dir>
#   e.g. output/bin/al lang/common/gen_unicode_tables.al /tmp/ucd lang/common
#
# UCD files are already sorted by codepoint, so ranges are validated for
# monotonicity while scanning and adjacent ranges are merged to shrink the
# tables. Binary search over the sorted ranges gives O(log n) membership.

import fs
import sys

function Die(msg) {
    <: %"generator error: {msg}\n"
    assert(false, msg)
}

# ---- range list helpers -----------------------------------------------------
# A range list is a flat array [lo0, hi0, lo1, hi1, ...] (codepoint ints).

function PushRange(list, lo, hi) {
    list.append(lo)
    list.append(hi)
    return list
}

function RangeCount(list) {
    # ALang int/int yields float; the table math must stay integral.
    return int(list.len / 2)
}

# Merge adjacent/overlapping ranges in place (input must be sorted).
function MergeRanges(list) {
    out = []
    i = 0
    while i < list.len {
        lo = list[i]
        hi = list[i + 1]
        j = i + 2
        while j < list.len && list[j] <= hi + 1 {
            if list[j + 1] > hi {
                hi = list[j + 1]
            }
            j = j + 2
        }
        out.append(lo)
        out.append(hi)
        i = j
    }
    return out
}

function ParseRanges(list) {
    out = []
    i = 0
    while i < list.len {
        out.append(list[i])
        out.append(list[i + 1])
        i = i + 2
    }
    return out
}

# Parse one UCD data line "0041..005A" or "0378" into [lo, hi]; null if not a
# plain range field (callers strip comments/fields first).
function ParseCodepointField(field) {
    f = field.trim()
    if f.find("..") != -1 {
        parts = f.split("..")
        if parts.len != 2 {
            return void
        }
        return [int("0x" + parts[0].trim()), int("0x" + parts[1].trim())]
    }
    if f.len < 4 {
        return void
    }
    cp = int("0x" + f)
    return [cp, cp]
}

# ---- DerivedCoreProperties.txt: XID_Start / XID_Continue --------------------

function CollectXid(path, prop) {
    text = fs.readFile(path)
    ranges = []
    prevHi = -1
    lines = text.split("\n")
    for line : lines {
        if line.len == 0 || line[0] == "#" {
            continue
        }
        # Cut off the trailing "# comment" before splitting fields.
        hashPos = line.find("#")
        body = line
        if hashPos != -1 {
            body = line.slice(0, hashPos)
        }
        fields = body.split(";")
        if fields.len < 2 {
            continue
        }
        if fields[1].trim() != prop {
            continue
        }
        rng = ParseCodepointField(fields[0])
        if rng == void {
            Die(%"cannot parse range field: {line}")
        }
        if rng[0] <= prevHi {
            Die(%"non-monotonic UCD data near {line}")
        }
        prevHi = rng[1]
        PushRange(ranges, rng[0], rng[1])
    }
    return ranges
}

# ---- EastAsianWidth.txt: W (Wide) / F (Fullwidth) ---------------------------

function CollectEawWide(path) {
    text = fs.readFile(path)
    ranges = []
    prevHi = -1
    lines = text.split("\n")
    for line : lines {
        if line.len == 0 || line[0] == "#" || line[0] == "@" {
            continue
        }
        hashPos = line.find("#")
        body = line
        if hashPos != -1 {
            body = line.slice(0, hashPos)
        }
        fields = body.split(";")
        if fields.len < 2 {
            continue
        }
        w = fields[1].trim()
        if w != "W" && w != "F" {
            continue
        }
        rng = ParseCodepointField(fields[0])
        if rng == void {
            Die(%"cannot parse EAW range field: {line}")
        }
        if rng[0] <= prevHi {
            Die(%"non-monotonic EAW data near {line}")
        }
        prevHi = rng[1]
        PushRange(ranges, rng[0], rng[1])
    }
    return ranges
}

# ---- C++ emitters -----------------------------------------------------------

function HexLit(cp) {
    return "0x" + FormatHex(cp)
}

function FormatHex(cp) {
    digits = "0123456789abcdef"
    if cp <= 0 {
        return "0"
    }
    s = ""
    while cp > 0 {
        d = cp % 16
        s = digits.slice(d, d + 1) + s
        # Floor-divide explicitly: int/int -> float in ALang.
        cp = int((cp - d) / 16)
    }
    return s
}

function EmitRangeTable(name, ranges) {
    # {{ }} escapes literal braces inside f-strings (emitted C++ initializer)
    # clang-format off/on keeps the one-range-per-line layout: the formatter
    # would bin-pack the {lo, hi} pairs into multi-column rows otherwise.
    out = "// clang-format off\n"
    out = out + %"inline constexpr UnicodeRange {name}[] = {{\n"
    i = 0
    while i < ranges.len {
        lo = HexLit(ranges[i])
        hi = HexLit(ranges[i + 1])
        # Target line: `    {0x41, 0x5a},` -- one literal '{' (escaped as
        # '{{') before the first value, one literal '}' (escaped as '}}')
        # after the second.
        out = out + %"    {{{lo}, {hi}}},"
        if i + 2 < ranges.len {
            out = out + "\n"
        }
        i = i + 2
    }
    out = out + "\n};\n"
    out = out + "// clang-format on\n"
    return out
}

function HeaderGuard(guard) {
    return "#ifndef " + guard + "\n#define " + guard + "\n\n"
}

# ---- main -------------------------------------------------------------------

if sys.argv.len < 2 {
    Die("usage: gen_unicode_tables.al <ucd_dir> <out_dir>")
}
ucdDir = sys.argv[1]
outDir = sys.argv[2]

xidStart = MergeRanges(CollectXid(ucdDir + "/DerivedCoreProperties.txt", "XID_Start"))
xidContinue = MergeRanges(CollectXid(ucdDir + "/DerivedCoreProperties.txt", "XID_Continue"))
eawWide = MergeRanges(CollectEawWide(ucdDir + "/EastAsianWidth.txt"))

if RangeCount(xidStart) == 0 || RangeCount(xidContinue) == 0 || RangeCount(eawWide) == 0 {
    Die("empty table parsed - input data looks wrong")
}

banner = "// GENERATED by lang/common/gen_unicode_tables.al -- DO NOT EDIT.\n" +
         "// Source: Unicode 16.0.0 UCD (https://www.unicode.org/Public/16.0.0/ucd/)\n" +
         "//   DerivedCoreProperties.txt -> XID_Start / XID_Continue\n" +
         "//   EastAsianWidth.txt        -> W (Wide) / F (Fullwidth)\n" +
         "// Unicode data copyright (c) 1991-2024 Unicode, Inc.\n" +
         "// Licensed under the Unicode License v3 (LICENSES/Unicode-3.0.txt).\n" +
         "// Regenerate: download the two files for a Unicode release, then run\n" +
         "//   output/bin/al lang/common/gen_unicode_tables.al <ucd_dir> lang/common\n" +
         "// Ranges are sorted and adjacent-merged; membership is a binary search.\n\n"

# Join a lines-array into a "\n"-terminated string.
function JoinLines(lines) {
    return lines.join("\n") + "\n"
}

structDef = JoinLines([
    "#ifndef __COMMON_UNICODERANGE_DECL__",
    "#define __COMMON_UNICODERANGE_DECL__",
    "// One inclusive codepoint range [lo, hi]. Emitted into both generated headers",
    "// (guarded) so each header stays self-contained.",
    "struct UnicodeRange {",
    "  uint32_t lo;",
    "  uint32_t hi;",
    "};",
    "#endif",
    "",
    "#ifndef __COMMON_CODEPOINTINRANGES_DECL__",
    "#define __COMMON_CODEPOINTINRANGES_DECL__",
    "inline bool CodepointInRanges(const UnicodeRange *ranges, size_t count, uint32_t cp) {",
    "  size_t lo = 0;",
    "  size_t hi = count;",
    "  while (lo < hi) {",
    "    size_t mid = lo + (hi - lo) / 2;",
    "    if (cp < ranges[mid].lo) {",
    "      hi = mid;",
    "    } else if (cp > ranges[mid].hi) {",
    "      lo = mid + 1;",
    "    } else {",
    "      return true;",
    "    }",
    "  }",
    "  return false;",
    "}",
    "#endif",
    ""
])

# --- xid_tables.h ---
xid = banner
xid = xid + HeaderGuard("__COMMON_XID_TABLES_H__")
xid = xid + "#include <cstddef>\n#include <cstdint>\n\nnamespace lang {\n\n"
xid = xid + structDef
xid = xid + "// Unicode XID_Start (identifier-start) ranges.\n"
xid = xid + EmitRangeTable("kXidStartRanges", xidStart)
xid = xid + "\n// Unicode XID_Continue (identifier-continue) ranges.\n"
xid = xid + EmitRangeTable("kXidContinueRanges", xidContinue)
xid = xid + JoinLines([
    "",
    "// ASCII fast paths live in the callers; these handle the >= 0x80 world.",
    "inline bool IsXidStart(uint32_t cp) {",
    "  return CodepointInRanges(kXidStartRanges, sizeof(kXidStartRanges) / sizeof(kXidStartRanges[0]), cp);",
    "}",
    "",
    "inline bool IsXidContinue(uint32_t cp) {",
    "  return CodepointInRanges(kXidContinueRanges, sizeof(kXidContinueRanges) / sizeof(kXidContinueRanges[0]), cp);",
    "}",
    "",
    "}  // namespace lang",
    "",
    "#endif  // __COMMON_XID_TABLES_H__"
])
fs.writeFile(outDir + "/xid_tables.h", xid)

# --- eaw_tables.h ---
eaw = banner
eaw = eaw + HeaderGuard("__COMMON_EAW_TABLES_H__")
eaw = eaw + "#include <cstddef>\n#include <cstdint>\n\nnamespace lang {\n\n"
eaw = eaw + structDef
eaw = eaw + "// East-Asian Wide (W) / Fullwidth (F) ranges: display width 2 cells.\n"
eaw = eaw + EmitRangeTable("kEawWideRanges", eawWide)
eaw = eaw + JoinLines([
    "",
    "// Terminal display width of one codepoint for caret alignment (East-Asian Wide/Fullwidth count as 2 cells):",
    "// East-Asian Wide/Fullwidth = 2 cells, everything else = 1 cell. Combining",
    "// marks are counted as 1 cell (zero-width modeling intentionally not done).",
    "inline int UnicodeDisplayWidth(uint32_t cp) {",
    "  if (cp < 0x80) {",
    "    return 1;",
    "  }",
    "  return CodepointInRanges(kEawWideRanges, sizeof(kEawWideRanges) / sizeof(kEawWideRanges[0]), cp) ? 2 : 1;",
    "}",
    "",
    "}  // namespace lang",
    "",
    "#endif  // __COMMON_EAW_TABLES_H__"
])
fs.writeFile(outDir + "/eaw_tables.h", eaw)

<: %"xidStart ranges: {int(RangeCount(xidStart))}\n"
<: %"xidContinue ranges: {int(RangeCount(xidContinue))}\n"
<: %"eawWide ranges: {int(RangeCount(eawWide))}\n"
<: %"wrote {outDir}/xid_tables.h, {outDir}/eaw_tables.h\n"
