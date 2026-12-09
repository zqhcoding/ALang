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

// Self-extracting single-file runtime support ("ALANGSFX").
//
// A packed executable is: [al interpreter binary][ALPA payload][96B trailer].
// The trailer carries the payload offset/length and its SHA-256; on startup
// `al` probes for it and, when valid, extracts the payload into a per-app
// content-addressed cache directory and runs the embedded bundle from there.
//
// Header-only implementation so that unit tests (tests/ut/cli/) can include
// it directly without linking the full `al` object set; self_extract.cc is
// the single compile unit used by the `al` target.

#ifndef __CLI_SELF_EXTRACT_H__
#define __CLI_SELF_EXTRACT_H__

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#pragma comment(lib, "advapi32.lib")
#else
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif
#include <climits>

// getpid() is a nonstandard (POSIX) name on MSVC; _getpid is the sanctioned
// form and does not raise the nonstrict-name deprecation warning.
inline int SfxGetPid() {
#ifdef _WIN32
  return static_cast<int>(_getpid());
#else
  return static_cast<int>(getpid());
#endif
}

namespace lang {
namespace sfx {

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// Format constants
// ---------------------------------------------------------------------------

// Trailer magic "ALANGSFX".
static const char kSfxMagic[8] = {'A', 'L', 'A', 'N', 'G', 'S', 'F', 'X'};
// ALPA archive magic "ALPA".
static const char kAlpaMagic[4] = {'A', 'L', 'P', 'A'};
static const uint32_t kSfxFormatVersion = 1;
static const uint32_t kAlpaVersion = 1;
// Fixed trailer size: magic 8 + formatVer 4 + flags 4 + payloadOff 8 +
// payloadLen 8 + payloadSha256 32 + appTag 16 + reserved 16.
static const uint32_t kSfxTrailerSize = 96;
// flags bit0 = compressed (v1: not supported, must be 0).
static const uint32_t kSfxFlagCompressed = 0x1;
// Entry attrs bit0 = executable bit (restored via chmod on Unix).
static const uint32_t kAlpaAttrExecutable = 0x1;
// Marker file written into the extraction root once extraction finished;
// content is the payload SHA-256 hex string.
static const char kSfxMarkerName[] = ".complete";

// ---------------------------------------------------------------------------
// Little-endian readers/writers
// ---------------------------------------------------------------------------

inline uint16_t ReadU16LE(const uint8_t *p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

inline uint32_t ReadU32LE(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

inline uint64_t ReadU64LE(const uint8_t *p) {
  return static_cast<uint64_t>(ReadU32LE(p)) | (static_cast<uint64_t>(ReadU32LE(p + 4)) << 32);
}

inline void WriteU16LE(uint8_t *p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFF);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

inline void WriteU32LE(uint8_t *p, uint32_t v) {
  for (int i = 0; i < 4; ++i) {
    p[i] = static_cast<uint8_t>((v >> (8 * i)) & 0xFF);
  }
}

inline void WriteU64LE(uint8_t *p, uint64_t v) {
  for (int i = 0; i < 8; ++i) {
    p[i] = static_cast<uint8_t>((v >> (8 * i)) & 0xFF);
  }
}

// ---------------------------------------------------------------------------
// CRC-32 (IEEE 802.3, reflected polynomial 0xEDB88320)
// ---------------------------------------------------------------------------

inline const uint32_t *Crc32Table() {
  static uint32_t table[256];
  static bool init = false;
  if (!init) {
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) {
        c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
      }
      table[i] = c;
    }
    init = true;
  }
  return table;
}

// Feed bytes into a running CRC-32 (start from 0).
inline uint32_t Crc32Update(uint32_t crc, const uint8_t *data, size_t len) {
  const uint32_t *table = Crc32Table();
  uint32_t c = crc ^ 0xFFFFFFFFu;
  for (size_t i = 0; i < len; ++i) {
    c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
  }
  return c ^ 0xFFFFFFFFu;
}

// ---------------------------------------------------------------------------
// SHA-256 (public-domain reference implementation, FIPS 180-4)
// ---------------------------------------------------------------------------

struct Sha256Ctx {
  uint8_t data[64];
  uint32_t datalen;
  uint64_t bitlen;
  uint32_t state[8];
};

inline void Sha256Transform(Sha256Ctx *ctx, const uint8_t data[]) {
  static const uint32_t k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
  };
  uint32_t m[64];
  for (int i = 0, j = 0; i < 16; ++i, j += 4) {
    m[i] = (static_cast<uint32_t>(data[j]) << 24) | (static_cast<uint32_t>(data[j + 1]) << 16) |
           (static_cast<uint32_t>(data[j + 2]) << 8) | static_cast<uint32_t>(data[j + 3]);
  }
  for (int i = 16; i < 64; ++i) {
    uint32_t s0 = ((m[i - 15] >> 7) | (m[i - 15] << 25)) ^ ((m[i - 15] >> 18) | (m[i - 15] << 14)) ^ (m[i - 15] >> 3);
    uint32_t s1 = ((m[i - 2] >> 17) | (m[i - 2] << 15)) ^ ((m[i - 2] >> 19) | (m[i - 2] << 13)) ^ (m[i - 2] >> 10);
    m[i] = m[i - 16] + s0 + m[i - 7] + s1;
  }
  uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
  uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];
  for (int i = 0; i < 64; ++i) {
    uint32_t S1 = ((e >> 6) | (e << 26)) ^ ((e >> 11) | (e << 21)) ^ ((e >> 25) | (e << 7));
    uint32_t ch = (e & f) ^ (~e & g);
    uint32_t t1 = h + S1 + ch + k[i] + m[i];
    uint32_t S0 = ((a >> 2) | (a << 30)) ^ ((a >> 13) | (a << 19)) ^ ((a >> 22) | (a << 10));
    uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    uint32_t t2 = S0 + maj;
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;
  }
  ctx->state[0] += a;
  ctx->state[1] += b;
  ctx->state[2] += c;
  ctx->state[3] += d;
  ctx->state[4] += e;
  ctx->state[5] += f;
  ctx->state[6] += g;
  ctx->state[7] += h;
}

