// Unit test for the Unicode table + decoder infrastructure:
// lang/common/utf8.h (DecodeUtf8Sequence / ValidSeqLenAt), lang/common/xid_tables.h
// (IsXidStart / IsXidContinue) and lang/common/eaw_tables.h (UnicodeDisplayWidth).
// These pin the generated tables' boundary behavior so a bad regeneration
// (wrong Unicode version, broken merge/sort) fails loudly here.

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>

#include "common/common.h"
#include "common/xid_tables.h"

using lang::DecodeUtf8Sequence;
using lang::IsXidContinue;
using lang::IsXidStart;
using lang::UnicodeDisplayWidth;
using lang::ValidSeqLenAt;

static void CheckDecoder() {
  uint32_t cp = 0;
  int len = 0;
  // 1/2/3/4-byte valid sequences
  assert(DecodeUtf8Sequence("A", 1, &cp, &len) && cp == 0x41 && len == 1);
  const char pi[] = "\xCF\x80";  // U+03C0 π
  assert(DecodeUtf8Sequence(pi, 2, &cp, &len) && cp == 0x03C0 && len == 2);
  const char han[] = "\xE4\xBD\xA0";  // U+4F60
  assert(DecodeUtf8Sequence(han, 3, &cp, &len) && cp == 0x4F60 && len == 3);
  const char emoji[] = "\xF0\x9F\x8E\x89";  // U+1F389
  assert(DecodeUtf8Sequence(emoji, 4, &cp, &len) && cp == 0x1F389 && len == 4);
  // Overlong encodings are rejected
  const char overlong2[] = "\xC0\xAF";  // "/" overlong
  assert(!DecodeUtf8Sequence(overlong2, 2, &cp, &len));
  const char overlong3[] = "\xE0\x80\xAF";  // "/" overlong 3-byte
  assert(!DecodeUtf8Sequence(overlong3, 3, &cp, &len));
  // Surrogates D800-DFFF are rejected
  const char surr[] = "\xED\xA0\x80";
  assert(!DecodeUtf8Sequence(surr, 3, &cp, &len));
  // Beyond U+10FFFF (F4 90+) and impossible leads (F5-FF) are rejected
  const char beyond[] = "\xF4\x90\x80\x80";
  assert(!DecodeUtf8Sequence(beyond, 4, &cp, &len));
  const char f5[] = "\xF5\x80\x80\x80";
  assert(!DecodeUtf8Sequence(f5, 4, &cp, &len));
  const char fe[] = "\xFE";
  assert(!DecodeUtf8Sequence(fe, 1, &cp, &len));
  // Lone continuation bytes are rejected
  const char lone[] = "\x80";
  assert(!DecodeUtf8Sequence(lone, 1, &cp, &len));
  // Truncated sequences are rejected (and never read past maxLen)
  const char trunc[] = "\xE4\xBD";
  assert(!DecodeUtf8Sequence(trunc, 2, &cp, &len));
  // Truncation against the buffer end is rejected, full buffer decodes
  assert(!DecodeUtf8Sequence(han, 2, &cp, &len));
  assert(DecodeUtf8Sequence(han, 3, &cp, &len));
  // NUL is a valid 1-byte "sequence" (buffers are NUL-terminated in the lexer)
  const char nul[] = {'\0', 'x'};
  assert(DecodeUtf8Sequence(nul, 2, &cp, &len) && cp == 0 && len == 1);
}

static void CheckValidSeqLenAt() {
  const std::string ascii = "AB";
  assert(ValidSeqLenAt(ascii, 0) == 1);
  assert(ValidSeqLenAt(ascii, 2) == 0);  // past end
  const std::string mixed = std::string("A") + "\xE4\xBD\xA0" + "B";
  assert(ValidSeqLenAt(mixed, 0) == 1);
  assert(ValidSeqLenAt(mixed, 1) == 3);  // U+4F60
  assert(ValidSeqLenAt(mixed, 4) == 1);  // B
  // Raw-byte policy: every byte that does not begin a valid sequence counts 1
  const std::string loneCont = std::string("\x80", 1);
  assert(ValidSeqLenAt(loneCont, 0) == 1);
  const std::string truncSeq = std::string("\xE4\xBD", 2);
  assert(ValidSeqLenAt(truncSeq, 0) == 1);
  assert(ValidSeqLenAt(truncSeq, 1) == 1);
  const std::string f5lead = std::string("\xF5\x80\x80\x80", 4);
  assert(ValidSeqLenAt(f5lead, 0) == 1);  // F5-F7 rejected (upstream 2addb80)
  // No byte is ever skipped: sum of steps == byte length
  const std::string raw = std::string("\xE4\xBD\xA0\x68\x80\xC0\xAF", 7);
  size_t pos = 0;
  size_t steps = 0;
  while (pos < raw.size()) {
    size_t l = ValidSeqLenAt(raw, pos);
    assert(l >= 1);
    pos += l;
    ++steps;
  }
  assert(pos == raw.size());
  assert(steps == 5);  // U+4F60, h, 0x80, 0xC0, 0xAF
}

