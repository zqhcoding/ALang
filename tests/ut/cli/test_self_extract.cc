// Unit tests for the self-extracting single-file runtime (lang/cli/self_extract.h).
//
// Assert style, aligned with tests/ut/log. All tests run inside a temp dir
// selected via ALANG_SFX_CACHE_DIR so the per-user cache is untouched.
//
// Build (mirrors tests/run.ps1 / tests/run.sh ut handling):
//   cl.exe /std:c++17 /O2 /EHsc /utf-8 /I<lang> test_self_extract.cc logger.cc
//   g++  -std=c++17 -O2 -I<lang> test_self_extract.cc logger.cc

#include "cli/self_extract.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

using namespace lang::sfx;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static void SetEnvVar(const char *name, const char *value) {
#ifdef _WIN32
  _putenv_s(name, value);
#else
  setenv(name, value, 1);
#endif
}

static int TestPid() {
#ifdef _WIN32
  return static_cast<int>(GetCurrentProcessId());
#else
  return static_cast<int>(getpid());
#endif
}

// Unique temp root for this process.
static std::string MakeTempRoot() {
  std::string base;
#ifdef _WIN32
  const char *tmp = getenv("TEMP");
  base = (tmp != nullptr && tmp[0] != '\0') ? tmp : ".";
#else
  base = "/tmp";
#endif
  std::string dir = base + "/alang_sfx_ut_" + std::to_string(TestPid());
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir, ec);
  assert(!ec);
  return dir;
}

static void WriteFileBytes(const std::string &path, const std::string &data) {
  std::ofstream out(path, std::ios::binary);
  assert(out);
  out.write(data.data(), static_cast<std::streamsize>(data.size()));
  assert(out);
}

