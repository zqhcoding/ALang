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

#include "options.h"
#include "common/logger.h"

#include <cstring>
#include <iostream>

#ifndef LANG_VERSION
#error "LANG_VERSION not defined. Set it via cmake -DLANG_VERSION=<version> in build.sh"
#endif
static const char *program_version = "\xce\x9b-Lang " LANG_VERSION;

static bool ShortOptionTakesArg(char c) { return c == 'r' || c == 'o' || c == 'O' || c == 'b' || c == 'j'; }

static bool LongOptionTakesArg(const char *name) {
  return strcmp(name, "run") == 0 || strcmp(name, "interpret") == 0 || strcmp(name, "output") == 0 ||
         strcmp(name, "code") == 0 || strcmp(name, "bytecode-cache") == 0 || strcmp(name, "jit") == 0 ||
         strcmp(name, "bundle-output") == 0 || strcmp(name, "pack-lib") == 0 || strcmp(name, "app-tag") == 0 ||
         strcmp(name, "app-version") == 0;
}

static int FindArgBoundary(int argc, char **argv) {
  for (int i = 1; i < argc; ++i) {
    if (strcmp(argv[i], "--") == 0) {
      return i;
    }

    if (argv[i][0] == '-' && argv[i][1] == '-') {
      if (argv[i][2] != '\0') {
        const char *eqPos = strchr(argv[i], '=');
        if (eqPos != nullptr) {
          continue;
        }
        std::string nameOnly = std::string(argv[i] + 2);
        if (LongOptionTakesArg(nameOnly.c_str()) && i + 1 < argc) {
          ++i;
        }
      }
      continue;
    }

    if (argv[i][0] == '-' && argv[i][1] != '-' && argv[i][1] != '\0') {
      bool hasInlineArg = (argv[i][2] != '\0');
      if (!hasInlineArg) {
        bool anyTakesArg = false;
        for (size_t j = 1; argv[i][j] != '\0'; ++j) {
          if (ShortOptionTakesArg(argv[i][j])) {
            anyTakesArg = true;
            break;
          }
        }
        if (anyTakesArg && i + 1 < argc) {
          ++i;
        }
      }
      continue;
    }

    return i + 1;
  }

  return argc;
}

#if defined(_WIN32) || defined(__APPLE__)

static void PrintUsage() {
  std::cerr << "Usage: al [OPTIONS] [*.al or 'code string'] [-- script-options...]" << std::endl;
  std::cerr << "  -v, --verbose     Print verbose output (tokens, AST, bytecode)" << std::endl;
  std::cerr << "  -s, --silent      Don't print compile output" << std::endl;
  std::cerr << "  -l, --lex         Print lexer tokens" << std::endl;
  std::cerr << "  -p, --parse       Print parser AST" << std::endl;
  std::cerr << "  -c, --compile     Print compiler bytecode" << std::endl;
  std::cerr << "  -t, --timing      Print phase timing" << std::endl;
  std::cerr << "  -r, --run[=disable]  Interpret code (default: enabled)" << std::endl;
  std::cerr << "  -o, --output FILE Output bytecode to FILE" << std::endl;
  std::cerr << "  --code CODE       Execute code string" << std::endl;
  std::cerr << "  -b, --bytecode-cache[=disable]  Enable module bytecode cache" << std::endl;
  std::cerr << "  -j, --jit[=disable]  Enable JIT compilation" << std::endl;
  std::cerr << "  --jit-dump        Dump JIT compiled machine code to stderr" << std::endl;
  std::cerr << "  -f, --from-cache  Run from .alc bytecode cache" << std::endl;
  std::cerr << "  -B, --bundle      Create .alb bundle directory" << std::endl;
  std::cerr << "  --bundle-output DIR  Output bundle directory path" << std::endl;
  std::cerr << "  --pack            Create a self-extracting single-file executable" << std::endl;
  std::cerr << "  --pack-lib FILE   Extra file copied into the packed payload (repeatable)" << std::endl;
  std::cerr << "  --app-tag TAG     Application tag for the packed trailer (default: output file name)" << std::endl;
  std::cerr << "  --app-version VER Release string advertised to the packed app via AL_APP_VERSION" << std::endl;
  std::cerr << "  --install         Copy this executable into the user-local bin dir" << std::endl;
  std::cerr << "  --uninstall       Remove the installed copy and this app's extraction cache (config kept)"
            << std::endl;
  std::cerr << "  -V, --version     Show program version" << std::endl;
}