inline void Sha256Init(Sha256Ctx *ctx) {
  ctx->datalen = 0;
  ctx->bitlen = 0;
  ctx->state[0] = 0x6a09e667;
  ctx->state[1] = 0xbb67ae85;
  ctx->state[2] = 0x3c6ef372;
  ctx->state[3] = 0xa54ff53a;
  ctx->state[4] = 0x510e527f;
  ctx->state[5] = 0x9b05688c;
  ctx->state[6] = 0x1f83d9ab;
  ctx->state[7] = 0x5be0cd19;
}

inline void Sha256Update(Sha256Ctx *ctx, const uint8_t *data, size_t len) {
  for (size_t i = 0; i < len; ++i) {
    ctx->data[ctx->datalen] = data[i];
    ctx->datalen++;
    if (ctx->datalen == 64) {
      Sha256Transform(ctx, ctx->data);
      ctx->bitlen += 512;
      ctx->datalen = 0;
    }
  }
}

inline void Sha256Final(Sha256Ctx *ctx, uint8_t out[32]) {
  uint32_t i = ctx->datalen;
  if (ctx->datalen < 56) {
    ctx->data[i++] = 0x80;
    while (i < 56) {
      ctx->data[i++] = 0x00;
    }
  } else {
    ctx->data[i++] = 0x80;
    while (i < 64) {
      ctx->data[i++] = 0x00;
    }
    Sha256Transform(ctx, ctx->data);
    memset(ctx->data, 0, 56);
  }
  ctx->bitlen += static_cast<uint64_t>(ctx->datalen) * 8;
  for (int j = 0; j < 8; ++j) {
    ctx->data[63 - j] = static_cast<uint8_t>((ctx->bitlen >> (8 * j)) & 0xFF);
  }
  Sha256Transform(ctx, ctx->data);
  for (int j = 0; j < 4; ++j) {
    for (int s = 0; s < 8; ++s) {
      out[j + s * 4] = static_cast<uint8_t>((ctx->state[s] >> (24 - j * 8)) & 0xFF);
    }
  }
}

// One-shot SHA-256 of a byte range.
inline void Sha256(const uint8_t *data, size_t len, uint8_t out[32]) {
  Sha256Ctx ctx;
  Sha256Init(&ctx);
  Sha256Update(&ctx, data, len);
  Sha256Final(&ctx, out);
}

// Streaming SHA-256 over an open file range [off, off+len). Returns false on
// I/O failure.
inline bool Sha256FileRange(std::ifstream &in, uint64_t off, uint64_t len, uint8_t out[32]) {
  Sha256Ctx ctx;
  Sha256Init(&ctx);
  uint8_t buf[65536];
  if (!in.seekg(static_cast<std::streamoff>(off))) {
    return false;
  }
  uint64_t remaining = len;
  while (remaining > 0) {
    size_t want = static_cast<size_t>(remaining < sizeof(buf) ? remaining : sizeof(buf));
    in.read(reinterpret_cast<char *>(buf), static_cast<std::streamsize>(want));
    if (in.gcount() != static_cast<std::streamsize>(want)) {
      return false;
    }
    Sha256Update(&ctx, buf, want);
    remaining -= want;
  }
  Sha256Final(&ctx, out);
  return true;
}

inline std::string ToHex(const uint8_t *data, size_t len) {
  static const char *kHex = "0123456789abcdef";
  std::string s;
  s.reserve(len * 2);
  for (size_t i = 0; i < len; ++i) {
    s.push_back(kHex[(data[i] >> 4) & 0xF]);
    s.push_back(kHex[data[i] & 0xF]);
  }
  return s;
}

// ---------------------------------------------------------------------------
// Self executable path (mirrors module_loader.cc's proven per-platform logic)
// ---------------------------------------------------------------------------

inline std::string SelfExePath() {
#ifdef _WIN32
  char selfPath[MAX_PATH];
  DWORD len = GetModuleFileNameA(NULL, selfPath, sizeof(selfPath) - 1);
  if (len > 0 && len < sizeof(selfPath)) {
    selfPath[len] = '\0';
    return std::string(selfPath);
  }
#elif defined(__APPLE__)
  char selfPath[PATH_MAX];
  uint32_t size = sizeof(selfPath) - 1;
  if (_NSGetExecutablePath(selfPath, &size) == 0) {
    selfPath[sizeof(selfPath) - 1] = '\0';
    return std::string(selfPath);
  }
#else
  char selfPath[PATH_MAX];
  ssize_t len = readlink("/proc/self/exe", selfPath, sizeof(selfPath) - 1);
  if (len > 0) {
    selfPath[len] = '\0';
    return std::string(selfPath);
  }
#endif
  return "";
}

// ---------------------------------------------------------------------------
// Trailer
// ---------------------------------------------------------------------------

struct SfxTrailer {
  uint32_t formatVer = 0;
  uint32_t flags = 0;
  uint64_t payloadOff = 0;
  uint64_t payloadLen = 0;
  uint8_t payloadSha256[32] = {0};
  std::string appTag;
  std::string appVersion;
};

