// Unit tests for the self-extracting single-file runtime (lang/cli/self_extract.h).
//
// Assert style, aligned with tests/ut/log. All tests run inside a temp dir
// selected via AL_SFX_CACHE_DIR so the per-user cache is untouched.
//
// Build (mirrors tests/run.ps1 / tests/run.sh ut handling):
//   cl.exe /std:c++17 /O2 /EHsc /utf-8 /I<lang> test_self_extract.cc logger.cc
//   g++  -std=c++17 -O2 -I<lang> test_self_extract.cc logger.cc
// __FILE__ must be an absolute path for the e2e repo-root derivation.

#include "cli/self_extract.h"
#include "cli/app_install.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

using namespace lang::sfx;
// Note: bare `lang::appinstall::X` through a using-directive is not resolved by
// AppleClang, so the lifecycle namespace is referenced fully qualified.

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
  assert(WriteAlpaHeaderAndToc(payload, laid));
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
  assert(ToHex(sha, 32) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

  // SHA-256 of 1,000,000 x 'a' (streaming path, exercises multi-block update).
  Sha256Ctx ctx;
  Sha256Init(&ctx);
  std::string chunk(10000, 'a');
  for (int i = 0; i < 100; ++i) {
    Sha256Update(&ctx, reinterpret_cast<const uint8_t *>(chunk.data()), chunk.size());
  }
  uint8_t big[32];
  Sha256Final(&ctx, big);
  assert(ToHex(big, 32) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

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
  WriteFileBytes(exe, BuildSfxImage("MZ-fake-prefix", {{"main.alc"}, {"mod/inner.alc"}}, {"hello", "world"}, "lama"));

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
  assert(WriteAlpaHeaderAndToc(blob, entries));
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
  // AL_SFX_CACHE_DIR is the escape hatch and must win.
  SetEnvVar("AL_SFX_CACHE_DIR", "/custom/sfx-root");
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

  SetEnvVar("AL_SFX_CACHE_DIR", "");
}

// The extraction-cache entry name shape is exact: <tag>-<16 lowercase hex>.
// A bare tag-prefix match swept sibling apps whose tag merely extends this
// one (tag "foo" deleting "foo-bar-<hash>").
static void TestSfxCacheEntryNameMatching() {
  assert(IsSfxCacheEntryName("tide-deadbeef00000000", "tide"));
  assert(IsSfxCacheEntryName("my_app_1_0-abcdef0123456789", "my_app_1_0"));
  // Sibling-tag shapes must not match.
  assert(!IsSfxCacheEntryName("tide-bar-deadbeef00000000", "tide"));
  assert(!IsSfxCacheEntryName("tideish-deadbeef00000000", "tide"));
  // Hash-part shape guards: wrong length, non-hex, uppercase, extra tail.
  assert(!IsSfxCacheEntryName("tide-deadbeef0000000", "tide"));
  assert(!IsSfxCacheEntryName("tide-deadbeef000000000", "tide"));
  assert(!IsSfxCacheEntryName("tide-deadbeef0000000g", "tide"));
  assert(!IsSfxCacheEntryName("tide-DEADBEEF00000000", "tide"));
  assert(!IsSfxCacheEntryName("tide-deadbeef00000000extra", "tide"));
  // No dash / empty tag / bare tag without hash.
  assert(!IsSfxCacheEntryName("tide", "tide"));
  assert(!IsSfxCacheEntryName("tide-", "tide"));
  assert(!IsSfxCacheEntryName("other-deadbeef00000000", "tide"));
  printf("cache entry name shape: OK\n");
}

// ---------------------------------------------------------------------------
// End-to-end extraction flow
// ---------------------------------------------------------------------------

static void TestExtractFlow() {
  std::string root = MakeTempRoot();
  SetEnvVar("AL_SFX_CACHE_DIR", root.c_str());

  std::string exe = root + "/app.exe";
  WriteFileBytes(exe, BuildSfxImage("PREFIXBIN", {{"main.alc"}, {"sub/inner.alc"}, {"logging.alc"}},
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
  SetEnvVar("AL_SFX_CACHE_DIR", root.c_str());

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
  SetEnvVar("AL_SFX_CACHE_DIR", root.c_str());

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

// ---------------------------------------------------------------------------
// End-to-end: pack a real interpreter + bundle and run it as a child process.
//
// Requires a built interpreter (env AL_TEST_BIN or <repo>/output/bin/al*); skips
// with a notice when unavailable so the pure-unit part always stays green.
// ---------------------------------------------------------------------------

static int RunCapture(const std::string &cmd, std::string &out) {
  // _popen runs via `cmd /c`, which strips the first and last quote when the
  // command starts with a quoted path and has more quotes (breaking the last
  // argument and the redirect). The extra outer quote pair takes the strip.
  std::string wrapped = "\"" + cmd + "\"";
#ifdef _WIN32
  FILE *pipe = _popen(wrapped.c_str(), "rb");
#else
  FILE *pipe = popen(cmd.c_str(), "r");
#endif
  if (pipe == nullptr) {
    return -1;
  }
  char buf[4096];
  size_t got;
  while ((got = fread(buf, 1, sizeof(buf), pipe)) > 0) {
    out.append(buf, got);
  }
#ifdef _WIN32
  int rc = _pclose(pipe);
#else
  int rc = pclose(pipe);
#endif
  return rc;
}

static std::string Quote(const std::string &p) { return "\"" + p + "\""; }

static void ExpectOut(const std::string &out, const std::string &needle) {
  if (out.find(needle) == std::string::npos) {
    fprintf(stderr, "output missing \"%s\", captured:\n%s\n", needle.c_str(), out.c_str());
    fflush(stderr);
  }
  assert(out.find(needle) != std::string::npos);
}

static std::vector<std::string> ListDir(const std::string &dir) {
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto &it : fs::directory_iterator(dir, ec)) {
    names.push_back(it.path().filename().string());
  }
  return names;
}

static void TestEndToEndPackAndRun() {
  // Repo root derived from __FILE__ (compiled with an absolute path):
  // <repo>/tests/ut/cli/test_self_extract.cc -> <repo>.
  fs::path thisFile = __FILE__;
  fs::path repoRoot = thisFile.parent_path().parent_path().parent_path().parent_path();
#ifdef _WIN32
  fs::path alPath = repoRoot / "output" / "bin" / "al.exe";
#else
  fs::path alPath = repoRoot / "output" / "bin" / "al";
#endif
  const char *envBin = getenv("AL_TEST_BIN");
  if (envBin != nullptr && envBin[0] != '\0') {
    alPath = envBin;
  }
  fs::path fixtureDir = thisFile.parent_path() / "sfx_e2e";
  fs::path libDir = repoRoot / "output" / "lib";
  std::error_code ec;
  if (!fs::is_regular_file(alPath, ec) || !fs::is_directory(fixtureDir, ec) || !fs::is_directory(libDir, ec)) {
    printf("SKIP: e2e pack test needs a built interpreter + output/lib (%s)\n", alPath.string().c_str());
    return;
  }

  fs::path ws = fs::path(MakeTempRoot()) / "e2e";
  fs::remove_all(ws, ec);
  fs::create_directories(ws / "src", ec);
  fs::create_directories(ws / "cache", ec);
  assert(!ec);

  // 1. Copy fixture sources to a scratch dir and build the .alb bundle there.
  for (const auto &it : fs::directory_iterator(fixtureDir, ec)) {
    if (it.path().extension() == ".al") {
      fs::copy_file(it.path(), ws / "src" / it.path().filename(), fs::copy_options::overwrite_existing, ec);
      assert(!ec);
    }
  }
  std::string out;
  // Options must precede the positional script path: the Windows option
  // parser stops option scanning at the first non-option argument.
  std::string bundleCmd = Quote(alPath.string()) + " -B --bundle-output " + Quote((ws / "bundle").string()) + " " +
                          Quote((ws / "src" / "main.al").string()) + " 2>&1";
  int rc = RunCapture(bundleCmd, out);
  if (rc != 0) {
    fprintf(stderr, "bundle command failed rc=%d:\n%s\n", rc, out.c_str());
    fflush(stderr);
  }
  assert(rc == 0);
  bool mainAlcOk = fs::is_regular_file(ws / "bundle" / "main.alc", ec);
  if (!mainAlcOk) {
    fprintf(stderr, "bundle main.alc missing, cmd output:\n%s\nws=%s\n", out.c_str(), ws.string().c_str());
    fflush(stderr);
  }
  assert(mainAlcOk);
  assert(fs::is_regular_file(ws / "bundle" / "helper.alc", ec));
  assert(fs::is_regular_file(ws / "bundle" / "manifest.alb", ec));

  // 2. Simulate a clean target machine: the compiled-from sources are gone.
  fs::remove_all(ws / "src", ec);

  // 3. Build the payload: bundle + interpreter runtime files (output/lib:
  //    stdlib logging.alc + native module DLLs/SOs).
  std::string err;
  std::vector<AlpaSource> sources;
  // A packed helper binary carries the executable bit on disk; the payload
  // must record it so the extraction restores it (a helper without +x dies
  // with Permission denied when the app derives it).
  fs::path helper = ws / "bundle" / "helper-bin";
  WriteFileBytes(helper.string(), "#!/bin/sh\necho helper\n");
#ifndef _WIN32
  fs::permissions(helper, fs::perms::owner_all | fs::perms::group_exec | fs::perms::others_exec,
                  fs::perm_options::replace, ec);
  assert(!ec);
#endif
  assert(CollectDirSources((ws / "bundle").string(), sources, err));
  bool helperMarked = false;
  for (const auto &s : sources) {
    if (s.name == "helper-bin") {
      helperMarked = s.executable;
    }
  }
#ifndef _WIN32
  assert(helperMarked);
#else
  (void)helperMarked;
#endif
  std::vector<AlpaSource> libSources;
  assert(CollectDirSources(libDir.string(), libSources, err));
  sources.insert(sources.end(), libSources.begin(), libSources.end());
  std::sort(sources.begin(), sources.end(), [](const AlpaSource &a, const AlpaSource &b) { return a.name < b.name; });

  std::string payload;
  assert(BuildAlpaPayload(sources, payload, err));
  fs::path packedExe = ws / "packed";
#ifdef _WIN32
  packedExe += ".exe";
#endif
  assert(WriteSfxImage(alPath.string(), payload, "sfxe2e", "1.0.0-ut", packedExe.string(), err));

  SfxTrailer t;
  assert(ValidateSfxFile(packedExe.string(), t, err));
  assert(t.appTag == "sfxe2e");
  assert(t.payloadLen == payload.size());

  // 4. Cold start with an isolated cache root. Plain positionals reach the
  //    embedded program directly -- no separator is needed (the packed-app
  //    contract: everything except the reserved lifecycle actions is an app
  //    argument, in order).
  SetEnvVar("AL_SFX_CACHE_DIR", (ws / "cache").string().c_str());
  std::string runCmd = Quote(packedExe.string()) + " one two 2>&1";
  out.clear();
  rc = RunCapture(runCmd, out);
  if (rc != 0) {
    fprintf(stderr, "cold-start run failed rc=%d:\n%s\n", rc, out.c_str());
    fflush(stderr);
  }
  assert(rc == 0);
  ExpectOut(out, "sfx-e2e:main");
  ExpectOut(out, "add=5");
  ExpectOut(out, "tag=helper-v1");
  ExpectOut(out, "lvl=20");  // stdlib logging.alc loaded
  ExpectOut(out, "argc=3");
  ExpectOut(out, "argv1=one");
  ExpectOut(out, "argv2=two");
  ExpectOut(out, "sfx-e2e:done");

  // `--` carries no special meaning in packed mode: it is forwarded to the
  // app like any other argument.
  out.clear();
  rc = RunCapture(std::string(Quote(packedExe.string())) + " -- one 2>&1", out);
  assert(rc == 0);
  ExpectOut(out, "argc=3");
  ExpectOut(out, "argv1=--");
  ExpectOut(out, "argv2=one");

  // Option-shaped tokens are app arguments too; `--key value` is parsed into
  // sys.opts by the runtime (same script-arg rules as al script.al).
  out.clear();
  rc = RunCapture(std::string(Quote(packedExe.string())) + " --key value pos 2>&1", out);
  assert(rc == 0);
  ExpectOut(out, "argc=4");
  ExpectOut(out, "argv1=--key");
  ExpectOut(out, "opts=");

  // The reserved interpreter words are plain app arguments in packed mode:
  // a dispatch of `run` or `--capability-scan` before the payload probe
  // would let `myapp run /tmp/evil.al` execute an arbitrary script outside
  // the embedded bundle. Both must reach the app verbatim.
  out.clear();
  rc = RunCapture(std::string(Quote(packedExe.string())) + " run /tmp/evil.al 2>&1", out);
  assert(rc == 0);
  ExpectOut(out, "argc=3");
  ExpectOut(out, "argv1=run");
  ExpectOut(out, "argv2=/tmp/evil.al");

  out.clear();
  rc = RunCapture(std::string(Quote(packedExe.string())) + " --capability-scan x.al 2>&1", out);
  assert(rc == 0);
  ExpectOut(out, "argc=3");
  ExpectOut(out, "argv1=--capability-scan");
  ExpectOut(out, "argv2=x.al");

  // The packed helper binary's executable bit survived extraction (POSIX).
#ifndef _WIN32
  fs::path extractedHelper = ws / "cache" / "sfxe2e-deadbeef00000000" / "helper-bin";
  {
    // The extraction dir name is content-addressed; locate it by prefix.
    std::error_code iterEc;
    fs::path found;
    for (const auto &entry : fs::directory_iterator(ws / "cache", iterEc)) {
      const std::string nm = entry.path().filename().string();
      if (nm.rfind("sfxe2e-", 0) == 0) {
        found = entry.path() / "helper-bin";
        break;
      }
    }
    assert(!found.empty());
    extractedHelper = found;
    std::error_code permEc;
    const auto perms = fs::status(extractedHelper, permEc).permissions();
    assert(!permEc);
    assert((perms & fs::perms::owner_exec) != fs::perms::none);
  }
#endif

  // Interpreter runtime flags do not exist in packed mode: `-j` reaches the
  // app as a plain argument instead of toggling the JIT.
  out.clear();
  rc = RunCapture(std::string(Quote(packedExe.string())) + " -j dir 2>&1", out);
  assert(rc == 0);
  ExpectOut(out, "argc=3");
  ExpectOut(out, "argv1=-j");
  ExpectOut(out, "argv2=dir");

  // --version on a packed app reports the app tag and version from the
  // trailer, not the interpreter version.
  out.clear();
  rc = RunCapture(std::string(Quote(packedExe.string())) + " --version 2>&1", out);
  assert(rc == 0);
  ExpectOut(out, "sfxe2e 1.0.0-ut");

  // The reserved lifecycle actions stay exclusive: no other argument may
  // accompany them.
  out.clear();
  rc = RunCapture(std::string(Quote(packedExe.string())) + " --install one 2>&1", out);
  assert(rc != 0);
  out.clear();
  rc = RunCapture(std::string(Quote(packedExe.string())) + " --install --uninstall 2>&1", out);
  assert(rc != 0);
  out.clear();
  rc = RunCapture(std::string(Quote(packedExe.string())) + " --version extra 2>&1", out);
  assert(rc != 0);
  // --version paired with another terminal action must be rejected too, not
  // silently resolved in favor of --version.
  out.clear();
  rc = RunCapture(std::string(Quote(packedExe.string())) + " --version --install 2>&1", out);
  assert(rc != 0);
  ExpectOut(out, "mutually exclusive");
  out.clear();
  rc = RunCapture(std::string(Quote(packedExe.string())) + " --version --uninstall 2>&1", out);
  assert(rc != 0);
  ExpectOut(out, "mutually exclusive");

  // Extraction root layout: one content-addressed dir with the pack set.
  std::vector<std::string> cacheDirs = ListDir((ws / "cache").string());
  assert(cacheDirs.size() == 1);
  std::string extractRoot = (fs::path(ws / "cache") / cacheDirs[0]).string();
  assert(cacheDirs[0].find("sfxe2e-") == 0);
  assert(fs::is_regular_file(fs::path(extractRoot) / "main.alc", ec));
  assert(fs::is_regular_file(fs::path(extractRoot) / "manifest.alb", ec));
  assert(fs::is_regular_file(fs::path(extractRoot) / "logging.alc", ec));
  assert(MarkerComplete(extractRoot, ToHex(t.payloadSha256, 32)));
  assert(fs::is_regular_file(fs::path(extractRoot) / ".complete", ec));

  // 5. Hot start: second run reuses the same extraction dir (no re-extract).
  out.clear();
  rc = RunCapture(runCmd, out);
  if (rc != 0) {
    fprintf(stderr, "hot-start run failed rc=%d:\n%s\n", rc, out.c_str());
    fflush(stderr);
  }
  assert(rc == 0);
  ExpectOut(out, "sfx-e2e:main");
  assert(ListDir((ws / "cache").string()).size() == 1);

  // 6. Corruption: flip one payload byte -> explicit error, non-zero exit,
  //    and no new cache dirs (no half-extracted state).
  fs::path badExe = ws / "packed_bad.exe";
  // Copy the packed image first (copy_file preserves permissions): the
  // corrupted copy must stay executable on POSIX. Writing a fresh file via
  // ofstream drops the exec bit, so the shell would fail with "Permission
  // denied" (exit 126) before the runtime's corruption message is printed.
  fs::copy_file(packedExe, badExe, fs::copy_options::overwrite_existing, ec);
  assert(!ec);
  std::string image = ReadFileBytes(badExe.string());
  image[image.size() - kSfxTrailerSize - 7] ^= 0xFF;
  WriteFileBytes(badExe.string(), image);
  out.clear();
  rc = RunCapture(Quote(badExe.string()) + " 2>&1", out);
  assert(rc != 0);
  ExpectOut(out, "self-extracting");
  assert(ListDir((ws / "cache").string()).size() == 1);

  SetEnvVar("AL_SFX_CACHE_DIR", "");
  printf("e2e pack+run: OK\n");
}

// ---------------------------------------------------------------------------
// End-to-end: pack via the real CLI (`al --pack`) and run the packed app.
//
// Exercises the full packer path (BuildBundleDir + runtime closure collection
// + dependency closure + SFX assembly) and the packed-app execution path.
// Same availability gate as TestEndToEndPackAndRun.
// ---------------------------------------------------------------------------

static void TestPackCommandE2E() {
  fs::path thisFile = __FILE__;
  fs::path repoRoot = thisFile.parent_path().parent_path().parent_path().parent_path();
#ifdef _WIN32
  fs::path alPath = repoRoot / "output" / "bin" / "al.exe";
#else
  fs::path alPath = repoRoot / "output" / "bin" / "al";
#endif
  const char *envBin = getenv("AL_TEST_BIN");
  if (envBin != nullptr && envBin[0] != '\0') {
    alPath = envBin;
  }
  fs::path fixtureDir = thisFile.parent_path() / "sfx_e2e";
  fs::path libDir = repoRoot / "output" / "lib";
  std::error_code ec;
  if (!fs::is_regular_file(alPath, ec) || !fs::is_directory(fixtureDir, ec) || !fs::is_directory(libDir, ec)) {
    printf("SKIP: --pack e2e test needs a built interpreter + output/lib (%s)\n", alPath.string().c_str());
    return;
  }

  fs::path ws = fs::path(MakeTempRoot()) / "packcmd";
  fs::remove_all(ws, ec);
  fs::create_directories(ws / "src", ec);
  fs::create_directories(ws / "cache", ec);
  assert(!ec);

  for (const auto &it : fs::directory_iterator(fixtureDir, ec)) {
    if (it.path().extension() == ".al") {
      fs::copy_file(it.path(), ws / "src" / it.path().filename(), fs::copy_options::overwrite_existing, ec);
      assert(!ec);
    }
  }

  // 1. Pack via the CLI. Options must precede the positional script path;
  //    -o names the output (app tag = its basename).
  fs::path packedExe = ws / "packed_cmd";
#ifdef _WIN32
  packedExe += ".exe";
#endif
  std::string out;
  std::string packCmd = Quote(alPath.string()) + " --pack -o " + Quote(packedExe.string()) + " " +
                        Quote((ws / "src" / "main.al").string()) + " 2>&1";
  int rc = RunCapture(packCmd, out);
  if (rc != 0) {
    fprintf(stderr, "pack command failed rc=%d:\n%s\n", rc, out.c_str());
    fflush(stderr);
  }
  assert(rc == 0);
  assert(fs::is_regular_file(packedExe, ec));

  // 2. Image structure: valid trailer, app tag from the -o basename, payload
  //    TOC carries the bundle files and the collected stdlib closure.
  SfxTrailer t;
  std::string err;
  assert(ValidateSfxFile(packedExe.string(), t, err));
  assert(t.appTag == "packed_cmd");

  std::ifstream in(packedExe.string(), std::ios::binary);
  assert(in);
  in.seekg(static_cast<std::streamoff>(t.payloadOff));
  std::vector<AlpaEntry> entries;
  assert(ParseAlpaToc(in, entries, err));
  bool hasMain = false;
  bool hasManifest = false;
  bool hasLogging = false;
  for (const auto &e : entries) {
    hasMain = hasMain || e.name == "main.alc";
    hasManifest = hasManifest || e.name == "manifest.alb";
    hasLogging = hasLogging || e.name == "logging.alc";
  }
  assert(hasMain && hasManifest && hasLogging);

  // 3. Cold start of the packed app from an isolated cache root. Positional
  //    app arguments need no separator.
  SetEnvVar("AL_SFX_CACHE_DIR", (ws / "cache").string().c_str());
  std::string runCmd = Quote(packedExe.string()) + " one two 2>&1";
  out.clear();
  rc = RunCapture(runCmd, out);
  if (rc != 0) {
    fprintf(stderr, "packed-cmd run failed rc=%d:\n%s\n", rc, out.c_str());
    fflush(stderr);
  }
  assert(rc == 0);
  ExpectOut(out, "sfx-e2e:main");
  ExpectOut(out, "tag=helper-v1");
  ExpectOut(out, "lvl=20");
  ExpectOut(out, "argv1=one");
  ExpectOut(out, "argv2=two");
  ExpectOut(out, "sfx-e2e:done");

  // 4. Hot start reuses the same extraction dir.
  out.clear();
  rc = RunCapture(runCmd, out);
  if (rc != 0) {
    fprintf(stderr, "packed-cmd hot start failed rc=%d:\n%s\n", rc, out.c_str());
    fflush(stderr);
  }
  assert(rc == 0);
  ExpectOut(out, "sfx-e2e:done");
  assert(ListDir((ws / "cache").string()).size() == 1);

  SetEnvVar("AL_SFX_CACHE_DIR", "");
  printf("--pack CLI e2e: OK\n");
}

// Tests for the --install/--uninstall lifecycle (app_install.h). All state
// lives under an isolated temp root: HOME/LOCALAPPDATA point there (bin dir)
// and AL_SFX_CACHE_DIR isolates the extraction cache.
static const char *kPathSepStr =
#ifdef _WIN32
  ";";
#else
  ":";
#endif

static void TestInstallLifecycle() {
  namespace fs3 = std::filesystem;
  std::string ws = MakeTempRoot();
  std::string binRoot = ws + "/home";
  std::string cacheRoot = ws + "/cache";
  std::error_code ec;

  // Snapshot and override the envs the lifecycle reads.
  const char *oldHome = getenv("HOME");
  const char *oldLad = getenv("LOCALAPPDATA");
  const char *oldCache = getenv("AL_SFX_CACHE_DIR");
  const char *oldPath = getenv("PATH");
  SetEnvVar("HOME", binRoot.c_str());
  SetEnvVar("LOCALAPPDATA", binRoot.c_str());
  SetEnvVar("AL_SFX_CACHE_DIR", cacheRoot.c_str());
  std::string oldPathStr = (oldPath != nullptr) ? oldPath : "";

  std::string binDir = lang::appinstall::ResolveUserBinDir();
  assert(!binDir.empty());
  assert(!lang::appinstall::DirOnPath(binDir));

  // 1. Install copies the file; a dir absent from PATH yields a hint path.
  std::string app = ws + "/tide";
#ifdef _WIN32
  app += ".exe";
#endif
  WriteFileBytes(app, "TPLDR v1");
  assert(lang::appinstall::DoInstall(app) == 0);
  std::string dst = (fs3::path(binDir) / fs3::path(app).filename()).string();
  assert(fs3::is_regular_file(dst, ec));
  assert(ReadFileBytes(dst) == "TPLDR v1");

  // 2. Reinstall overwrites (new content wins); reinstalling the installed
  //    copy itself is a no-op.
  WriteFileBytes(app, "TPLDR v2");
  assert(lang::appinstall::DoInstall(app) == 0);
  assert(ReadFileBytes(dst) == "TPLDR v2");
  assert(lang::appinstall::DoInstall(dst) == 0);
  assert(ReadFileBytes(dst) == "TPLDR v2");

  // 3. DirOnPath recognizes the dir once present.
  SetEnvVar("PATH", (oldPathStr + kPathSepStr + binDir).c_str());
  assert(lang::appinstall::DirOnPath(binDir));
  SetEnvVar("PATH", oldPathStr.c_str());
  assert(!lang::appinstall::DirOnPath(binDir));

  // 4. Uninstall removes the installed copy and the app's cache entries,
  //    keeps the config dir, and is idempotent on a missing copy.
  // Uninstall locates the installed copy by the basename of ITS OWN
  // executable, so both fake copies must carry the same filename under
  // different directories.
  std::vector<AlpaEntry> fe;
  AlpaEntry e0;
  e0.name = "main.alc";
  fe.push_back(e0);
  std::vector<std::string> fp;
  fp.push_back("fake-bundle");
  std::string img = BuildSfxImage("FAKEEXEHEADER", fe, fp, "myapp");
  fs3::create_directories(ws + "/A", ec);
  fs3::create_directories(ws + "/B", ec);
  std::string sfxName = "myapp";
#ifdef _WIN32
  sfxName += ".exe";
#endif
  std::string sfxA = ws + "/A/" + sfxName;  // will be installed
  std::string sfxB = ws + "/B/" + sfxName;  // "running" copy for uninstall
  WriteFileBytes(sfxA, img);
  WriteFileBytes(sfxB, img);
  assert(lang::appinstall::DoInstall(sfxA) == 0);
  std::string sfxDst = (fs3::path(binDir) / sfxName).string();
  assert(fs3::is_regular_file(sfxDst, ec));

  std::string cacheEntry = cacheRoot + "/myapp-0123456789abcdef";
  fs3::create_directories(cacheEntry, ec);
  WriteFileBytes(cacheEntry + "/main.alc", "x");
  std::string cfgDir = (fs3::path(binRoot) / ".config" / "myapp").string();
  fs3::create_directories(cfgDir, ec);

  assert(lang::appinstall::DoUninstall(sfxB) == 0);
  assert(!fs3::exists(sfxDst, ec));      // installed copy gone
  assert(!fs3::exists(cacheEntry, ec));  // cache entry gone
  {
    size_t remain = 0;
    for (fs3::directory_iterator it(cacheRoot, ec), end; it != end; it.increment(ec)) {
      remain++;
    }
    assert(remain == 0);  // cache root emptied
  }
  assert(fs3::exists(cfgDir, ec));  // config preserved

  // 5. Uninstalling again (nothing installed) still succeeds.
  assert(lang::appinstall::DoUninstall(sfxB) == 0);

  // 6. Uninstalling an unpacked binary only reports; no cache touch.
  std::string plain = ws + "/plain";
#ifdef _WIN32
  plain += ".exe";
#endif
  WriteFileBytes(plain, "TPLDR v2");
  assert(lang::appinstall::DoInstall(plain) == 0);
  assert(lang::appinstall::DoUninstall(plain) == 0);
  assert(!fs3::exists((fs3::path(binDir) / fs3::path(plain).filename()), ec));

  // Restore envs.
  if (oldHome != nullptr)
    SetEnvVar("HOME", oldHome);
  else
    SetEnvVar("HOME", "");
  if (oldLad != nullptr)
    SetEnvVar("LOCALAPPDATA", oldLad);
  else
    SetEnvVar("LOCALAPPDATA", "");
  if (oldCache != nullptr)
    SetEnvVar("AL_SFX_CACHE_DIR", oldCache);
  else
    SetEnvVar("AL_SFX_CACHE_DIR", "");
  SetEnvVar("PATH", oldPathStr.c_str());
  fs3::remove_all(ws, ec);
  printf("--install/--uninstall lifecycle: OK\n");
}

// --install names the installed copy after the app tag, not the artifact
// file name: the tag is the stable, version-free identity, so a versioned
// artifact installs as a short command name, upgrades overwrite the same
// name, and uninstall locates the copy from any artifact carrying the same
// tag. Unpacked binaries and legacy trailers without a tag fall back to the
// executable's own file name.
static void TestInstallUsesAppTagName() {
  namespace fs3 = std::filesystem;
  std::string ws = MakeTempRoot();
  std::string binRoot = ws + "/home";
  std::string cacheRoot = ws + "/cache";
  std::error_code ec;

  const char *oldHome = getenv("HOME");
  const char *oldLad = getenv("LOCALAPPDATA");
  const char *oldCache = getenv("AL_SFX_CACHE_DIR");
  SetEnvVar("HOME", binRoot.c_str());
  SetEnvVar("LOCALAPPDATA", binRoot.c_str());
  SetEnvVar("AL_SFX_CACHE_DIR", cacheRoot.c_str());

  std::string binDir = lang::appinstall::ResolveUserBinDir();

  std::vector<AlpaEntry> fe;
  AlpaEntry e0;
  e0.name = "main.alc";
  fe.push_back(e0);
  std::vector<std::string> fp;
  fp.push_back("fake-bundle");
  std::string img = BuildSfxImage("FAKEEXEHEADER", fe, fp, "tide");

  // 1. A tagged pack with a version-suffixed artifact name installs under
  //    the tag, so the command is the app name, not the artifact name.
  std::string artName = "tide-v0.1.0-macos-arm64";
#ifdef _WIN32
  artName = "tide-v0.1.0-windows-x64.exe";
#endif
  fs3::create_directories(ws + "/dl", ec);
  std::string artifact = ws + "/dl/" + artName;
  WriteFileBytes(artifact, img);
  assert(lang::appinstall::DoInstall(artifact) == 0);
  std::string installedName = "tide";
#ifdef _WIN32
  installedName += ".exe";
#endif
  std::string dst = (fs3::path(binDir) / installedName).string();
  assert(fs3::is_regular_file(dst, ec));
  assert(!fs3::exists((fs3::path(binDir) / artName).string(), ec));

  // 2. Upgrade: a new artifact with the same tag overwrites the same
  //    installed name.
  std::string art2Name = "tide-v0.2.0-macos-arm64";
#ifdef _WIN32
  art2Name = "tide-v0.2.0-windows-x64.exe";
#endif
  std::string artifact2 = ws + "/dl/" + art2Name;
  WriteFileBytes(artifact2, img);
  assert(lang::appinstall::DoInstall(artifact2) == 0);
  assert(fs3::is_regular_file(dst, ec));

  // 3. Uninstalling from the downloaded artifact (different file name, same
  //    tag) removes the installed copy.
  assert(lang::appinstall::DoUninstall(artifact2) == 0);
  assert(!fs3::exists(dst, ec));

  // 4. A packed image whose trailer carries no tag (legacy artifact) falls
  //    back to the executable's own file name.
  std::string legacyImg = BuildSfxImage("FAKEEXEHEADER", fe, fp, "");
  fs3::create_directories(ws + "/old", ec);
  std::string legacyName = "myapp-v9.9.9-macos-arm64";
#ifdef _WIN32
  legacyName += ".exe";
#endif
  std::string legacy = ws + "/old/" + legacyName;
  WriteFileBytes(legacy, legacyImg);
  assert(lang::appinstall::DoInstall(legacy) == 0);
  assert(fs3::is_regular_file((fs3::path(binDir) / legacyName).string(), ec));

  // 5. A non-packed binary keeps the file-name fallback.
  std::string plainName = "al";
#ifdef _WIN32
  plainName += ".exe";
#endif
  std::string plain = ws + "/old/" + plainName;
  WriteFileBytes(plain, "just an interpreter");
  assert(lang::appinstall::DoInstall(plain) == 0);
  assert(fs3::is_regular_file((fs3::path(binDir) / plainName).string(), ec));

  if (oldHome != nullptr)
    SetEnvVar("HOME", oldHome);
  else
    SetEnvVar("HOME", "");
  if (oldLad != nullptr)
    SetEnvVar("LOCALAPPDATA", oldLad);
  else
    SetEnvVar("LOCALAPPDATA", "");
  if (oldCache != nullptr)
    SetEnvVar("AL_SFX_CACHE_DIR", oldCache);
  else
    SetEnvVar("AL_SFX_CACHE_DIR", "");
  fs3::remove_all(ws, ec);
  printf("--install names the copy after the app tag: OK\n");
}

// --install promotes the installing payload: extraction cache entries for
// the same tag left by older payloads are retired, while entries of other
// apps and the installing payload's own entry are kept. --uninstall remains
// the only action that sweeps every same-tag entry.
static void TestInstallRetiresStaleCacheEntries() {
  namespace fs3 = std::filesystem;
  std::string ws = MakeTempRoot();
  std::string binRoot = ws + "/home";
  std::string cacheRoot = ws + "/cache";
  std::error_code ec;

  const char *oldHome = getenv("HOME");
  const char *oldLad = getenv("LOCALAPPDATA");
  const char *oldCache = getenv("AL_SFX_CACHE_DIR");
  SetEnvVar("HOME", binRoot.c_str());
  SetEnvVar("LOCALAPPDATA", binRoot.c_str());
  SetEnvVar("AL_SFX_CACHE_DIR", cacheRoot.c_str());

  std::vector<AlpaEntry> fe;
  AlpaEntry e0;
  e0.name = "main.alc";
  fe.push_back(e0);

  fs3::create_directories(cacheRoot, ec);
  // Stale entries from older payloads of the same app, plus one belonging
  // to a different app.
  std::string stale1 = cacheRoot + "/tide-1111111111111111";
  std::string stale2 = cacheRoot + "/tide-2222222222222222";
  std::string foreign = cacheRoot + "/other-3333333333333333";
  // A sibling app whose tag merely extends this one: a bare tag-prefix
  // sweep would delete it with the tag "tide" entries.
  std::string sibling = cacheRoot + "/tide-bar-4444444444444444";
  fs3::create_directories(stale1, ec);
  fs3::create_directories(stale2, ec);
  fs3::create_directories(foreign, ec);
  fs3::create_directories(sibling, ec);
  WriteFileBytes(stale1 + "/main.alc", "x");
  WriteFileBytes(stale2 + "/main.alc", "x");
  WriteFileBytes(foreign + "/main.alc", "x");
  WriteFileBytes(sibling + "/main.alc", "x");

  // v1 artifact: its own extraction entry is pre-created and must survive.
  std::vector<std::string> fp1;
  fp1.push_back("fake-bundle-v1");
  std::string img1 = BuildSfxImage("FAKEEXEHEADER", fe, fp1, "tide");
  fs3::create_directories(ws + "/dl", ec);
  std::string v1 = ws + "/dl/tide-v0.1.0-macos-arm64";
#ifdef _WIN32
  v1 = ws + "/dl/tide-v0.1.0-windows-x64.exe";
#endif
  WriteFileBytes(v1, img1);
  SfxTrailer t1;
  std::string vErr;
  assert(ValidateSfxFile(v1, t1, vErr));
  std::string own1 = ResolveSfxAppDir(t1.appTag, t1.payloadSha256);
  fs3::create_directories(own1, ec);

  assert(lang::appinstall::DoInstall(v1) == 0);
  assert(!fs3::exists(stale1, ec));  // same-tag stale entry retired
  assert(!fs3::exists(stale2, ec));  // same-tag stale entry retired
  assert(fs3::exists(foreign, ec));  // other app untouched
  assert(fs3::exists(sibling, ec));  // extended-tag sibling untouched
  assert(fs3::exists(own1, ec));     // installing payload's entry kept

  // v2 artifact (same tag, different payload): upgrading retires the v1
  // entry; the v2 entry survives.
  std::vector<std::string> fp2;
  fp2.push_back("fake-bundle-v2");
  std::string img2 = BuildSfxImage("FAKEEXEHEADER", fe, fp2, "tide");
  std::string v2 = ws + "/dl/tide-v0.2.0-macos-arm64";
#ifdef _WIN32
  v2 = ws + "/dl/tide-v0.2.0-windows-x64.exe";
#endif
  WriteFileBytes(v2, img2);
  SfxTrailer t2;
  assert(ValidateSfxFile(v2, t2, vErr));
  std::string own2 = ResolveSfxAppDir(t2.appTag, t2.payloadSha256);
  assert(own2 != own1);
  fs3::create_directories(own2, ec);

  assert(lang::appinstall::DoInstall(v2) == 0);
  assert(!fs3::exists(own1, ec));  // previous version's entry retired
  assert(fs3::exists(own2, ec));   // current payload's entry kept
  assert(fs3::exists(foreign, ec));
  assert(fs3::exists(sibling, ec));

  if (oldHome != nullptr)
    SetEnvVar("HOME", oldHome);
  else
    SetEnvVar("HOME", "");
  if (oldLad != nullptr)
    SetEnvVar("LOCALAPPDATA", oldLad);
  else
    SetEnvVar("LOCALAPPDATA", "");
  if (oldCache != nullptr)
    SetEnvVar("AL_SFX_CACHE_DIR", oldCache);
  else
    SetEnvVar("AL_SFX_CACHE_DIR", "");
  fs3::remove_all(ws, ec);
  printf("--install retires stale same-tag cache entries: OK\n");
}

int main() {
  TestSha256AndCrc32();
  TestTrailerRoundTrip();
  TestTrailerCorruption();
  TestAlpaTocRoundTrip();
  TestEntryNameSafety();
  TestCacheDirResolution();
  TestSfxCacheEntryNameMatching();
  TestExtractFlow();
  TestExtractConcurrentIdempotent();
  TestExtractCorruptionLeavesNoPartialDir();
  TestInstallLifecycle();
  TestInstallUsesAppTagName();
  TestInstallRetiresStaleCacheEntries();
  TestEndToEndPackAndRun();
  TestPackCommandE2E();
  printf("ALL lang::sfx self-extract tests passed\n");
  return 0;
}
