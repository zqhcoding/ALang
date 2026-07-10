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
const char *argp_program_version = "Λ-Lang " LANG_VERSION;
const char *argp_program_bug_address = "<zqhcoder@gmail.com>";

static char doc[] = "Λ-Lang -- a program to compile and run Λ-Lang codes.";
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
  {"emit-c", 'e', 0, 0, "Emit C code instead of VM bytecode"},
  {"compile-c", 'C', 0, 0, "Compile emitted C code with gcc"},
  {"run-c", 1, 0, 0, "Run compiled C executable"},
  {"c-output", 'O', "<FILE>", 0, "Output C code to FILE (default: stdout)"},
  {"code", 2, "<CODE>", 0, "Execute code string. Auto-detected if arg is not .al file"},
  {"bytecode-cache", 'b', "<ENABLED>", 0,
   "Enable module bytecode cache (default: enabled). Use --bytecode-cache=disable to disable"},
  {"from-cache", 'f', 0, 0, "Run from .alc bytecode cache without source files"},
  {"bundle", 'B', 0, 0, "Create .alb bundle directory from compiled program"},
  {"bundle-output", 3, "<DIR>", 0, "Output bundle directory path (used with --bundle)"},
  {"version", 'V', 0, 0, "Show program version"},
  {0}};

static error_t ParseOption(int key, char *arg, struct argp_state *state) {
  struct arguments *arguments = (struct arguments *)state->input;
  LOG_OUT << "key: " << std::hex << key;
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

    case 'e':
      arguments->emitC = true;
      arguments->interpret = false;
      break;
    case 'C':
      arguments->compileC = true;
      break;
    case 'O':
      arguments->cOutput = arg;
      break;

    case 1:
      arguments->runC = true;
      break;

    case 2:
      arguments->codeString = arg;
      break;

    case 'b':
      arguments->bytecodeCache = strcmp(arg, "disable") == 0 || strcmp(arg, "0") == 0 ? false : true;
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

    case 'V':
      std::cout << argp_program_version << std::endl;
      exit(0);

    case ARGP_KEY_INIT:
      break;

    case ARGP_KEY_FINI:
      break;

    case ARGP_KEY_ARG:
      LOG_OUT << "state->arg_num: " << state->arg_num;
      if (state->arg_num >= 1) {
        argp_usage(state);
      }
      arguments->scriptFile = arg;
      break;

    case ARGP_KEY_END:
      if (state->arg_num < 1 && arguments->codeString == nullptr) {
        argp_usage(state);
      }
      break;

    default:
      return ARGP_ERR_UNKNOWN;
  }
  LOG_OUT << "scriptFile: " << arguments->scriptFile << ", " << arguments->lex << ", " << arguments->parse << ", "
          << arguments->compile << ", " << arguments->interpret << ", " << arguments->output;
  return 0;
}

static struct argp argp = {options, ParseOption, args_doc, doc};

static bool ShortOptionTakesArg(char c) { return c == 'r' || c == 'o' || c == 'O' || c == 'b'; }

static bool LongOptionTakesArg(const char *name) {
  return strcmp(name, "run") == 0 || strcmp(name, "interpret") == 0 || strcmp(name, "output") == 0 ||
         strcmp(name, "c-output") == 0 || strcmp(name, "code") == 0 || strcmp(name, "bytecode-cache") == 0 ||
         strcmp(name, "bundle-output") == 0;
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

struct arguments GetOptions(int argc, char **argv) {
  struct arguments arguments = {0};

  arguments.scriptFile = "?";
  arguments.lex = false;
  arguments.parse = false;
  arguments.compile = false;
  arguments.silent = false;
  arguments.interpret = true;
  arguments.timing = false;
  arguments.output = "?";
  arguments.emitC = false;
  arguments.compileC = false;
  arguments.runC = false;
  arguments.cOutput = nullptr;
  arguments.codeString = nullptr;
  arguments.bytecodeCache = true;
  arguments.fromCache = false;
  arguments.createBundle = false;
  arguments.bundleOutput = nullptr;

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
}