// Parse a 96-byte trailer buffer. Returns false when magic/version/flags
// are invalid or the version field is not NUL-padded.
inline bool ParseTrailer(const uint8_t *buf, size_t len, SfxTrailer &out) {
  if (len != kSfxTrailerSize || memcmp(buf, kSfxMagic, sizeof(kSfxMagic)) != 0) {
    return false;
  }
  SfxTrailer t;
  t.formatVer = ReadU32LE(buf + 8);
  t.flags = ReadU32LE(buf + 12);
  t.payloadOff = ReadU64LE(buf + 16);
  t.payloadLen = ReadU64LE(buf + 24);
  memcpy(t.payloadSha256, buf + 32, 32);
  char tag[17];
  memcpy(tag, buf + 64, 16);
  tag[16] = '\0';
  t.appTag = tag;
  // Bytes 80..96 carry the application version, NUL-padded; images written
  // before the field existed keep all zeros there (an empty version). The
  // padding contract stays strict: bytes after the first NUL must be zero.
  char ver[17];
  memcpy(ver, buf + 80, 16);
  ver[16] = '\0';
  t.appVersion = ver;
  for (uint32_t i = 0; i < 16; ++i) {
    if (buf[80 + i] == 0) {
      for (uint32_t j = i + 1; j < 16; ++j) {
        if (buf[80 + j] != 0) {
          return false;
        }
      }
      break;
    }
  }

  if (t.formatVer != kSfxFormatVersion) {
    return false;
  }
  // Unknown flag bits are rejected so a future format cannot be misread.
  if ((t.flags & ~kSfxFlagCompressed) != 0) {
    return false;
  }
  // v1 does not support compression.
  if ((t.flags & kSfxFlagCompressed) != 0) {
    return false;
  }
  out = t;
  return true;
}

// Quick magic-only probe of the file tail (no SHA verification). Cheap enough
// to run on every `al` startup.
inline bool DetectSfxTrailer(const std::string &exePath) {
  if (exePath.empty()) {
    return false;
  }
  std::ifstream in(exePath, std::ios::binary);
  if (!in) {
    return false;
  }
  in.seekg(0, std::ios::end);
  std::streamoff size = in.tellg();
  if (size < static_cast<std::streamoff>(kSfxTrailerSize)) {
    return false;
  }
  uint8_t buf[kSfxTrailerSize];
  in.seekg(size - static_cast<std::streamoff>(kSfxTrailerSize));
  in.read(reinterpret_cast<char *>(buf), kSfxTrailerSize);
  if (in.gcount() != static_cast<std::streamsize>(kSfxTrailerSize)) {
    return false;
  }
  return memcmp(buf, kSfxMagic, sizeof(kSfxMagic)) == 0;
}

// Trailer-only read: parse the tail without SHA verification. Used by the
// SFX runner to advertise the app tag to the embedded program via the
// AL_APP_TAG environment variable (cheap, no payload hashing).
inline bool ReadSfxTrailer(const std::string &exePath, SfxTrailer &out) {
  if (exePath.empty()) {
    return false;
  }
  std::ifstream in(exePath, std::ios::binary);
  if (!in) {
    return false;
  }
  in.seekg(0, std::ios::end);
  std::streamoff size = in.tellg();
  if (size < static_cast<std::streamoff>(kSfxTrailerSize)) {
    return false;
  }
  uint8_t buf[kSfxTrailerSize];
  in.seekg(size - static_cast<std::streamoff>(kSfxTrailerSize));
  in.read(reinterpret_cast<char *>(buf), kSfxTrailerSize);
  if (in.gcount() != static_cast<std::streamsize>(kSfxTrailerSize)) {
    return false;
  }
  return ParseTrailer(buf, kSfxTrailerSize, out);
}

// Full validation: parse the trailer, check the total length and verify the
// payload SHA-256. On success fills `out`.
inline bool ValidateSfxFile(const std::string &exePath, SfxTrailer &out, std::string &errOut) {
  std::ifstream in(exePath, std::ios::binary);
  if (!in) {
    errOut = "cannot open executable: " + exePath;
    return false;
  }
  in.seekg(0, std::ios::end);
  std::streamoff sizeS = in.tellg();
  if (sizeS < static_cast<std::streamoff>(kSfxTrailerSize)) {
    errOut = "file too small to contain a trailer";
    return false;
  }
  uint64_t size = static_cast<uint64_t>(sizeS);
  uint8_t buf[kSfxTrailerSize];
  in.seekg(sizeS - static_cast<std::streamoff>(kSfxTrailerSize));
  in.read(reinterpret_cast<char *>(buf), kSfxTrailerSize);
  if (in.gcount() != static_cast<std::streamsize>(kSfxTrailerSize)) {
    errOut = "failed to read trailer";
    return false;
  }
  SfxTrailer t;
  if (!ParseTrailer(buf, kSfxTrailerSize, t)) {
    errOut = "invalid trailer (bad magic / version / flags)";
    return false;
  }
  if (t.payloadOff + t.payloadLen + kSfxTrailerSize != size) {
    errOut = "trailer length mismatch (payload range does not cover the file)";
    return false;
  }
  uint8_t sha[32];
  if (!Sha256FileRange(in, t.payloadOff, t.payloadLen, sha)) {
    errOut = "failed to hash payload";
    return false;
  }
  if (memcmp(sha, t.payloadSha256, 32) != 0) {
    errOut = "payload SHA-256 mismatch (file corrupted or truncated)";
    return false;
  }
  out = t;
  return true;
}

// ---------------------------------------------------------------------------
// ALPA archive TOC
// ---------------------------------------------------------------------------

struct AlpaEntry {
  std::string name;      // '/'-separated path relative to the extraction root
  uint64_t dataOff = 0;  // relative to the ALPA payload start
  uint64_t dataLen = 0;
  uint32_t crc32 = 0;
  uint32_t attrs = 0;
};

