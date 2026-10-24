/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef __COMMON_UTF8_H__
#define __COMMON_UTF8_H__

#include <cstdint>
#include <string>
#include <string_view>

namespace lang {
// Single source of truth for UTF-8 byte-sequence handling. The VM string
// helpers (gc.h) and the lexer (identifier/keyword matching) share these.
//
// A "codepoint" here means one Unicode scalar value, encoded as 1-4 UTF-8
// bytes. The stepping rule for ARBITRARY byte strings (strings may carry raw
// invalid UTF-8, e.g. readRaw results): the maximal VALID sequence at a
// position counts as one codepoint; every byte that does not begin one
// counts as exactly one (invalid) codepoint. For valid UTF-8 text this is
// the plain multi-byte walk.

// Byte length of the UTF-8 character whose start byte is str[pos].
// Returns 0 if pos >= str.size(). For invalid bytes 0x80-0xBF (continuation
// without a preceding start) or 0xF8-0xFF (never valid), returns 1 so the
// caller advances and the bad byte is treated as one "codepoint".
inline size_t Utf8CharByteLen(std::string_view str, size_t pos) {
  if (pos >= str.size()) {
    return 0;
  }
  unsigned char c = static_cast<unsigned char>(str[pos]);
  if (c < 0x80) {
    return 1;
  }
  if (c >= 0xC0 && c <= 0xDF) {
    return 2;
  }
  if (c >= 0xE0 && c <= 0xEF) {
    return 3;
  }
  if (c >= 0xF0 && c <= 0xF7) {
    return 4;
  }
  return 1;
}

// Validate and decode the UTF-8 sequence starting at s. Strict RFC 3629:
// rejects continuation bytes without a lead (0x80-0xBF), invalid leads
// (0xC0/0xC1 overlong, 0xF5-0xFF beyond U+10FFFF), surrogates (D800-DFFF),
// overlong encodings, truncated sequences and missing continuation bytes.
// Reads at most 4 bytes and never beyond maxLen. On success writes *cp and
// *seqLen (1-4) and returns true. ASCII (including NUL) decodes as a 1-byte
// sequence, so callers over NUL-terminated buffers never read past the NUL.
inline bool DecodeUtf8Sequence(const char *s, size_t maxLen, uint32_t *cp, int *seqLen) {
  if (maxLen == 0) {
    return false;
  }
  const unsigned char c0 = static_cast<unsigned char>(s[0]);
  int len;
  if (c0 < 0x80) {
    len = 1;
  } else if (c0 >= 0xC2 && c0 <= 0xDF) {
    len = 2;
  } else if (c0 >= 0xE0 && c0 <= 0xEF) {
    len = 3;
  } else if (c0 >= 0xF0 && c0 <= 0xF4) {
    len = 4;
  } else {
    return false;  // lone continuation, overlong lead C0/C1, or F5-FF
  }
  if (static_cast<size_t>(len) > maxLen) {
    return false;  // truncated sequence
  }
  for (int k = 1; k < len; ++k) {
    const unsigned char ck = static_cast<unsigned char>(s[k]);
    if (ck < 0x80 || ck > 0xBF) {
      return false;  // missing/bad continuation byte (NUL included)
    }
  }
  const unsigned char c1 = static_cast<unsigned char>(s[1]);
  if (len == 3 && ((c0 == 0xE0 && c1 < 0xA0) || (c0 == 0xED && c1 > 0x9F))) {
    return false;  // overlong E0 80-9F / surrogate ED A0-BF
  }
  if (len == 4 && ((c0 == 0xF0 && c1 < 0x90) || (c0 == 0xF4 && c1 > 0x8F))) {
    return false;  // overlong F0 80-8F / beyond U+10FFFF (F4 90+)
  }
  uint32_t value;
  if (len == 1) {
    value = c0;
  } else if (len == 2) {
    value = (static_cast<uint32_t>(c0 & 0x1F) << 6) | (c1 & 0x3F);
  } else if (len == 3) {
    value = (static_cast<uint32_t>(c0 & 0x0F) << 12) | (static_cast<uint32_t>(c1 & 0x3F) << 6) |
            (static_cast<unsigned char>(s[2]) & 0x3F);
  } else {
    value = (static_cast<uint32_t>(c0 & 0x07) << 18) | (static_cast<uint32_t>(c1 & 0x3F) << 12) |
            (static_cast<uint32_t>(static_cast<unsigned char>(s[2]) & 0x3F) << 6) |
            (static_cast<unsigned char>(s[3]) & 0x3F);
  }
  *cp = value;
  *seqLen = len;
  return true;
}

// Byte length of the maximal VALID UTF-8 sequence starting at pos; 1 for any
// byte that does not begin one (ASCII, lone continuation 0x80-0xBF, invalid
// lead 0xF8-0xFF, truncated or malformed sequence, overlong, surrogate).
// This is THE codepoint-stepping rule for arbitrary byte strings: a string
// that carries raw (invalid UTF-8) bytes -- e.g. a readRaw result -- has
// every byte accounted for as exactly one codepoint (reported as U+FFFD by
// ord(), decoded as U+FFFD by bytes.decode(replace)), so no byte is ever
// skipped by len/s[i]/iteration and no codepoint walk reads out of bounds.
// For valid UTF-8 this equals Utf8CharByteLen.
inline size_t ValidSeqLenAt(std::string_view str, size_t pos) {
  if (pos >= str.size()) {
    return 0;
  }
  unsigned char c = static_cast<unsigned char>(str[pos]);
  if (c < 0x80) {
    return 1;
  }
  uint32_t cp;
  int seqLen;
  if (!DecodeUtf8Sequence(str.data() + pos, str.size() - pos, &cp, &seqLen)) {
    return 1;
  }
  return static_cast<size_t>(seqLen);
}

// Encode one Unicode codepoint (0..0x10FFFF, callers guarantee the range) as
// UTF-8 and append it to out. Surrogate codepoints (D800-DFFF) would produce
// invalid UTF-8 and must not be passed here.
inline void AppendCodepointUtf8(std::string &out, uint32_t cp) {
  if (cp < 0x80) {
    out.push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

}  // namespace lang

#endif  // __COMMON_UTF8_H__