static std::string ReadFileBytes(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  assert(in);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

static std::string Sha256Hex(const std::string &data) {
  uint8_t sha[32];
  Sha256(reinterpret_cast<const uint8_t *>(data.data()), data.size(), sha);
  return ToHex(sha, 32);
}

// Build the byte image of a fake packed executable:
// [prefix bytes][ALPA payload with entries][96B trailer].
static std::string BuildSfxImage(const std::string &prefix, const std::vector<AlpaEntry> &entries,
                                 const std::vector<std::string> &payloads, const std::string &appTag) {
  assert(entries.size() == payloads.size());

  // Assign data offsets (relative to payload start; TOC is written first).
  std::vector<AlpaEntry> laid = entries;
  uint64_t off = 16 + AlpaTocSize(laid);
  for (size_t i = 0; i < laid.size(); ++i) {
    laid[i].dataOff = off;
    laid[i].dataLen = payloads[i].size();
    laid[i].crc32 = Crc32Update(0, reinterpret_cast<const uint8_t *>(payloads[i].data()), payloads[i].size());
    off += payloads[i].size();
  }

  std::string payload;
  WriteAlpaHeaderAndToc(payload, laid);
  for (const auto &p : payloads) {
    payload.append(p);
  }

  std::string image = prefix + payload;
  uint8_t trailer[96] = {0};
  memcpy(trailer, kSfxMagic, 8);
  WriteU32LE(trailer + 8, kSfxFormatVersion);
  WriteU32LE(trailer + 12, 0);  // flags
  WriteU64LE(trailer + 16, static_cast<uint64_t>(prefix.size()));
  WriteU64LE(trailer + 24, payload.size());
  uint8_t sha[32];
  Sha256(reinterpret_cast<const uint8_t *>(payload.data()), payload.size(), sha);
  memcpy(trailer + 32, sha, 32);
  strncpy(reinterpret_cast<char *>(trailer + 64), appTag.c_str(), 16);
  image.append(reinterpret_cast<const char *>(trailer), sizeof(trailer));
  return image;
}

// ---------------------------------------------------------------------------
// Hash primitives (known test vectors)
// ---------------------------------------------------------------------------

static void TestSha256AndCrc32() {
  // SHA-256("abc") per FIPS 180-4.
  uint8_t sha[32];
  Sha256(reinterpret_cast<const uint8_t *>("abc"), 3, sha);
  assert(ToHex(sha, 32) ==
         "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

  // SHA-256 of 1,000,000 x 'a' (streaming path, exercises multi-block update).
  Sha256Ctx ctx;
  Sha256Init(&ctx);
  std::string chunk(10000, 'a');
  for (int i = 0; i < 100; ++i) {
    Sha256Update(&ctx, reinterpret_cast<const uint8_t *>(chunk.data()), chunk.size());
  }
  uint8_t big[32];
  Sha256Final(&ctx, big);
  assert(ToHex(big, 32) ==
         "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

  // CRC-32("123456789") == 0xCBF43926 (IEEE 802.3 check value).
  assert(Crc32Update(0, reinterpret_cast<const uint8_t *>("123456789"), 9) == 0xCBF43926u);
  // Incremental CRC equals one-shot CRC.
  uint32_t part = Crc32Update(0, reinterpret_cast<const uint8_t *>("12345"), 5);
  part = Crc32Update(part, reinterpret_cast<const uint8_t *>("6789"), 4);
  assert(part == 0xCBF43926u);

  // Little-endian round trips.
  uint8_t buf[8];
  WriteU32LE(buf, 0xDEADBEEFu);
  assert(ReadU32LE(buf) == 0xDEADBEEFu);
  WriteU64LE(buf, 0x1122334455667788ull);
  assert(ReadU64LE(buf) == 0x1122334455667788ull);
  WriteU16LE(buf, 0xBEEFu);
  assert(ReadU16LE(buf) == 0xBEEFu);
}

// ---------------------------------------------------------------------------
// Trailer parse / validate
// ---------------------------------------------------------------------------

static void TestTrailerRoundTrip() {
  std::string root = MakeTempRoot();
  std::string exe = root + "/app.exe";
  WriteFileBytes(exe, BuildSfxImage("MZ-fake-prefix", {{"main.alc"}, {"mod/inner.alc"}},
                                   {"hello", "world"}, "lama"));

  SfxTrailer t;
  std::string err;
  assert(ValidateSfxFile(exe, t, err));
  assert(t.formatVer == kSfxFormatVersion);
  assert(t.flags == 0);
  assert(t.payloadOff == 14);  // strlen("MZ-fake-prefix")
  assert(t.appTag == "lama");

  // Quick probe agrees.
  assert(DetectSfxTrailer(exe));
}

static void TestTrailerCorruption() {
  std::string root = MakeTempRoot();
  std::string exe = root + "/app.exe";
  std::string image = BuildSfxImage("", {{"main.alc"}}, {"aaa"}, "lama");
  WriteFileBytes(exe, image);

  SfxTrailer t;
  std::string err;

  // (a) Flip one payload byte: sha must reject it.
  image[10] ^= 0xFF;
  WriteFileBytes(exe, image);
  assert(!ValidateSfxFile(exe, t, err));
  assert(err.find("SHA-256") != std::string::npos);
  image[10] ^= 0xFF;

  // (b) Corrupt the trailer magic: rejected as non-SFX.
  image[image.size() - 96] = 'X';
  WriteFileBytes(exe, image);
  assert(!ValidateSfxFile(exe, t, err));
  assert(!DetectSfxTrailer(exe));
  image[image.size() - 96] = 'A';

  // (c) Tamper with the stored payload length: range check rejects it.
  size_t lenField = image.size() - 96 + 24;
  image[lenField] += 1;
  WriteFileBytes(exe, image);
  assert(!ValidateSfxFile(exe, t, err));
  assert(err.find("mismatch") != std::string::npos);

  // (d) Set an unknown flag bit: parse must reject (forward-compat guard).
  WriteFileBytes(exe, BuildSfxImage("", {{"main.alc"}}, {"aaa"}, "lama"));
  size_t flagsField = image.size() - 96 + 12;
  image[flagsField] = 0x04;  // bit2 = unknown
  WriteFileBytes(exe, image);
  assert(!ValidateSfxFile(exe, t, err));

  // (e) Non-zero reserved byte: parse must reject.
  WriteFileBytes(exe, BuildSfxImage("", {{"main.alc"}}, {"aaa"}, "lama"));
  image[image.size() - 96 + 85] = 1;
  WriteFileBytes(exe, image);
  assert(!ValidateSfxFile(exe, t, err));

  // (f) A plain interpreter binary (no trailer at all) must not validate.
  std::string plain = root + "/plain.exe";
  WriteFileBytes(plain, "just an al binary, no trailer here");
  assert(!ValidateSfxFile(plain, t, err));
  assert(!DetectSfxTrailer(plain));
}

// ---------------------------------------------------------------------------
// ALPA TOC round trip + entry-name safety
// ---------------------------------------------------------------------------

static void TestAlpaTocRoundTrip() {
  std::vector<AlpaEntry> entries = {
    {"main.alc", 0, 10, 0x11111111, 0},
    {"mod/inner.alc", 10, 20, 0x22222222, kAlpaAttrExecutable},
    {"logging.alc", 30, 1, 0x33333333, 0},
  };
  std::string blob;
  WriteAlpaHeaderAndToc(blob, entries);
  assert(blob.size() == 16 + AlpaTocSize(entries));

  std::istringstream in(blob);
  std::vector<AlpaEntry> parsed;
  std::string err;
  assert(ParseAlpaToc(in, parsed, err));
  assert(parsed.size() == entries.size());
  for (size_t i = 0; i < entries.size(); ++i) {
    assert(parsed[i].name == entries[i].name);
    assert(parsed[i].dataOff == entries[i].dataOff);
    assert(parsed[i].dataLen == entries[i].dataLen);
    assert(parsed[i].crc32 == entries[i].crc32);
    assert(parsed[i].attrs == entries[i].attrs);
  }

  // Truncated TOC must fail.
  std::istringstream cut(blob.substr(0, blob.size() - 4));
  std::vector<AlpaEntry> partial;
  assert(!ParseAlpaToc(cut, partial, err));

  // Bad magic must fail.
  std::string bad = blob;
  bad[0] = 'X';
  std::istringstream badIn(bad);
  std::vector<AlpaEntry> badOut;
  assert(!ParseAlpaToc(badIn, badOut, err));

  // Implausible entry count must fail (count * 26 > tocSize).
  std::string bogus = blob;
  WriteU32LE(reinterpret_cast<uint8_t *>(&bogus[8]), 100000u);  // count
  std::istringstream bogusIn(bogus);
  std::vector<AlpaEntry> bogusOut;
  assert(!ParseAlpaToc(bogusIn, bogusOut, err));
}

static void TestEntryNameSafety() {
  // Accepted forms: clean relative '/'-separated paths.
  assert(IsSafeEntryName("main.alc"));
  assert(IsSafeEntryName("subpkg/helper.alc"));
  assert(IsSafeEntryName("a/b/c/d.txt"));
  assert(IsSafeEntryName(".complete"));

  // Traversal and absolute paths.
  assert(!IsSafeEntryName("../evil"));
  assert(!IsSafeEntryName("a/../../evil"));
  assert(!IsSafeEntryName("a/../b"));
  assert(!IsSafeEntryName(".."));
  assert(!IsSafeEntryName("."));
  assert(!IsSafeEntryName("a/./b"));
  assert(!IsSafeEntryName("/abs/path"));
  // Windows separators and drive letters / ADS.
  assert(!IsSafeEntryName("a\\b.alc"));
  assert(!IsSafeEntryName("C:evil"));
  assert(!IsSafeEntryName("a:b"));
  // Empty / double slash / control chars.
  assert(!IsSafeEntryName(""));
  assert(!IsSafeEntryName("a//b"));
  assert(!IsSafeEntryName("a/"));
  assert(!IsSafeEntryName(std::string("bad\0name", 8)));
  assert(!IsSafeEntryName("bad\nname"));
}

// ---------------------------------------------------------------------------
// Cache dir resolution (env injection covers all platforms)
// ---------------------------------------------------------------------------

static void TestCacheDirResolution() {
  // ALANG_SFX_CACHE_DIR is the escape hatch and must win.
  SetEnvVar("ALANG_SFX_CACHE_DIR", "/custom/sfx-root");
  std::string root = ResolveSfxCacheRoot();
  assert(root == "/custom/sfx-root");

  // App dir: <root>/<tag>-<sha16>, tag sanitized, sha16 = first 16 hex chars.
  uint8_t sha[32] = {0xDE, 0xAD, 0xBE, 0xEF};
  std::string hex16 = ToHex(sha, 32).substr(0, 16);
  assert(hex16 == "deadbeef00000000");
  std::string appDir = ResolveSfxAppDir("lama", sha);
  assert(fs::path(appDir).filename().string() == "lama-" + hex16);
  assert(fs::path(appDir).parent_path() == fs::path(root));

  // Unsafe tag characters are replaced; empty tag becomes "app"; the tag can
  // never introduce an extra path separator (checked on the last component).
  assert(SanitizeAppTag("my app/1.0") == "my_app_1_0");
  assert(SanitizeAppTag("") == "app");
  std::string safeDir = ResolveSfxAppDir("weird tag/../x", sha);
  assert(fs::path(safeDir).filename().string().find("weird_tag____x-") == 0);
  std::string leaf = fs::path(safeDir).filename().string();
  assert(leaf.find('/') == std::string::npos && leaf.find('\\') == std::string::npos);

  SetEnvVar("ALANG_SFX_CACHE_DIR", "");
}

// ---------------------------------------------------------------------------
// End-to-end extraction flow
// ---------------------------------------------------------------------------

static void TestExtractFlow() {
  std::string root = MakeTempRoot();
  SetEnvVar("ALANG_SFX_CACHE_DIR", root.c_str());

  std::string exe = root + "/app.exe";
  WriteFileBytes(exe, BuildSfxImage("PREFIXBIN",
                                    {{"main.alc"}, {"sub/inner.alc"}, {"logging.alc"}},
                                    {"MAIN-BYTES", "INNER-BYTES", "LOG-BYTES"}, "lama"));

  std::string extractDir;
  std::string err;
  assert(ExtractIfNeeded(exe, extractDir, err));
  assert(!extractDir.empty());

  // Directory layout: appTag-sha16 under the injected cache root.
  assert(fs::path(extractDir).filename().string().find("lama-") == 0);
  assert(fs::path(extractDir).parent_path() == fs::path(root));

  // All entries materialized with exact content (nested dir created).
  assert(ReadFileBytes(extractDir + "/main.alc") == "MAIN-BYTES");
  assert(ReadFileBytes(extractDir + "/sub/inner.alc") == "INNER-BYTES");
  assert(ReadFileBytes(extractDir + "/logging.alc") == "LOG-BYTES");

  // Marker content = payload sha (payload spans prefix..trailer).
  std::string image = ReadFileBytes(exe);
  std::string payloadRange = image.substr(9, image.size() - 9 - 96);
  assert(ReadFileBytes(extractDir + "/.complete") == Sha256Hex(payloadRange));
  assert(MarkerComplete(extractDir, Sha256Hex(payloadRange)));

  // Hot start: second call hits the marker and returns the same dir without
  // re-extracting (verified by mutating an extracted file - it must survive).
  WriteFileBytes(extractDir + "/main.alc", "CACHED");
  std::string hotDir;
  assert(ExtractIfNeeded(exe, hotDir, err));
  assert(hotDir == extractDir);
  assert(ReadFileBytes(hotDir + "/main.alc") == "CACHED");
}

static void TestExtractConcurrentIdempotent() {
  std::string root = MakeTempRoot();
  SetEnvVar("ALANG_SFX_CACHE_DIR", root.c_str());

  std::string exe = root + "/app.exe";
  std::string image = BuildSfxImage("", {{"main.alc"}}, {"DATA"}, "lama");
  WriteFileBytes(exe, image);

  SfxTrailer t;
  std::string err;
  assert(ValidateSfxFile(exe, t, err));

  std::string destDir = ResolveSfxAppDir(t.appTag, t.payloadSha256);
  std::string shaHex = Sha256Hex(image.substr(0, image.size() - 96));

  // Simulate a concurrent launcher that already finished extraction:
  // destination exists with a valid marker but without e.g. main.alc.
  fs::create_directories(destDir);
  WriteFileBytes(destDir + "/.complete", shaHex);

  // ExtractPayload must detect the finished destination and reuse it instead
  // of failing on the rename race.
  assert(ExtractPayload(exe, t, destDir, err));
  assert(ReadFileBytes(destDir + "/.complete") == shaHex);
  // No temp dirs left behind.
  for (const auto &it : fs::directory_iterator(root)) {
    assert(it.path().filename().string().find(".tmp-") == std::string::npos);
  }
}

static void TestExtractCorruptionLeavesNoPartialDir() {
  std::string root = MakeTempRoot();
  SetEnvVar("ALANG_SFX_CACHE_DIR", root.c_str());

  std::string exe = root + "/app.exe";
  std::string image = BuildSfxImage("", {{"main.alc"}}, {"DATA"}, "lama");
  image[3] ^= 0xFF;  // corrupt payload (TOC area)
  WriteFileBytes(exe, image);

  std::string extractDir;
  std::string err;
  assert(!ExtractIfNeeded(exe, extractDir, err));
  assert(extractDir.empty());

  // No extraction dir and no temp dirs may remain.
  for (const auto &it : fs::directory_iterator(root)) {
    std::string name = it.path().filename().string();
    assert(name.find("lama-") == std::string::npos);
    assert(name.find(".tmp-") == std::string::npos);
  }
}

int main() {
  TestSha256AndCrc32();
  TestTrailerRoundTrip();
  TestTrailerCorruption();
  TestAlpaTocRoundTrip();
  TestEntryNameSafety();
  TestCacheDirResolution();
  TestExtractFlow();
  TestExtractConcurrentIdempotent();
  TestExtractCorruptionLeavesNoPartialDir();
  printf("ALL lang::sfx self-extract tests passed\n");
  return 0;
}