// Size in bytes of the serialized TOC for the given entries.
inline uint32_t AlpaTocSize(const std::vector<AlpaEntry> &entries) {
  uint64_t n = 0;
  for (const auto &e : entries) {
    n += 2 + e.name.size() + 8 + 8 + 4 + 4;
  }
  // Guard against overflow in the u32 field.
  if (n > 0xFFFFFFFFull) {
    return 0;
  }
  return static_cast<uint32_t>(n);
}

// Serialize header (16B) + TOC into `out`. `out` is resized by the caller.
// Returns false when the TOC does not fit the u32 size field — the caller
// must not use `out` in that case (the old void version silently resized to
// 16 bytes and then wrote far past the end).
inline bool WriteAlpaHeaderAndToc(std::string &out, const std::vector<AlpaEntry> &entries) {
  uint32_t tocSize = AlpaTocSize(entries);
  if (tocSize == 0 && !entries.empty()) {
    return false;
  }
  out.resize(16 + tocSize);
  uint8_t *p = reinterpret_cast<uint8_t *>(&out[0]);
  memcpy(p, kAlpaMagic, 4);
  WriteU32LE(p + 4, kAlpaVersion);
  WriteU32LE(p + 8, static_cast<uint32_t>(entries.size()));
  WriteU32LE(p + 12, tocSize);
  p += 16;
  for (const auto &e : entries) {
    WriteU16LE(p, static_cast<uint16_t>(e.name.size()));
    p += 2;
    memcpy(p, e.name.data(), e.name.size());
    p += e.name.size();
    WriteU64LE(p, e.dataOff);
    p += 8;
    WriteU64LE(p, e.dataLen);
    p += 8;
    WriteU32LE(p, e.crc32);
    p += 4;
    WriteU32LE(p, e.attrs);
    p += 4;
  }
  return true;
}

// Parse the ALPA TOC from `in` positioned at the payload start. `entries` is
// cleared and filled. Returns false on malformed input.
inline bool ParseAlpaToc(std::istream &in, std::vector<AlpaEntry> &entries, std::string &errOut) {
  entries.clear();
  uint8_t header[16];
  in.read(reinterpret_cast<char *>(header), sizeof(header));
  if (in.gcount() != static_cast<std::streamsize>(sizeof(header))) {
    errOut = "truncated ALPA header";
    return false;
  }
  if (memcmp(header, kAlpaMagic, 4) != 0) {
    errOut = "bad ALPA magic";
    return false;
  }
  uint32_t ver = ReadU32LE(header + 4);
  uint32_t count = ReadU32LE(header + 8);
  uint32_t tocSize = ReadU32LE(header + 12);
  if (ver != kAlpaVersion) {
    errOut = "unsupported ALPA version";
    return false;
  }
  // Sanity limits: each entry serializes to at least 26 bytes, so tocSize
  // below count*26 is malformed; a huge count/toc is rejected outright. The
  // absolute TOC cap also bounds the allocation below for corrupt inputs.
  if (count > 1000000u || tocSize < count * 26u || tocSize > (256u << 20)) {
    errOut = "implausible ALPA TOC size";
    return false;
  }
  std::vector<uint8_t> toc(tocSize);
  in.read(reinterpret_cast<char *>(toc.data()), static_cast<std::streamsize>(tocSize));
  if (static_cast<uint32_t>(in.gcount()) != tocSize) {
    errOut = "truncated ALPA TOC";
    return false;
  }
  const uint8_t *p = toc.data();
  const uint8_t *end = toc.data() + tocSize;
  for (uint32_t i = 0; i < count; ++i) {
    if (p + 2 > end) {
      errOut = "ALPA TOC truncated (name length)";
      return false;
    }
    uint16_t nameLen = ReadU16LE(p);
    p += 2;
    if (p + nameLen + 8 + 8 + 4 + 4 > end) {
      errOut = "ALPA TOC truncated (entry fields)";
      return false;
    }
    AlpaEntry e;
    e.name.assign(reinterpret_cast<const char *>(p), nameLen);
    p += nameLen;
    e.dataOff = ReadU64LE(p);
    p += 8;
    e.dataLen = ReadU64LE(p);
    p += 8;
    e.crc32 = ReadU32LE(p);
    p += 4;
    e.attrs = ReadU32LE(p);
    p += 4;
    entries.push_back(e);
  }
  return true;
}

// Reject absolute paths, backslashes, drive letters, traversal segments and
// control characters. Empty and "." segments are also refused so names are
// always a clean relative path under the extraction root.
inline bool IsSafeEntryName(const std::string &name) {
  if (name.empty() || name.size() > 4096) {
    return false;
  }
  if (name[0] == '/' || name[0] == '\\') {
    return false;
  }
  for (char ch : name) {
    if (ch == '\\' || ch == ':' || static_cast<unsigned char>(ch) < 0x20 || ch == 0x7F) {
      return false;
    }
  }
  size_t start = 0;
  while (start <= name.size()) {
    size_t slash = name.find('/', start);
    std::string seg = (slash == std::string::npos) ? name.substr(start) : name.substr(start, slash - start);
    if (seg.empty() || seg == "." || seg == "..") {
      return false;
    }
    if (slash == std::string::npos) {
      break;
    }
    start = slash + 1;
  }
  return true;
}

// Every entry's data range must lie within the payload. Without this a
// corrupt or hostile TOC could point an entry at the trailer bytes or at
// another entry (the CRC check would catch wrong content only for entries
// whose crc32 the attacker did not also adjust). Unsigned math: no overflow.
inline bool ValidateAlpaEntryBounds(const std::vector<AlpaEntry> &entries, uint64_t payloadLen, std::string &errOut) {
  for (const auto &e : entries) {
    if (e.dataLen > payloadLen || e.dataOff > payloadLen - e.dataLen) {
      errOut = "ALPA entry out of payload bounds: " + e.name;
      return false;
    }
  }
  return true;
}