static bool ParseOptionWin(struct arguments *arguments, const char *key, const char *arg) {
  // Short options like -j=disable pass "=disable" (with leading '=') through
  // GetOptionsWin's shortArg = &arg[j+1]. Long options --jit=disable have the
  // '=' stripped by the eqPos split. Strip a leading '=' so both forms behave
  // identically.
  if (arg != nullptr && arg[0] == '=') {
    ++arg;
  }
  if (strcmp(key, "verbose") == 0 || strcmp(key, "v") == 0) {
    arguments->lex = true;
    arguments->parse = true;
    arguments->compile = true;
  } else if (strcmp(key, "silent") == 0 || strcmp(key, "s") == 0) {
    arguments->silent = true;
  } else if (strcmp(key, "lex") == 0 || strcmp(key, "l") == 0) {
    arguments->lex = true;
  } else if (strcmp(key, "parse") == 0 || strcmp(key, "p") == 0) {
    arguments->parse = true;
  } else if (strcmp(key, "compile") == 0 || strcmp(key, "c") == 0) {
    arguments->compile = true;
  } else if (strcmp(key, "timing") == 0 || strcmp(key, "t") == 0) {
    arguments->timing = true;
  } else if (strcmp(key, "run") == 0 || strcmp(key, "r") == 0) {
    arguments->interpret = (arg && (strcmp(arg, "disable") == 0 || strcmp(arg, "0") == 0)) ? false : true;
  } else if (strcmp(key, "interpret") == 0) {
    arguments->interpret = (arg && (strcmp(arg, "disable") == 0 || strcmp(arg, "0") == 0)) ? false : true;
  } else if (strcmp(key, "output") == 0 || strcmp(key, "o") == 0) {
    arguments->output = arg;
  } else if (strcmp(key, "code") == 0) {
    arguments->codeString = arg;
  } else if (strcmp(key, "bytecode-cache") == 0 || strcmp(key, "b") == 0) {
    arguments->bytecodeCache = (arg && (strcmp(arg, "disable") == 0 || strcmp(arg, "0") == 0)) ? false : true;
  } else if (strcmp(key, "jit") == 0 || strcmp(key, "j") == 0) {
    arguments->jitEnabled = (arg && (strcmp(arg, "disable") == 0 || strcmp(arg, "0") == 0)) ? false : true;
  } else if (strcmp(key, "jit-dump") == 0) {
    arguments->jitDump = true;
  } else if (strcmp(key, "from-cache") == 0 || strcmp(key, "f") == 0) {
    arguments->fromCache = true;
  } else if (strcmp(key, "bundle") == 0 || strcmp(key, "B") == 0) {
    arguments->createBundle = true;
    arguments->interpret = false;
  } else if (strcmp(key, "bundle-output") == 0) {
    arguments->bundleOutput = arg;
  } else if (strcmp(key, "pack") == 0) {
    arguments->packApp = true;
    arguments->interpret = false;
  } else if (strcmp(key, "pack-lib") == 0) {
    arguments->packLibs.push_back(arg);
  } else if (strcmp(key, "app-tag") == 0) {
    arguments->appTag = arg;
  } else if (strcmp(key, "app-version") == 0) {
    arguments->appVersion = arg;
  } else if (strcmp(key, "install") == 0) {
    arguments->installApp = true;
  } else if (strcmp(key, "uninstall") == 0) {
    arguments->uninstallApp = true;
  } else if (strcmp(key, "version") == 0 || strcmp(key, "V") == 0) {
    std::cout << program_version << std::endl;
    exit(0);
  } else {
    return false;
  }
  return true;
}

