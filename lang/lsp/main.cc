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

// als entry point:
//   als                       language server over stdio (LSP 3.17)
//   als --check <file>        one-shot JSON diagnostics
//   als --gen-stubs --out DIR stub/manifest generation
//   als --version             version banner
// A bare `als` with a TTY stdin prints a hint and exits (the server must
// never hang waiting on an interactive terminal).

#include <cstdio>
#include <cstring>
#include <string>

#include "common/common.h"
#include "lsp/check.h"
#include "lsp/gen_stubs.h"
#include "lsp/server.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#define ALS_ISATTY(fd) _isatty(fd)
#else
#include <unistd.h>
#define ALS_ISATTY(fd) isatty(fd)
#endif

namespace {

void PrintUsage() {
  std::fprintf(
    stderr,
    "als - ALang language server\n"
    "usage:\n"
    "  als                        run the LSP server over stdio\n"
    "  als --check <file.al>      print JSON diagnostics for one file\n"
    "  als --check <file.al> --semantic   add compiler-pass diagnostics\n"
    "  als --check <file.al> --strict     add lint warnings (duplicate top-level defs, snake_case user "
    "identifiers, unused imports)\n"
    "  als --gen-stubs --out DIR [--llm]  generate stub/manifest files into DIR (--llm adds llm_context.md)\n"
    "  als --version              print the version\n");
}

}  // namespace

int main(int argc, char **argv) {
  std::string version = "dev";
#ifdef LANG_VERSION
  version = LANG_VERSION;
#endif

#ifdef _WIN32
  // LSP framing is byte-exact: both stdio streams must be binary. Windows
  // opens inherited stdio in text mode, and the CRT then rewrites every
  // \n the server emits into \r\n - the intended "\r\n\r\n" frame separator
  // reaches the client as "\r\r\n\r\r\n" and no LSP client can parse it
  // (text-mode input would collapse the client's requests the same way).
  _setmode(_fileno(stdout), _O_BINARY);
  _setmode(_fileno(stdin), _O_BINARY);
#endif

  if (argc >= 2) {
    const std::string arg1 = argv[1];
    if (arg1 == "--version" || arg1 == "-v") {
      std::fprintf(stdout, "als %s\n", version.c_str());
      return 0;
    }
    if (arg1 == "--help" || arg1 == "-h") {
      PrintUsage();
      return 0;
    }
    if (arg1 == "--check") {
      if (argc < 3) {
        std::fprintf(stderr, "als: --check requires a file argument\n");
        return 2;
      }
      bool semantic = false;
      bool strict = false;
      for (int i = 3; i < argc; ++i) {
        if (std::strcmp(argv[i], "--semantic") == 0) {
          semantic = true;
        } else if (std::strcmp(argv[i], "--strict") == 0) {
          strict = true;
        }
      }
      return lang::lsp::RunCheck(argv[2], semantic, strict);
    }
    if (arg1 == "--gen-stubs") {
      std::string outDir;
      bool llmBundle = false;
      for (int i = 2; i < argc; ++i) {
        if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
          outDir = argv[i + 1];
        } else if (std::strcmp(argv[i], "--llm") == 0) {
          llmBundle = true;
        }
      }
      if (outDir.empty()) {
        std::fprintf(stderr, "als: --gen-stubs requires --out <dir>\n");
        return 2;
      }
      std::string err;
      if (!lang::lsp::RunGenStubs(outDir, &err, llmBundle)) {
        std::fprintf(stderr, "als: %s\n", err.c_str());
        return 1;
      }
      return 0;
    }
    if (arg1 == "--gen-stubs-native") {
      // Internal: subprocess mode that dlopens ONE native module and dumps
      // its registry as JSON on stdout (docs/design/als.md: dlopen only
      // happens in generation subprocesses, never in the server).
      if (argc < 3) {
        return 2;
      }
      return lang::lsp::RunGenStubsNative(argv[2]);
    }
    std::fprintf(stderr, "als: unknown argument '%s'\n", arg1.c_str());
    PrintUsage();
    return 2;
  }

  // Server mode. Guard: an interactive stdin means no LSP client is
  // attached; waiting would strand the user's terminal.
  if (ALS_ISATTY(0)) {
    std::fprintf(stderr, "als: stdin is a terminal; the language server speaks LSP over stdio.\n");
    PrintUsage();
    return 1;
  }

  lang::lsp::LspServer server("als", version);
  return server.Run();
}