// ---------------------------------------------------------------------------
// Payload assembly (used by the packer and by tests)
// ---------------------------------------------------------------------------

// A payload entry plus the on-disk file its bytes come from. `executable`
// records whether the source file carries the owner-executable bit: the
// extraction restores that bit on Unix (a packed helper binary without it
// dies with Permission denied on exec); bytecode and libraries need no
// special handling either way.
struct AlpaSource {
  std::string name;        // '/'-separated entry name under the extraction root
  std::string sourcePath;  // file to read the bytes from
  bool executable = false;
};

// True when the source file carries the owner-executable bit (POSIX payload
// entries restore it on extraction; Windows payload entries have no
// executable-bit concept).
inline bool SourceIsExecutable(const std::string &path) {
#ifdef _WIN32
  (void)path;
  return false;
#else
  std::error_code ec;
  const fs::file_status st = fs::status(fs::path(path), ec);
  if (ec) {
    return false;
  }
  return (st.permissions() & fs::perms::owner_exec) != fs::perms::none;
#endif
}

// Walk `dir` recursively and return one AlpaSource per regular file, with
// entry names relative to `dir` ('/'-separated), sorted by name for
// reproducible payloads.
inline bool CollectDirSources(const std::string &dir, std::vector<AlpaSource> &out, std::string &errOut) {
  out.clear();
  std::error_code ec;
  fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
  if (ec) {
    errOut = "cannot walk directory " + dir + ": " + ec.message();
    return false;
  }
  for (; it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) {
      errOut = "cannot walk directory " + dir + ": " + ec.message();
      return false;
    }
    bool regular = it->is_regular_file(ec);
    if (ec) {
      ec.clear();
      continue;
    }
    if (!regular) {
      continue;
    }
    std::string rel = fs::relative(it->path(), dir, ec).generic_string();
    if (ec) {
      errOut = "cannot relativize " + it->path().string() + ": " + ec.message();
      return false;
    }
    out.push_back({rel, it->path().string(), SourceIsExecutable(it->path().string())});
  }
  std::sort(out.begin(), out.end(), [](const AlpaSource &a, const AlpaSource &b) { return a.name < b.name; });
  return true;
}

// Assemble the ALPA payload (header + TOC + data blobs) from `sources`.
// Entry names are validated, CRC-32 per entry and data offsets are computed
// here (streamed through a fixed buffer, bounded memory).
inline bool BuildAlpaPayload(const std::vector<AlpaSource> &sources, std::string &payloadOut, std::string &errOut) {
  std::vector<AlpaEntry> entries;
  entries.reserve(sources.size());
  for (const auto &s : sources) {
    if (!IsSafeEntryName(s.name)) {
      errOut = "unsafe payload entry name rejected: " + s.name;
      return false;
    }
    AlpaEntry e;
    e.name = s.name;
    entries.push_back(e);
  }

  uint64_t off = 16 + AlpaTocSize(entries);
  std::vector<char> buf(65536);
  // Pass 1: size + CRC-32 per entry.
  for (size_t i = 0; i < sources.size(); ++i) {
    std::ifstream in(sources[i].sourcePath, std::ios::binary);
    if (!in) {
      errOut = "cannot open payload source " + sources[i].sourcePath;
      return false;
    }
    uint32_t crc = 0;
    uint64_t sz = 0;
    while (in) {
      in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
      std::streamsize got = in.gcount();
      if (got <= 0) {
        break;
      }
      crc = Crc32Update(crc, reinterpret_cast<const uint8_t *>(buf.data()), static_cast<size_t>(got));
      sz += static_cast<uint64_t>(got);
    }
    if (in.bad()) {
      errOut = "read failed for payload source " + sources[i].sourcePath;
      return false;
    }
    entries[i].dataOff = off;
    entries[i].dataLen = sz;
    entries[i].crc32 = crc;
    if (sources[i].executable) {
      entries[i].attrs |= kAlpaAttrExecutable;
    }
    off += sz;
  }

  // Pass 2: serialize header + TOC, then append the data blobs.
  payloadOut.clear();
  if (!WriteAlpaHeaderAndToc(payloadOut, entries)) {
    errOut = "payload TOC exceeds the 4GB serialization limit";
    return false;
  }
  for (const auto &s : sources) {
    std::ifstream in(s.sourcePath, std::ios::binary);
    if (!in) {
      errOut = "cannot reopen payload source " + s.sourcePath;
      return false;
    }
    while (in) {
      in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
      std::streamsize got = in.gcount();
      if (got <= 0) {
        break;
      }
      payloadOut.append(buf.data(), static_cast<size_t>(got));
    }
    if (in.bad()) {
      errOut = "re-read failed for payload source " + s.sourcePath;
      return false;
    }
  }
  return true;
}