static struct arguments GetOptionsWin(int argc, char **argv, bool noScriptOk) {
  struct arguments arguments = {};
  arguments.scriptFile = "?";
  arguments.lex = false;
  arguments.parse = false;
  arguments.compile = false;
  arguments.silent = false;
  arguments.interpret = true;
  arguments.timing = false;
  arguments.output = "?";
  arguments.codeString = nullptr;
  arguments.bytecodeCache = true;
  arguments.fromCache = false;
  arguments.createBundle = false;
  arguments.bundleOutput = nullptr;
  arguments.packApp = false;
  arguments.appTag = nullptr;
  arguments.appVersion = nullptr;
  arguments.installApp = false;
  arguments.uninstallApp = false;
  arguments.jitEnabled = true;
  arguments.jitDump = false;
  arguments.noScriptOk = noScriptOk;

  int boundary = FindArgBoundary(argc, argv);

  int scriptArgStart = boundary;
  if (boundary < argc && strcmp(argv[boundary], "--") == 0) {
    scriptArgStart = boundary + 1;
  }
  for (int i = scriptArgStart; i < argc; ++i) {
    arguments.scriptOpts.push_back(argv[i]);
  }

  int argCount = boundary;
  for (int i = 1; i < argCount; ++i) {
    const char *arg = argv[i];
    if (arg[0] != '-') {
      if (arguments.scriptFile[0] == '?' && arguments.codeString == nullptr) {
        if (strstr(arg, ".al") != nullptr || strstr(arg, ".alb") != nullptr) {
          arguments.scriptFile = arg;
        } else {
          arguments.codeString = arg;
        }
      }
      continue;
    }

    if (arg[1] == '-') {
      if (arg[2] == '\0') continue;
      const char *eqPos = strchr(arg + 2, '=');
      std::string longName;
      const char *longArg = nullptr;
      if (eqPos) {
        longName = std::string(arg + 2, eqPos - (arg + 2));
        longArg = eqPos + 1;
      } else {
        longName = std::string(arg + 2);
        if (LongOptionTakesArg(longName.c_str()) && i + 1 < argCount) {
          longArg = argv[++i];
        }
      }
      if (!ParseOptionWin(&arguments, longName.c_str(), longArg)) {
        PrintUsage();
        exit(1);
      }
    } else {
      for (size_t j = 1; arg[j] != '\0'; ++j) {
        char key[2] = {arg[j], '\0'};
        const char *shortArg = nullptr;
        if (ShortOptionTakesArg(arg[j])) {
          if (arg[j + 1] != '\0') {
            shortArg = &arg[j + 1];
          } else if (i + 1 < argCount) {
            shortArg = argv[++i];
          }
        }
        if (!ParseOptionWin(&arguments, key, shortArg)) {
          PrintUsage();
          exit(1);
        }
        if (ShortOptionTakesArg(arg[j]) && arg[j + 1] != '\0') break;
      }
    }
  }

  return arguments;
}

#else

const char *argp_program_version = program_version;
const char *argp_program_bug_address = "<alang-maintainers>";

static char doc[] = "\xce\x9b-Lang -- a program to compile and run \xce\x9b-Lang codes.";
static char args_doc[] = "[*.al or 'code string'] [-- script-options...]";

