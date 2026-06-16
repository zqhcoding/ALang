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

/* ...snippet

We now use the first four fields in ARGP, so here's a description of them:
  OPTIONS  -- A pointer to a vector of struct argp_option (see below)
  PARSER   -- A function to parse a single option, called by argp
  ARGS_DOC -- A string describing how the non-option arguments should look
  DOC      -- A descriptive string about this program; if it contains a
              vertical tab character (\v), the part after it will be
              printed *following* the options

The function PARSER takes the following arguments:
  KEY  -- An integer specifying which option this is (taken
          from the KEY field in each struct argp_option), or
          a special key specifying something else; the only
          special keys we use here are ARGP_KEY_ARG, meaning
          a non-option argument, and ARGP_KEY_END, meaning
          that all arguments have been parsed
  ARG  -- For an option KEY, the string value of its
          argument, or NULL if it has none
  STATE-- A pointer to a struct argp_state, containing
          various useful information about the parsing state; used here
          are the INPUT field, which reflects the INPUT argument to
          argp_parse, and the ARG_NUM field, which is the number of the
          current non-option argument being parsed
It should return either 0, meaning success, ARGP_ERR_UNKNOWN, meaning the
given KEY wasn't recognized, or an errno value indicating some other
error.

Note that in this example, main uses a structure to communicate with the
parse_opt function, a pointer to which it passes in the INPUT argument to
argp_parse.  Of course, it's also possible to use global variables
instead, but this is somewhat more flexible.

The OPTIONS field contains a pointer to a vector of struct argp_option's;
that structure has the following fields (if you assign your option
structures using array initialization like this example, unspecified
fields will be defaulted to 0, and need not be specified):
  NAME   -- The name of this option's long option (may be zero)
  KEY    -- The KEY to pass to the PARSER function when parsing this option,
            *and* the name of this option's short option, if it is a
            printable ascii character
  ARG    -- The name of this option's argument, if any
  FLAGS  -- Flags describing this option; some of them are:
              OPTION_ARG_OPTIONAL -- The argument to this option is optional
              OPTION_ALIAS        -- This option is an alias for the
                                      previous option
              OPTION_HIDDEN       -- Don't show this option in --help output
  DOC    -- A documentation string for this option, shown in --help output

An options vector should be terminated by an option with all fields zero.*/

#ifndef LANG_VERSION
#error "LANG_VERSION not defined. Set it via cmake -DLANG_VERSION=<version> in build.sh"
#endif
const char *argp_program_version = "Λ-Lang " LANG_VERSION;
const char *argp_program_bug_address = "<zqhcoder@gmail.com>";

/* Program documentation. */
static char doc[] = "Λ-Lang -- a program to compile and run Λ-Lang codes.";

/* A description of the arguments we accept. */
static char args_doc[] = "[*.al or 'code string']"; /* Auto-detected: .al file or code string */

/* The options we provide. */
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

/* Parse a single option. */
static error_t ParseOption(int key, char *arg, struct argp_state *state) {
  /* Get the input argument from argp_parse, which we
     know is a pointer to our arguments structure. */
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
      arguments->interpret = false; /* Disable VM when emitting C */
      break;
    case 'C':
      arguments->compileC = true;
      break;
    case 'O':
      arguments->cOutput = arg;
      break;

    case 1: /* --run-c special key */
      arguments->runC = true;
      break;

    case 2: /* --code option */
      arguments->codeString = arg;
      break;

    case 'b': /* --bytecode-cache option */
      arguments->bytecodeCache = strcmp(arg, "disable") == 0 || strcmp(arg, "0") == 0 ? false : true;
      break;

    case 'f': /* --from-cache option */
      arguments->fromCache = true;
      break;

    case 'B': /* --bundle option */
      arguments->createBundle = true;
      arguments->interpret = false; /* Don't run VM when creating bundle */
      break;

    case 3: /* --bundle-output option */
      arguments->bundleOutput = arg;
      break;

    case 'V': /* --version option */
      std::cout << argp_program_version << std::endl;
      exit(0);

    case ARGP_KEY_INIT:
      break;

    case ARGP_KEY_FINI:
      break;

    case ARGP_KEY_ARG:
      LOG_OUT << "state->arg_num: " << state->arg_num;
      if (state->arg_num >= 1) {
        /* Too many arguments. */
        argp_usage(state);
      }
      arguments->args[state->arg_num] = arg;
      break;

    case ARGP_KEY_END:
      if (state->arg_num < 1 && arguments->codeString == nullptr) {
        /* Not enough arguments and no code string provided. */
        argp_usage(state);
      }
      break;

    default:
      return ARGP_ERR_UNKNOWN;
  }
  LOG_OUT << "args: " << arguments->args[0] << ", " << arguments->lex << ", " << arguments->parse << ", "
          << arguments->compile << ", " << arguments->interpret << ", " << arguments->output;
  return 0;
}

/* Our argp parser. */
static struct argp argp = {options, ParseOption, args_doc, doc};

struct arguments GetOptions(int argc, char **argv) {
  struct arguments arguments = {0};

  /* Default values. */
  arguments.args[0] = "?";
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
  arguments.bytecodeCache = true; /* Default: enabled */
  arguments.fromCache = false;
  arguments.createBundle = false;
  arguments.bundleOutput = nullptr;

  argp_parse(&argp, argc, argv, 0, 0, &arguments);
  return arguments;
}