// Assemble a packed executable: [interpreter bytes][payload][96B trailer].
// The trailer records payloadOff/payloadLen and the payload SHA-256.
inline bool WriteSfxImage(const std::string &interpreterPath, const std::string &payload, const std::string &appTag,
                          const std::string &appVersion, const std::string &outPath, std::string &errOut) {
  std::ifstream in(interpreterPath, std::ios::binary);
  if (!in) {
    errOut = "cannot open interpreter binary: " + interpreterPath;
    return false;
  }
  in.seekg(0, std::ios::end);
  std::streamoff exeLen = in.tellg();
  if (exeLen <= 0) {
    errOut = "interpreter binary is empty: " + interpreterPath;
    return false;
  }
  in.seekg(0, std::ios::beg);

  uint8_t sha[32];
  Sha256(reinterpret_cast<const uint8_t *>(payload.data()), payload.size(), sha);

  std::ofstream out(outPath, std::ios::binary);
  if (!out) {
    errOut = "cannot create packed image: " + outPath;
    return false;
  }
  std::vector<char> buf(65536);
  uint64_t remaining = static_cast<uint64_t>(exeLen);
  while (remaining > 0) {
    size_t want = static_cast<size_t>(remaining < buf.size() ? remaining : buf.size());
    in.read(buf.data(), static_cast<std::streamsize>(want));
    if (in.gcount() != static_cast<std::streamsize>(want)) {
      errOut = "read failed for interpreter binary: " + interpreterPath;
      return false;
    }
    out.write(buf.data(), static_cast<std::streamsize>(want));
    if (!out) {
      errOut = "write failed for packed image: " + outPath;
      return false;
    }
    remaining -= want;
  }

  out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
  if (!out) {
    errOut = "write failed for packed image payload: " + outPath;
    return false;
  }

  uint8_t trailer[kSfxTrailerSize] = {0};
  memcpy(trailer, kSfxMagic, sizeof(kSfxMagic));
  WriteU32LE(trailer + 8, kSfxFormatVersion);
  WriteU32LE(trailer + 12, 0);  // flags: v1 is always uncompressed
  WriteU64LE(trailer + 16, static_cast<uint64_t>(exeLen));
  WriteU64LE(trailer + 24, static_cast<uint64_t>(payload.size()));
  memcpy(trailer + 32, sha, 32);
  std::string tag = appTag.substr(0, 16);
  memcpy(trailer + 64, tag.data(), tag.size());
  // Bytes 80..96 were reserved-zero in the original layout; they now carry
  // the application version (NUL-padded) so the packed form can advertise
  // its release through the environment at run time. Older images keep all
  // zeros there, which parses back as an empty version.
  std::string ver = appVersion.substr(0, 16);
  memcpy(trailer + 80, ver.data(), ver.size());
  out.write(reinterpret_cast<const char *>(trailer), sizeof(trailer));
  out.close();
  if (!out) {
    errOut = "write failed for packed image trailer: " + outPath;
    return false;
  }
#ifndef _WIN32
  // Unix: a packed image must carry the executable bit (the packed app is
  // launched directly, not through the interpreter).
  std::error_code ec;
  fs::permissions(outPath, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                  fs::perm_options::add, ec);
  if (ec) {
    // A silent failure here produced an image the user could not exec with
    // only a bare shell 'Permission denied' as the clue (e.g. noexec mount).
    std::cerr << "warning: cannot set the executable bit on " << outPath << ": " << ec.message() << std::endl;
    ec.clear();
  }
#endif
  return true;
}

// ---------------------------------------------------------------------------
// Extraction cache directory
// ---------------------------------------------------------------------------

// Sanitize an app tag for use inside a directory name.
inline std::string SanitizeAppTag(const std::string &tag) {
  std::string s;
  for (char ch : tag) {
    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_') {
      s.push_back(ch);
    } else {
      s.push_back('_');
    }
  }
  if (s.empty()) {
    s = "app";
  }
  if (s.size() > 32) {
    s.resize(32);
  }
  return s;
}

// Base cache root: $AL_SFX_CACHE_DIR (escape hatch) or the platform
// conventional cache directory + "alang-sfx".
inline std::string ResolveSfxCacheRoot() {
  const char *env = getenv("AL_SFX_CACHE_DIR");
  if (env != nullptr && env[0] != '\0') {
    return env;
  }
  std::string base;
#ifdef _WIN32
  const char *lad = getenv("LOCALAPPDATA");
  if (lad != nullptr && lad[0] != '\0') {
    base = lad;
  } else {
    const char *profile = getenv("USERPROFILE");
    if (profile != nullptr && profile[0] != '\0') {
      base = std::string(profile) + "\\AppData\\Local";
    }
  }
#elif defined(__APPLE__)
  const char *home = getenv("HOME");
  if (home != nullptr && home[0] != '\0') {
    base = std::string(home) + "/Library/Caches";
  }
#else
  const char *xdg = getenv("XDG_CACHE_HOME");
  if (xdg != nullptr && xdg[0] != '\0') {
    base = xdg;
  } else {
    const char *home = getenv("HOME");
    if (home != nullptr && home[0] != '\0') {
      base = std::string(home) + "/.cache";
    }
  }
#endif
  if (base.empty()) {
    base = ".";
  }
  return (fs::path(base) / "alang-sfx").string();
}

// Content-addressed extraction directory for this app+payload.
inline std::string ResolveSfxAppDir(const std::string &appTag, const uint8_t payloadSha[32]) {
  std::string name = SanitizeAppTag(appTag) + "-" + ToHex(payloadSha, 32).substr(0, 16);
  return (fs::path(ResolveSfxCacheRoot()) / name).string();
}

// True when a cache-root entry name is THIS app's extraction directory:
// exactly the sanitized tag, one dash, and the 16 lowercase-hex content-hash
// prefix. A bare tag-prefix match would also retire a sibling app whose tag
// merely extends this one (tag "foo" sweeping "foo-bar-<hash>").
inline bool IsSfxCacheEntryName(const std::string &entryName, const std::string &tag) {
  const std::string prefix = tag + "-";
  if (entryName.compare(0, prefix.size(), prefix) != 0) {
    return false;
  }
  const std::string hash = entryName.substr(prefix.size());
  if (hash.size() != 16) {
    return false;
  }
  for (char ch : hash) {
    const bool hexLower = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    if (!hexLower) {
      return false;
    }
  }
  return true;
}