static struct argp_option options[] = {
  {"verbose", 'v', 0, 0, "Print verbose output (tokens, AST, bytecode). Equivalent to -l -p -c"},
  {"silent", 's', 0, 0, "Don't print compile output. Opposite of -v"},
  {"lex", 'l', 0, 0, "Print lexer tokens"},
  {"parse", 'p', 0, 0, "Print parser AST"},
  {"compile", 'c', 0, 0, "Print compiler bytecode"},
  {"timing", 't', 0, 0, "Print phase timing (lexer, parser, compiler, VM)"},
  {"run", 'r', "<ENABLED>", 0, "Interpret code (default: enabled). Use --run=disable to disable"},
  {"interpret", 0, 0, OPTION_ALIAS},
  {"output", 'o', "<FILE>", 0, "Output bytecode to FILE [to-be-supported]"},
  {"code", 2, "<CODE>", 0, "Execute code string. Auto-detected if arg is not .al file"},
  {"bytecode-cache", 'b', "<ENABLED>", 0,
   "Enable module bytecode cache (default: enabled). Use --bytecode-cache=disable to disable"},
  {"jit", 'j', "<ENABLED>", 0, "Enable JIT compilation (default: enabled). Use --jit=disable to disable"},
  {"jit-dump", 4, 0, 0, "Dump JIT compiled machine code to stderr (hex bytes) for debugging"},
  {"from-cache", 'f', 0, 0, "Run from .alc bytecode cache without source files"},
  {"bundle", 'B', 0, 0, "Create .alb bundle directory from compiled program"},
  {"bundle-output", 3, "<DIR>", 0, "Output bundle directory path (used with --bundle)"},
  {"pack", 5, 0, 0, "Create a self-extracting single-file executable"},
  {"pack-lib", 6, "<FILE>", 0, "Extra file copied into the packed payload (repeatable, used with --pack)"},
  {"app-tag", 9, "<TAG>", 0, "Application tag for the packed trailer (default: output file name)"},
  {"app-version", 10, "<VER>", 0, "Release string advertised to the packed app via AL_APP_VERSION"},
  {"install", 7, 0, 0, "Copy this executable into the user-local bin dir (~/.local/bin)"},
  {"uninstall", 8, 0, 0, "Remove the installed copy and this app's extraction cache (config kept)"},
  {"version", 'V', 0, 0, "Show program version"},
  {0}};

static error_t ParseOption(int key, char *arg, struct argp_state *state) {
  // GNU argp passes "=disable" (with leading '=') for short options like
  // -j=disable. Long options --jit=disable have the '=' stripped by argp.
  // Strip a leading '=' so both forms behave identically.
  if (arg != nullptr && arg[0] == '=') {
    ++arg;
  }
  struct arguments *arguments = (struct arguments *)state->input;
  LOG_D << "key: " << std::hex << key;
  switch (key) {
    case 'v':
      arguments->lex = true;
      arguments->parse = true;
      arguments->compile = true;
      break;

    case 's':
      arguments->silent = true;
      break;

    case 'l':
      arguments->lex = true;
      break;
    case 'p':
      arguments->parse = true;
      break;
    case 'c':
      arguments->compile = true;
      break;
    case 't':
      arguments->timing = true;
      break;
    case 'r':
      arguments->interpret = strcmp(arg, "disable") == 0 || strcmp(arg, "0") == 0 ? false : true;
      break;
    case 'o':
      arguments->output = arg;
      break;

    case 2:
      arguments->codeString = arg;
      break;

    case 'b':
      arguments->bytecodeCache = strcmp(arg, "disable") == 0 || strcmp(arg, "0") == 0 ? false : true;
      break;

    case 'j':
      arguments->jitEnabled = strcmp(arg, "disable") == 0 || strcmp(arg, "0") == 0 ? false : true;
      break;

    case 4:
      arguments->jitDump = true;
      break;

    case 'f':
      arguments->fromCache = true;
      break;

    case 'B':
      arguments->createBundle = true;
      arguments->interpret = false;
      break;

    case 3:
      arguments->bundleOutput = arg;
      break;

    case 5:
      arguments->packApp = true;
      arguments->interpret = false;
      break;

    case 6:
      arguments->packLibs.push_back(arg);
      break;

    case 9:
      arguments->appTag = arg;
      break;

    case 10:
      arguments->appVersion = arg;
      break;

    case 7:
      arguments->installApp = true;
      break;

    case 8:
      arguments->uninstallApp = true;
      break;

    case 'V':
      std::cout << argp_program_version << std::endl;
      exit(0);

    case ARGP_KEY_INIT:
      break;

    case ARGP_KEY_FINI:
      break;

    case ARGP_KEY_ARG:
      LOG_D << "state->arg_num: " << state->arg_num;
      if (state->arg_num >= 1) {
        argp_usage(state);
      }
      arguments->scriptFile = arg;
      break;

    case ARGP_KEY_END:
      // Self-extracting apps (noScriptOk) legitimately run without a script
      // argument: their entry program is embedded in the binary.
      if (state->arg_num < 1 && arguments->codeString == nullptr && !arguments->noScriptOk) {
        argp_usage(state);
      }
      break;

    default:
      return ARGP_ERR_UNKNOWN;
  }
  LOG_D << "scriptFile: " << arguments->scriptFile << ", " << arguments->lex << ", " << arguments->parse << ", "
        << arguments->compile << ", " << arguments->interpret << ", " << arguments->output;
  return 0;
}