static void CheckXidTables() {
  // XID_Start positives (letters across scripts)
  assert(IsXidStart(0x0061));  // a
  assert(IsXidStart(0x03C0));  // π
  assert(IsXidStart(0x03A0));  // Π (case-sensitive pair)
  assert(IsXidStart(0x05D0));  // alef
  assert(IsXidStart(0x4F60));  // U+4F60
  assert(IsXidStart(0x51FD));  // U+51FD
  assert(IsXidStart(0xAC00));  // Hangul syllable
  assert(IsXidStart(0x00E9));  // é (NFC composed)
  // XID_Start negatives (digits, marks, symbols, format chars, emoji)
  assert(!IsXidStart(0x0030));   // digit 0
  assert(!IsXidStart(0x0301));   // combining acute (Mn: continue-only)
  assert(!IsXidStart(0x200B));   // zero-width space (Cf)
  assert(!IsXidStart(0x202E));   // RLO bidi control (Cf)
  assert(!IsXidStart(0xFEFF));   // mid-file BOM (Cf)
  assert(!IsXidStart(0x2260));   // ≠
  assert(!IsXidStart(0x00A9));   // ©
  assert(!IsXidStart(0x1F389));  // emoji
  // XID_Continue positives (Nd/Pc/Mc included)
  assert(IsXidContinue(0x0039));  // 9
  assert(IsXidContinue(0x0660));  // arabic-indic digit
  assert(IsXidContinue(0x0301));  // combining mark: legal as continuation
  assert(IsXidContinue(0x203F));  // undertie (Pc)
  assert(IsXidContinue(0x4F60));
  // XID_Continue negatives
  assert(!IsXidContinue(0x0020));
  assert(!IsXidContinue(0x200B));
  assert(!IsXidContinue(0x2260));
  assert(!IsXidContinue(0x1F389));
}

static void CheckDisplayWidth() {
  assert(UnicodeDisplayWidth(0x0041) == 1);  // A
  assert(UnicodeDisplayWidth(0x03C0) == 1);  // π: narrow
  assert(UnicodeDisplayWidth(0x4F60) == 2);  // U+4F60: CJK wide
  assert(UnicodeDisplayWidth(0x51FD) == 2);  // U+51FD
  assert(UnicodeDisplayWidth(0x1100) == 2);  // Hangul Jamo
  assert(UnicodeDisplayWidth(0xFF21) == 2);  // fullwidth A
  assert(UnicodeDisplayWidth(0x2260) == 1);  // ≠: neutral
}

static void CheckDisplayWidthRange() {
  // common.h helper: caret alignment over mixed-width prefixes
  // "x = 函数.不存在": prefix "x = " is 4 cells; span 函数 is 4 cells (not 6 bytes)
  const std::string line = "x = \xE5\x87\xBD\xE6\x95\xB0.\xE4\xB8\x8D\xE5\xAD\x98\xE5\x9C\xA8";
  assert(DisplayWidthRange(line.data(), 4) == 4);
  assert(DisplayWidthRange(line.data() + 4, 6) == 4);  // 2-char CJK string = 4 cells
  assert(DisplayWidthRange(line.data() + 4, 3) == 2);  // first CJK char only
  // Invalid bytes count as 1 cell each and never over-read
  const std::string bad = std::string("\x80\x80", 2);
  assert(DisplayWidthRange(bad.data(), 2) == 2);
  // Empty range
  assert(DisplayWidthRange(line.data(), 0) == 0);
}

int main() {
  CheckDecoder();
  CheckValidSeqLenAt();
  CheckXidTables();
  CheckDisplayWidth();
  CheckDisplayWidthRange();
  printf("unicode tables UT passed\n");
  return 0;
}