// The `.complete` marker is public-readable data (the payload sha hex sits in
// the executable's trailer), so a matching marker alone does not prove an
// extraction directory is trustworthy. Require the current euid to own the
// directory and refuse group/world-writable ones on POSIX, and the matching
// owner SID on Windows - a pre-planted cache entry in a shared
// AL_SFX_CACHE_DIR then falls through to a clean error instead of executing
// foreign bytecode.
inline bool SfxCacheDirOwnedByCurrentUser(const std::string &dir) {
#ifdef _WIN32
  // Owner check via the file's security descriptor: the directory must be
  // owned by the SID of the current process token's user, or by one of the
  // token's own enabled groups. An elevated session (an ssh terminal, an
  // admin console) creates objects owned by its Administrators group
  // rather than the user, and that is still our own creation; a planted
  // entry from another account matches neither.
  PACL dacl = nullptr;
  PSECURITY_DESCRIPTOR sd = nullptr;
  PSID owner = nullptr;
  const DWORD queryErr = GetNamedSecurityInfoA(dir.c_str(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr,
                                               &dacl, nullptr, &sd);
  if (queryErr != ERROR_SUCCESS || owner == nullptr || sd == nullptr) {
    if (sd != nullptr) {
      LocalFree(sd);
    }
    return false;
  }
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
    LocalFree(sd);
    return false;
  }
  DWORD len = 0;
  (void)GetTokenInformation(token, TokenUser, nullptr, 0, &len);
  if (len == 0) {
    CloseHandle(token);
    LocalFree(sd);
    return false;
  }
  std::vector<char> tokenBuf(len);
  if (!GetTokenInformation(token, TokenUser, tokenBuf.data(), len, &len)) {
    CloseHandle(token);
    LocalFree(sd);
    return false;
  }
  DWORD groupsLen = 0;
  (void)GetTokenInformation(token, TokenGroups, nullptr, 0, &groupsLen);
  std::vector<char> groupsBuf(groupsLen);
  const bool groupsOk =
    groupsLen != 0 && GetTokenInformation(token, TokenGroups, groupsBuf.data(), groupsLen, &groupsLen) != 0;
  CloseHandle(token);
  const PSID userSid = reinterpret_cast<TOKEN_USER *>(tokenBuf.data())->User.Sid;
  bool owned = userSid != nullptr && EqualSid(owner, userSid) != FALSE;
  if (!owned && groupsOk) {
    const TOKEN_GROUPS *groups = reinterpret_cast<TOKEN_GROUPS *>(groupsBuf.data());
    for (DWORD i = 0; i < groups->GroupCount && !owned; ++i) {
      if ((groups->Groups[i].Attributes & SE_GROUP_ENABLED) != 0 && EqualSid(owner, groups->Groups[i].Sid) != FALSE) {
        owned = true;
      }
    }
  }
  LocalFree(sd);
  return owned;
#else
  struct stat st;
  if (::stat(dir.c_str(), &st) != 0) {
    return false;
  }
  if (!S_ISDIR(st.st_mode)) {
    return false;
  }
  if (st.st_uid != geteuid()) {
    return false;
  }
  if ((st.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
    return false;
  }
  return true;
#endif
}

// Create the cache root when missing. A freshly created root is owner-only;
// an existing root (possibly a shared directory chosen via
// AL_SFX_CACHE_DIR) keeps its permissions.
inline void EnsureSfxCacheRoot() {
  std::error_code ec;
  fs::path root = ResolveSfxCacheRoot();
  if (fs::create_directories(root, ec) && !ec) {
#ifndef _WIN32
    fs::permissions(root, fs::perms::owner_all, fs::perm_options::replace, ec);
    ec.clear();
#endif
  }
}

// ---------------------------------------------------------------------------
// Extraction
// ---------------------------------------------------------------------------

// Check that dir/.complete exists and contains the expected hex sha.
inline bool MarkerComplete(const std::string &dir, const std::string &shaHex) {
  std::ifstream in((fs::path(dir) / kSfxMarkerName).string(), std::ios::binary);
  if (!in) {
    return false;
  }
  std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  while (!content.empty() && (content.back() == '\n' || content.back() == '\r')) {
    content.pop_back();
  }
  return content == shaHex;
}

// Extract every ALPA entry of a validated payload into destDir (which must
// not yet exist, or exist only as a stale incomplete copy). Writes a
// `.complete` marker whose content is the payload sha hex, then atomically
// renames the temp dir into place. Returns false with a message in errOut.
inline bool ExtractPayload(const std::string &exePath, const SfxTrailer &trailer, const std::string &destDir,
                           std::string &errOut) {
  std::ifstream in(exePath, std::ios::binary);
  if (!in) {
    errOut = "cannot open executable: " + exePath;
    return false;
  }
  in.seekg(static_cast<std::streamoff>(trailer.payloadOff));
  std::vector<AlpaEntry> entries;
  if (!ParseAlpaToc(in, entries, errOut)) {
    return false;
  }
  if (!ValidateAlpaEntryBounds(entries, trailer.payloadLen, errOut)) {
    return false;
  }

  std::string shaHex = ToHex(trailer.payloadSha256, 32);
  std::error_code ec;
  EnsureSfxCacheRoot();
  // The temp extraction dir must be created fresh (random suffix, single
  // level): a predictable pid-only name in a shared cache root let another
  // user pre-create it and have the extraction land in their directory.
  std::string tmpDir;
  {
    std::random_device rd;
    for (int attempt = 0; attempt < 8; ++attempt) {
      uint64_t rnd = (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd());
      char suffix[24];
      snprintf(suffix, sizeof(suffix), "%012llx", static_cast<unsigned long long>(rnd));
      std::string candidate = destDir + ".tmp-" + std::to_string(static_cast<long long>(SfxGetPid())) + "-" + suffix;
      ec.clear();
      if (fs::create_directory(candidate, ec) && !ec) {
        tmpDir = candidate;
        break;
      }
      if (attempt == 7) {
        errOut = "cannot create a fresh temp extraction dir under: " + ResolveSfxCacheRoot();
        return false;
      }
    }
  }
#ifndef _WIN32
  // Owner-only extraction dir: loaded bytecode must not be writable by peers.
  fs::permissions(tmpDir, fs::perms::owner_all, fs::perm_options::replace, ec);
  ec.clear();
#endif

  uint8_t buf[65536];
  for (const auto &e : entries) {
    if (!IsSafeEntryName(e.name)) {
      errOut = "unsafe payload entry name rejected: " + e.name;
      fs::remove_all(tmpDir, ec);
      return false;
    }
    fs::path target = fs::path(tmpDir) / fs::path(e.name);
    fs::path parent = target.parent_path();
    if (!parent.empty()) {
      fs::create_directories(parent, ec);
      if (ec) {
        errOut = "cannot create dir for entry " + e.name + ": " + ec.message();
        fs::remove_all(tmpDir, ec);
        return false;
      }
    }
    if (!in.seekg(static_cast<std::streamoff>(trailer.payloadOff + e.dataOff))) {
      errOut = "seek failed for entry " + e.name;
      fs::remove_all(tmpDir, ec);
      return false;
    }
    std::ofstream out(target, std::ios::binary);
    if (!out) {
      errOut = "cannot write entry " + e.name;
      fs::remove_all(tmpDir, ec);
      return false;
    }
    uint32_t crc = 0;
    uint64_t remaining = e.dataLen;
    while (remaining > 0) {
      size_t want = static_cast<size_t>(remaining < sizeof(buf) ? remaining : sizeof(buf));
      in.read(reinterpret_cast<char *>(buf), static_cast<std::streamsize>(want));
      if (in.gcount() != static_cast<std::streamsize>(want)) {
        errOut = "truncated payload data for entry " + e.name;
        out.close();
        fs::remove_all(tmpDir, ec);
        return false;
      }
      out.write(reinterpret_cast<const char *>(buf), static_cast<std::streamsize>(want));
      if (!out) {
        errOut = "write failed for entry " + e.name;
        out.close();
        fs::remove_all(tmpDir, ec);
        return false;
      }
      crc = Crc32Update(crc, buf, want);
      remaining -= want;
    }
    out.close();
    if (e.crc32 != 0 && crc != e.crc32) {
      errOut = "crc mismatch for entry " + e.name;
      fs::remove_all(tmpDir, ec);
      return false;
    }
    if ((e.attrs & kAlpaAttrExecutable) != 0) {
#ifndef _WIN32
      fs::permissions(target, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                      fs::perm_options::add, ec);
      ec.clear();
#endif
    }
  }

  // Completion marker before the atomic rename: a destDir that exists must
  // always contain a valid marker.
  {
    std::ofstream marker(fs::path(tmpDir) / kSfxMarkerName, std::ios::binary);
    if (!marker) {
      errOut = "cannot write completion marker";
      fs::remove_all(tmpDir, ec);
      return false;
    }
    marker << shaHex;
    marker.close();
  }

  ec.clear();
  fs::rename(tmpDir, destDir, ec);
  if (ec) {
    // A concurrent launcher may have finished first; reuse its result when
    // the destination carries a valid marker and is owned by us.
    if (MarkerComplete(destDir, shaHex) && SfxCacheDirOwnedByCurrentUser(destDir)) {
      fs::remove_all(tmpDir, ec);
      return true;
    }
    // Stale incomplete destination (crashed earlier attempt): replace it.
    ec.clear();
    fs::remove_all(destDir, ec);
    ec.clear();
    fs::rename(tmpDir, destDir, ec);
    if (ec) {
      if (MarkerComplete(destDir, shaHex) && SfxCacheDirOwnedByCurrentUser(destDir)) {
        fs::remove_all(tmpDir, ec);
        return true;
      }
      errOut = "cannot finalize extraction dir: " + ec.message();
      fs::remove_all(tmpDir, ec);
      return false;
    }
  }
  return true;
}

// Full flow: validate the trailer, resolve the cache dir and extract if
// needed. On success `extractDir` holds the extraction root.
inline bool ExtractIfNeeded(const std::string &exePath, std::string &extractDir, std::string &errOut) {
  SfxTrailer trailer;
  if (!ValidateSfxFile(exePath, trailer, errOut)) {
    return false;
  }
  std::string destDir = ResolveSfxAppDir(trailer.appTag, trailer.payloadSha256);
  std::string shaHex = ToHex(trailer.payloadSha256, 32);
  if (MarkerComplete(destDir, shaHex) && SfxCacheDirOwnedByCurrentUser(destDir)) {
    extractDir = destDir;
    return true;
  }
  if (!ExtractPayload(exePath, trailer, destDir, errOut)) {
    return false;
  }
  extractDir = destDir;
  return true;
}

// Windows loader quirk: LoadLibrary does NOT search the directory a dependent
// DLL was resolved from. Prepend the extraction root to PATH so bundled DLLs
// (and their third-party dependencies) resolve.
inline void PrependPathEnv(const std::string &dir) {
#ifdef _WIN32
  const char *cur = getenv("PATH");
  std::string nv = dir + ";" + (cur != nullptr ? cur : "");
  _putenv_s("PATH", nv.c_str());
#else
  (void)dir;  // ELF/macOS dyld resolve dependencies relative to the loaded file
#endif
}

}  // namespace sfx
}  // namespace lang

#endif  // __CLI_SELF_EXTRACT_H__