static struct argp argp = {options, ParseOption, args_doc, doc};

#endif

static struct arguments GetOptionsSfx(int argc, char **argv) {
  // Packed-app argument contract: the artifact IS the app, so the runner
  // exposes only its reserved terminal actions and forwards every other
  // argument -- in order, verbatim -- to the embedded program. Interpreter
  // options do not exist in this mode and `--` carries no special meaning;
  // runtime debugging flags belong to source runs, not to shipped artifacts.
  struct arguments arguments = {};
  arguments.scriptFile = "?";
  arguments.output = "?";
  arguments.interpret = true;
  arguments.bytecodeCache = true;
  arguments.jitEnabled = true;
  arguments.noScriptOk = true;

  for (int i = 1; i < argc; ++i) {
    const char *arg = argv[i];
    if (strcmp(arg, "--install") == 0) {
      arguments.installApp = true;
    } else if (strcmp(arg, "--uninstall") == 0) {
      arguments.uninstallApp = true;
    } else if (strcmp(arg, "--version") == 0) {
      arguments.versionApp = true;
    } else {
      arguments.scriptOpts.push_back(arg);
    }
  }
  if (arguments.installApp && arguments.uninstallApp) {
    std::cerr << "--install and --uninstall are mutually exclusive" << std::endl;
    exit(1);
  }
  int terminalActions =
    (arguments.installApp ? 1 : 0) + (arguments.uninstallApp ? 1 : 0) + (arguments.versionApp ? 1 : 0);
  if (terminalActions > 1) {
    std::cerr << "--install/--uninstall/--version are mutually exclusive" << std::endl;
    exit(1);
  }
  if (terminalActions > 0 && !arguments.scriptOpts.empty()) {
    std::cerr << "--install/--uninstall/--version take no other arguments" << std::endl;
    exit(1);
  }
  return arguments;
}

struct arguments GetOptions(int argc, char **argv, bool noScriptOk) {
  // Packed binaries never reach the interpreter option parsers: their
  // argument surface is the packed-app contract above, shared by all
  // platforms.
  if (noScriptOk) {
    return GetOptionsSfx(argc, argv);
  }
#if defined(_WIN32) || defined(__APPLE__)
  return GetOptionsWin(argc, argv, noScriptOk);
#else
  struct arguments arguments = {0};

  arguments.scriptFile = "?";
  arguments.lex = false;
  arguments.parse = false;
  arguments.compile = false;
  arguments.silent = false;
  arguments.interpret = true;
  arguments.timing = false;
  arguments.output = "?";
  arguments.codeString = nullptr;
  arguments.bytecodeCache = true;
  arguments.fromCache = false;
  arguments.createBundle = false;
  arguments.bundleOutput = nullptr;
  arguments.packApp = false;
  arguments.appTag = nullptr;
  arguments.appVersion = nullptr;
  arguments.installApp = false;
  arguments.uninstallApp = false;
  arguments.jitEnabled = true;
  arguments.jitDump = false;
  arguments.noScriptOk = noScriptOk;

  int boundary = FindArgBoundary(argc, argv);

  int scriptArgStart = boundary;
  if (boundary < argc && strcmp(argv[boundary], "--") == 0) {
    scriptArgStart = boundary + 1;
  }
  for (int i = scriptArgStart; i < argc; ++i) {
    arguments.scriptOpts.push_back(argv[i]);
  }

  std::vector<char *> interpArgv;
  for (int i = 0; i < boundary; ++i) {
    interpArgv.push_back(argv[i]);
  }
  interpArgv.push_back(nullptr);

  argp_parse(&argp, static_cast<int>(interpArgv.size()) - 1, interpArgv.data(), 0, 0, &arguments);
  return arguments;
#endif
}
