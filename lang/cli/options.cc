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
#include <cstdlib>
#include <iostream>
#include <string>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#ifndef LANG_VERSION
#error "LANG_VERSION not defined. Set it via cmake -DLANG_VERSION=<version> in build.sh"
#endif

// The --event-fd value: a plain number is a CRT descriptor of this process
// (0-2 are its standard streams); on Windows an inheritable Win32 handle can
// also be handed over as handle:<value>, which adopts the handle as a new
// descriptor. Returns false with a diagnostic on malformed input or an
// unusable handle; the caller fails the run instead of silently dropping the
// event channel.
static bool ParseEventFdValue(const char *value, int *out, std::string *error) {
  if (value == nullptr || value[0] == '\0') {
    if (error != nullptr) {
      *error = "missing value";
    }
    return false;
  }
  if (strncmp(value, "handle:", 7) == 0) {
#ifdef _WIN32
    char *end = nullptr;
    const unsigned long long raw = std::strtoull(value + 7, &end, 10);
    if (end == value + 7 || (end != nullptr && *end != '\0')) {
      if (error != nullptr) {
        *error = "invalid handle value";
      }
      return false;
    }
    const int adopted = _open_osfhandle(static_cast<intptr_t>(raw), _O_WRONLY | _O_BINARY);
    if (adopted < 0) {
      if (error != nullptr) {
        *error = "cannot adopt the event handle";
      }
      return false;
    }
    *out = adopted;
    return true;
#else
    if (error != nullptr) {
      *error = "handle:<value> is only available on Windows";
    }
    return false;
#endif
  }
  char *end = nullptr;
  const long parsed = std::strtol(value, &end, 10);
  if (end == value || (end != nullptr && *end != '\0')) {
    if (error != nullptr) {
      *error = "invalid descriptor value";
    }
    return false;
  }
  *out = static_cast<int>(parsed);
  return true;
}

static const char *program_version = "\xce\x9b-Lang " LANG_VERSION;

// Options whose value is REQUIRED inline or as the next argv token.
static bool ShortOptionTakesArg(char c) { return c == 'o'; }

static bool LongOptionTakesArg(const char *name) {
  return strcmp(name, "output") == 0 || strcmp(name, "code") == 0 || strcmp(name, "bundle-output") == 0 ||
         strcmp(name, "pack-lib") == 0 || strcmp(name, "pack-dir") == 0 || strcmp(name, "app-tag") == 0 ||
         strcmp(name, "app-version") == 0 || strcmp(name, "allow-fs") == 0 || strcmp(name, "deny-fs") == 0 ||
         strcmp(name, "allow-net") == 0 || strcmp(name, "allow-env") == 0 || strcmp(name, "allow-native") == 0 ||
         strcmp(name, "timeout-ms") == 0 || strcmp(name, "max-heap") == 0 || strcmp(name, "max-output-bytes") == 0 ||
         strcmp(name, "max-fs-bytes") == 0 || strcmp(name, "max-coroutines") == 0 ||
         strcmp(name, "allow-fs-read") == 0 || strcmp(name, "allow-fs-write") == 0 ||
         strcmp(name, "allow-net-connect") == 0 || strcmp(name, "allow-net-listen") == 0 ||
         strcmp(name, "allow-env-read") == 0 || strcmp(name, "allow-env-write") == 0 || strcmp(name, "deny-net") == 0 ||
         strcmp(name, "deny-env") == 0 || strcmp(name, "deny-native") == 0 || strcmp(name, "tmp-root") == 0 ||
         strcmp(name, "bytecode-cache-dir") == 0 || strcmp(name, "verify-control") == 0 ||
         strcmp(name, "sandbox-os") == 0 || strcmp(name, "fault-inject") == 0 || strcmp(name, "watchdog-dump") == 0 ||
         strcmp(name, "event-fd") == 0 || strcmp(name, "verify-seed") == 0 || strcmp(name, "verify-epoch-ms") == 0 ||
         strcmp(name, "permission-broker") == 0 || strcmp(name, "watchdog-dump-path") == 0 ||
         strcmp(name, "expect-policy-digest") == 0;
}

// A value-taking option binds the next argv unconditionally (both this hand
// parser and GNU argp), so a flag-shaped token there is silently swallowed:
// `--allow-fs --allow-fs-write /data script.al` bound the grant to the next
// flag and turned the path into the entry program. A value may still start
// with '-' when it is a negative number or a lone "-" (stdin convention).
static bool IsPlausibleOptionValue(const char *token) {
  if (token == nullptr || token[0] != '-') {
    return true;
  }
  if (token[1] == '\0') {
    return true;
  }
  const char second = token[1];
  return (second >= '0' && second <= '9') || second == '.';
}

static void RequireOptionValue(const char *optionToken, int argc, char **argv, int i) {
  if (i + 1 >= argc || !IsPlausibleOptionValue(argv[i + 1])) {
    std::cerr << "option '" << optionToken << "' requires a value" << std::endl;
    exit(1);
  }
}

// Domain-grant capability flags accept an empty value (= the whole domain),
// so a bare form is meaningful: when the next token is another option or the
// interpreter section ends, the flag binds the domain-wide form instead of
// stealing a flag or erroring. Budgets and entry options have no bare form.
static bool BareCapabilityOption(const char *name) {
  static const char *const kNames[] = {
    "allow-fs",          "allow-fs-read",    "allow-fs-write", "deny-fs",     "allow-net",
    "allow-net-connect", "allow-net-listen", "deny-net",       "allow-env",   "allow-env-read",
    "allow-env-write",   "deny-env",         "allow-native",   "deny-native",
  };
  for (const char *known : kNames) {
    if (strcmp(name, known) == 0) {
      return true;
    }
  }
  return false;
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
          // `--code=X`: the code string IS the entry program, so every token
          // after this one is a script argument (the script slot is taken).
          const size_t nameLen = static_cast<size_t>(eqPos - (argv[i] + 2));
          if (nameLen == 4 && strncmp(argv[i] + 2, "code", 4) == 0) {
            return i + 1;
          }
          continue;
        }
        std::string nameOnly = std::string(argv[i] + 2);
        if (LongOptionTakesArg(nameOnly.c_str())) {
          if (BareCapabilityOption(nameOnly.c_str()) && (i + 1 >= argc || !IsPlausibleOptionValue(argv[i + 1]))) {
            // Normalize to the '=' form: the domain-wide bind is then
            // uniform in every parser (the hand loop and argp both read the
            // attached value). argv strings are writable for the process
            // lifetime, and the copy is deliberately never freed.
            std::string eqForm = std::string(argv[i]) + "=";
            argv[i] = strdup(eqForm.c_str());
            continue;
          }
          RequireOptionValue(argv[i], argc, argv, i);
          ++i;
          // `--code X`: the consumed value IS the entry program, so the
          // boundary sits right after it (same rule as the '=' form).
          if (nameOnly == "code") {
            return i + 1;
          }
        }
      }
      continue;
    }

    if (argv[i][0] == '-' && argv[i][1] != '-' && argv[i][1] != '\0') {
      // Toggle short clusters with an attached value (-b=disable) have no
      // argp spelling: the optional-arg declaration only binds attached
      // cluster text for some argp builds, and the cluster's '=' would
      // otherwise parse as an unknown short option. Normalize to the long
      // '=' form so both parsers agree. argv strings are writable for the
      // process lifetime; the copy is deliberately never freed (same
      // discipline as the capability-flag normalization below).
      const char firstChar = argv[i][1];
      const char *eqPos = strchr(argv[i], '=');
      if (eqPos != nullptr && (firstChar == 'r' || firstChar == 'b' || firstChar == 'j')) {
        const char *longName = firstChar == 'r' ? "run" : (firstChar == 'b' ? "bytecode-cache" : "jit");
        std::string eqForm = std::string("--") + longName + eqPos;
        argv[i] = strdup(eqForm.c_str());
        continue;
      }
      bool hasInlineArg = (argv[i][2] != '\0');
      if (!hasInlineArg) {
        bool anyTakesArg = false;
        for (size_t j = 1; argv[i][j] != '\0'; ++j) {
          if (ShortOptionTakesArg(argv[i][j])) {
            anyTakesArg = true;
            break;
          }
        }
        if (anyTakesArg) {
          RequireOptionValue(argv[i], argc, argv, i);
          ++i;
        }
      }
      continue;
    }

    return i + 1;
  }

  return argc;
}

// Names of every control option (the capability gate, its grants and
// denials, and the resource budgets). Two uses share this list: the
// AL_OPTIONS environment channel only accepts these (anything else in the
// variable exits with an error), and a control option typed after the
// script path draws a stderr warning - the token itself is still passed to
// the script verbatim, per the two-level argument contract (interpreter
// options before the script path, everything after belongs to the script).
static const char *const kControlOptionNames[] = {
  "permission",      "permission-audit", "allow-all",          "allow-fs",         "deny-fs",
  "allow-net",       "allow-env",        "allow-run",          "allow-native",     "deny-native",
  "allow-eval",      "allow-signal",     "allow-exit-handler", "allow-terminal",   "allow-gc-collect",
  "allow-fs-read",   "allow-fs-write",   "allow-net-connect",  "allow-net-listen", "allow-env-read",
  "allow-env-write", "no-run",           "no-native",          "no-eval",          "no-signal",
  "no-exit-handler", "no-terminal",      "no-gc-collect",      "no-fs-read",       "no-fs-write",
  "no-net-connect",  "no-net-listen",    "no-env-read",        "no-env-write",     "deny-net",
  "deny-env",        "timeout-ms",       "timeout-hard",       "max-heap",         "max-output-bytes",
  "max-fs-bytes",    "max-coroutines",   "permission-broker",
};
static const char kControlShortOptions[] = "A";

static bool IsControlOptionName(const char *name) {
  // "A" is the short form of --allow-all; the capability binding point
  // accepts it as a key, so the environment channel accepts it too.
  if (strcmp(name, "A") == 0) {
    return true;
  }
  for (const char *known : kControlOptionNames) {
    if (strcmp(name, known) == 0) {
      return true;
    }
  }
  return false;
}

static bool IsControlOptionToken(const char *token) {
  if (token[0] == '-' && token[1] == '-') {
    const char *eqPos = strchr(token + 2, '=');
    const size_t nameLen = eqPos != nullptr ? static_cast<size_t>(eqPos - (token + 2)) : strlen(token + 2);
    if (nameLen == 0) {
      return false;
    }
    std::string name(token + 2, nameLen);
    return IsControlOptionName(name.c_str());
  }
  if (token[0] == '-' && token[1] != '\0' && token[1] != '-') {
    for (size_t i = 1; token[i] != '\0'; ++i) {
      if (strchr(kControlShortOptions, token[i]) != nullptr) {
        return true;
      }
    }
  }
  return false;
}

// Warn (without consuming or rejecting) when a control option sits after
// the script path: the two-level argument contract passes it to the script
// verbatim, but its silent loss is exactly the misplacement the capability
// gate cannot afford to leave invisible. The scan stops at the explicit
// "--" separator and skips the script token itself.
static void WarnMisplacedControlOptions(int argc, char **argv, int boundary) {
  if (boundary >= argc || strcmp(argv[boundary], "--") == 0) {
    return;
  }
  for (int i = boundary; i < argc; ++i) {
    if (strcmp(argv[i], "--") == 0) {
      return;
    }
    if (IsControlOptionToken(argv[i])) {
      std::cerr << "option '" << argv[i]
                << "' appears after the script path: it is passed to the script as an argument and the "
                   "interpreter does not apply it"
                << std::endl;
    }
  }
}

// Single binding point for every capability flag (both platform parsers
// delegate here, so the two option tables cannot drift apart). Returns true
// when key names a capability flag. Bare values (nullptr/empty) mean
// "grant the whole domain" for the list flags. Every capability flag except
// the --max-* budgets turns the gate on.
static bool ApplyCapabilityFlag(struct arguments *arguments, const char *key, const char *arg) {
  const bool bare = arg == nullptr || arg[0] == '\0';
  if (strcmp(key, "permission") == 0) {
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "permission-audit") == 0) {
    arguments->capabilityAudit = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-all") == 0 || strcmp(key, "A") == 0) {
    arguments->allowAll = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-fs") == 0) {
    arguments->allowFs.push_back(bare ? "" : arg);
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-fs-read") == 0) {
    arguments->allowFsRead.push_back(bare ? "" : arg);
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-fs-write") == 0) {
    arguments->allowFsWrite.push_back(bare ? "" : arg);
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "deny-fs") == 0) {
    arguments->denyFs.push_back(bare ? "" : arg);
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-net") == 0) {
    arguments->allowNet.push_back(bare ? "" : arg);
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-net-connect") == 0) {
    arguments->allowNetConnect.push_back(bare ? "" : arg);
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-net-listen") == 0) {
    arguments->allowNetListen.push_back(bare ? "" : arg);
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "deny-net") == 0) {
    arguments->denyNet.push_back(bare ? "" : arg);
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-env") == 0) {
    arguments->allowEnv.push_back(bare ? "" : arg);
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-env-read") == 0) {
    arguments->allowEnvRead.push_back(bare ? "" : arg);
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-env-write") == 0) {
    arguments->allowEnvWrite.push_back(bare ? "" : arg);
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "deny-env") == 0) {
    arguments->denyEnv.push_back(bare ? "" : arg);
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-run") == 0) {
    if (arg != nullptr && arg[0] != '\0') {
      arguments->allowRunRules.push_back(arg);
    } else {
      arguments->allowRun = true;
    }
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "deny-run") == 0) {
    if (!bare) {
      arguments->denyRunRules.push_back(arg);
    }
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "no-run") == 0) {
    arguments->noRun = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "no-fs-read") == 0) {
    arguments->noFsRead = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "no-fs-write") == 0) {
    arguments->noFsWrite = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "no-net-connect") == 0) {
    arguments->noNetConnect = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "no-net-listen") == 0) {
    arguments->noNetListen = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "no-env-read") == 0) {
    arguments->noEnvRead = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "no-env-write") == 0) {
    arguments->noEnvWrite = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-native") == 0) {
    if (bare) {
      arguments->allowNativeAll = true;
    } else {
      arguments->allowNative.push_back(arg);
    }
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "deny-native") == 0) {
    if (!bare) {
      arguments->denyNative.push_back(arg);
    }
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "no-native") == 0) {
    arguments->noNative = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-eval") == 0) {
    arguments->allowEval = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "no-eval") == 0) {
    arguments->noEval = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-signal") == 0) {
    arguments->signalAllow = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "no-signal") == 0) {
    arguments->noSignal = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-exit-handler") == 0) {
    arguments->allowExitHandler = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "no-exit-handler") == 0) {
    arguments->noExitHandler = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-terminal") == 0) {
    arguments->allowTerminal = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "no-terminal") == 0) {
    arguments->noTerminal = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "allow-gc-collect") == 0) {
    arguments->allowGcCollect = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "no-gc-collect") == 0) {
    arguments->noGcCollect = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "timeout-ms") == 0) {
    arguments->timeoutMs = bare ? 0 : atol(arg);
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "timeout-hard") == 0) {
    arguments->timeoutHard = true;
    arguments->capabilityEnabled = true;
  } else if (strcmp(key, "max-heap") == 0) {
    arguments->maxHeapBytes = bare ? 0 : atol(arg);
  } else if (strcmp(key, "max-output-bytes") == 0) {
    arguments->maxOutputBytes = bare ? 0 : atol(arg);
  } else if (strcmp(key, "max-fs-bytes") == 0) {
    arguments->maxFsBytes = bare ? 0 : atol(arg);
  } else if (strcmp(key, "max-coroutines") == 0) {
    arguments->maxCoroutines = bare ? 0 : atol(arg);
  } else if (strcmp(key, "permission-broker") == 0) {
    // The broker address travels with the policy: every interpreter a
    // governed run starts asks the same broker, so a broker denial holds
    // for the nested runs too.
    if (bare) {
      return false;
    }
    arguments->permissionBroker = arg;
  } else {
    return false;
  }
  // Any posture flag except --no-eval means the host asked for a real gate;
  // budgets and timeouts are not posture flags. --no-eval stacked on one of
  // them must only add the Eval denial, never reopen the resource doors.
  if (strcmp(key, "no-eval") != 0 && strncmp(key, "max-", 4) != 0 && strncmp(key, "timeout-", 8) != 0 &&
      strcmp(key, "permission-broker") != 0) {
    arguments->capabilityGateRequested = true;
  }
  return true;
}

// The AL_OPTIONS environment channel: a space-separated list of control
// options applied before the command line, so a host can keep the
// capability gate on regardless of how the command line is assembled
// (precedent: NODE_OPTIONS and JAVA_TOOL_OPTIONS). Command-line options are
// parsed afterwards and override the environment per option; list options
// compound (both entries stay in the list). Only control options are
// accepted here - anything else exits with an error instead of being
// ignored, and packed apps never read the variable (their argument surface
// is verbatim forwarding).
static bool ArgvIgnoresEnv(int argc, char **argv) {
  for (int i = 1; i < argc; ++i) {
    const char *a = argv[i];
    if (strcmp(a, "--") == 0) {
      break;
    }
    if (strcmp(a, "--policy-locked") == 0 || strcmp(a, "--ignore-options-env") == 0) {
      return true;
    }
  }
  return false;
}

// Tokens of one control option channel: whitespace separates tokens, and a
// double-quoted token keeps its whitespace, so a grant for a path with spaces
// survives the channel (the quotes are not part of the token).
static std::vector<std::string> SplitChannelTokens(const std::string &value, const char *channel) {
  std::vector<std::string> tokens;
  std::string token;
  bool inToken = false;
  bool quoted = false;
  for (const char c : value) {
    if (quoted) {
      if (c == '"') {
        quoted = false;
      } else {
        token.push_back(c);
      }
      continue;
    }
    if (c == '"') {
      quoted = true;
      inToken = true;
      continue;
    }
    if (c == ' ' || c == '\t') {
      if (inToken) {
        tokens.push_back(token);
        token.clear();
        inToken = false;
      }
      continue;
    }
    inToken = true;
    token.push_back(c);
  }
  if (quoted) {
    std::cerr << channel << " has an unterminated quoted option: " << value << std::endl;
    exit(1);
  }
  if (inToken) {
    tokens.push_back(token);
  }
  return tokens;
}

// Shared tokenizer of the two environment channels: a whitespace-separated
// list of control options, each bound through the capability flag binding.
static void ApplyControlOptionTokens(struct arguments *arguments, const std::string &value, const char *channel) {
  for (const std::string &token : SplitChannelTokens(value, channel)) {
    std::string longName;
    std::string shortKey;
    const char *key = nullptr;
    const char *arg = nullptr;
    if (token.rfind("--", 0) == 0 && token.size() > 2) {
      const size_t eqPos = token.find('=', 2);
      if (eqPos != std::string::npos) {
        longName = token.substr(2, eqPos - 2);
        arg = token.c_str() + eqPos + 1;
      } else {
        longName = token.substr(2);
      }
      key = longName.c_str();
    } else if (token[0] == '-' && token.size() > 1) {
      shortKey = token.substr(1);
      key = shortKey.c_str();
    } else {
      key = token.c_str();
    }
    if (key == nullptr || !IsControlOptionName(key)) {
      std::cerr << channel << " only accepts control options (--permission, --allow-*, --deny-*, --no-*, "
                << "--max-*, --timeout-*, --permission-broker, -A); got '" << token << "'" << std::endl;
      exit(1);
    }
    if ((strncmp(key, "max-", 4) == 0 || strcmp(key, "permission-broker") == 0) && arg == nullptr) {
      std::cerr << channel << " option needs a value: '" << token << "'" << std::endl;
      exit(1);
    }
    if (!ApplyCapabilityFlag(arguments, key, arg)) {
      std::cerr << channel << " only accepts control options; got '" << token << "'" << std::endl;
      exit(1);
    }
  }
}

static void ApplyEnvironmentOptions(struct arguments *arguments) {
  const char *raw = std::getenv("AL_OPTIONS");
  if (raw == nullptr || raw[0] == '\0') {
    return;
  }
  const std::string value = raw;
  std::cerr << "Picked up AL_OPTIONS=" << value << std::endl;
  arguments->envOptions = value;
  ApplyControlOptionTokens(arguments, value, "AL_OPTIONS");
}

// The inherited policy channel. A run under an enforcing capability policy
// publishes its control options here (the AL_OPTIONS token grammar), and
// every interpreter it starts reads them as a locked baseline: a nested run
// cannot widen the policy of the run that started it, and its own command
// line may only narrow that baseline. The variable is applied regardless of
// --ignore-options-env and --policy-locked, because a nested run must not be
// able to drop its baseline. A packed app reads the variable as well: it is
// an interpreter started by the governed run, and the baseline only denies.
static const char kInheritedOptionsEnv[] = "AL_INHERITED_OPTIONS";

// Denials narrow a policy; every other control option can widen one.
static bool IsNarrowingControlName(const char *name) {
  return strncmp(name, "deny-", 5) == 0 || strncmp(name, "no-", 3) == 0;
}

static bool ControlOptionTakesValue(const char *name) {
  return strncmp(name, "max-", 4) == 0 || strcmp(name, "timeout-ms") == 0 || strcmp(name, "permission-broker") == 0;
}

// Key of one command-line token when it spells a control option, else "".
static std::string CommandLineControlKey(const char *token) {
  if (strncmp(token, "--", 2) == 0 && token[2] != '\0') {
    const char *eq = strchr(token, '=');
    return eq != nullptr ? std::string(token + 2, static_cast<size_t>(eq - (token + 2))) : std::string(token + 2);
  }
  if (token[0] == '-' && token[1] != '\0') {
    return std::string(token + 1);
  }
  return std::string();
}

static void ApplyInheritedPolicy(struct arguments *arguments) {
  const char *raw = std::getenv(kInheritedOptionsEnv);
  if (raw == nullptr || raw[0] == '\0') {
    return;
  }
  const std::string value = raw;
  std::cerr << "Picked up " << kInheritedOptionsEnv << "=" << value << std::endl;
  ApplyControlOptionTokens(arguments, value, kInheritedOptionsEnv);
  arguments->inheritedPolicy = true;
  arguments->inheritedOptions = value;
}

// Under an inherited policy the command line may only narrow the baseline:
// its denials (--deny-*, --no-*) apply, while grants, audit mode and budgets
// stay as inherited. Every ignored command-line token is reported, so a
// widening attempt is never silent.
static void EnforceInheritedPolicy(struct arguments *arguments, const struct arguments &baseline, int argc,
                                   char **argv) {
  if (!arguments->inheritedPolicy) {
    return;
  }
  const int boundary = FindArgBoundary(argc, argv);
  for (int i = 1; i < boundary; ++i) {
    const std::string key = CommandLineControlKey(argv[i]);
    if (!key.empty() && IsControlOptionName(key.c_str()) && !IsNarrowingControlName(key.c_str())) {
      std::cerr << "al: ignoring '" << argv[i] << "': the capability policy is inherited from the parent run"
                << std::endl;
    }
  }
  arguments->capabilityEnabled = baseline.capabilityEnabled;
  arguments->capabilityAudit = baseline.capabilityAudit;
  arguments->capabilityGateRequested = baseline.capabilityGateRequested;
  arguments->allowAll = baseline.allowAll;
  arguments->allowFs = baseline.allowFs;
  arguments->allowFsRead = baseline.allowFsRead;
  arguments->allowFsWrite = baseline.allowFsWrite;
  arguments->allowNet = baseline.allowNet;
  arguments->allowNetConnect = baseline.allowNetConnect;
  arguments->allowNetListen = baseline.allowNetListen;
  arguments->allowEnv = baseline.allowEnv;
  arguments->allowEnvRead = baseline.allowEnvRead;
  arguments->allowEnvWrite = baseline.allowEnvWrite;
  arguments->allowRun = baseline.allowRun;
  arguments->allowRunRules = baseline.allowRunRules;
  arguments->allowNativeAll = baseline.allowNativeAll;
  arguments->allowNative = baseline.allowNative;
  arguments->allowEval = baseline.allowEval;
  arguments->signalAllow = baseline.signalAllow;
  arguments->allowExitHandler = baseline.allowExitHandler;
  arguments->allowTerminal = baseline.allowTerminal;
  arguments->allowGcCollect = baseline.allowGcCollect;
  arguments->maxHeapBytes = baseline.maxHeapBytes;
  arguments->maxOutputBytes = baseline.maxOutputBytes;
  arguments->maxFsBytes = baseline.maxFsBytes;
  arguments->maxCoroutines = baseline.maxCoroutines;
  arguments->timeoutMs = baseline.timeoutMs;
  arguments->timeoutHard = baseline.timeoutHard;
  // The broker address is part of the inherited baseline: a nested run keeps
  // asking the broker of the run that started it.
  arguments->permissionBroker = baseline.permissionBroker;
}

// The control options this run applies, in application order. A run under an
// enforcing policy publishes the text to the interpreters it starts.
static std::string CollectPolicyOptions(const struct arguments &arguments, int argc, char **argv) {
  std::string out;
  auto append = [&out](const std::string &token) {
    if (token.empty()) {
      return;
    }
    std::string published = token;
    if (token.find_first_of(" \t") != std::string::npos) {
      // A value with whitespace is quoted, so the nested run reads it back as
      // one token. A quote inside a value cannot travel: refusing the run is
      // the fail-closed answer, a nested run with a different policy is not.
      if (token.find('"') != std::string::npos) {
        std::cerr << "al: cannot publish a policy option that contains a quote: " << token << std::endl;
        exit(1);
      }
      published = "\"" + token + "\"";
    }
    if (!out.empty()) {
      out += ' ';
    }
    out += published;
  };
  // The two environment channels arrive as channel text: their tokens are
  // published one by one, so a value that was quoted on the way in is
  // published quoted again rather than as one oversized token.
  for (const std::string &token : SplitChannelTokens(arguments.inheritedOptions, kInheritedOptionsEnv)) {
    append(token);
  }
  for (const std::string &token : SplitChannelTokens(arguments.envOptions, "AL_OPTIONS")) {
    append(token);
  }
  const int boundary = FindArgBoundary(argc, argv);
  for (int i = 1; i < boundary; ++i) {
    const std::string key = CommandLineControlKey(argv[i]);
    if (key.empty() || !IsControlOptionName(key.c_str())) {
      continue;
    }
    std::string token = argv[i];
    if (strchr(argv[i], '=') == nullptr && ControlOptionTakesValue(key.c_str()) && i + 1 < boundary) {
      token += '=';
      token += argv[i + 1];
      ++i;
    }
    if (arguments.inheritedPolicy && !IsNarrowingControlName(key.c_str())) {
      continue;
    }
    append(token);
  }
  return out;
}

// Environment channels applied before the command line by both option
// parsers. Returns the inherited baseline the command line may only narrow.
static struct arguments ApplyPolicyChannels(struct arguments *arguments, int argc, char **argv) {
  ApplyInheritedPolicy(arguments);
  const struct arguments baseline = *arguments;
  if (!ArgvIgnoresEnv(argc, argv) && !arguments->inheritedPolicy) {
    ApplyEnvironmentOptions(arguments);
  }
  return baseline;
}

// Post-parse steps shared by both option parsers.
static void FinishPolicyChannels(struct arguments *arguments, const struct arguments &baseline, int argc, char **argv) {
  EnforceInheritedPolicy(arguments, baseline, argc, argv);
  arguments->policyOptions = CollectPolicyOptions(*arguments, argc, argv);
}

void SetInheritedPolicyOptions(const std::string &options) {
#ifdef _WIN32
  if (_putenv_s(kInheritedOptionsEnv, options.c_str()) != 0) {
#else
  if (setenv(kInheritedOptionsEnv, options.c_str(), 1) != 0) {
#endif
    std::cerr << "al: cannot publish the inherited policy options" << std::endl;
    exit(1);
  }
}

#if defined(_WIN32) || defined(__APPLE__)

// Toggle options documented as "--name[=disable]": the bare form means
// "enabled" and must never swallow the following token (the script path),
// while the attached forms -b=disable / --bytecode-cache=disable bind the
// value. The same shape applies to --run and --jit. Only the hand parser
// (Windows and Apple) needs this - the argp path encodes the optional value
// in the option table.
static bool ShortOptionIsToggle(char c) { return c == 'r' || c == 'b' || c == 'j'; }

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
  std::cerr << "  --pack-dir DIR    Copy every file below DIR into the packed payload, keeping the layout (repeatable)"
            << std::endl;
  std::cerr << "  --app-tag TAG     Application tag for the packed trailer (default: output file name)" << std::endl;
  std::cerr << "  --app-version VER Release string advertised to the packed app via AL_APP_VERSION" << std::endl;
  std::cerr << "  --permission      Enable the capability gate (fs/net/env/spawn default-deny)" << std::endl;
  std::cerr << "  --permission-audit  Record capability violations on stderr instead of denying" << std::endl;
  std::cerr << "  -A, --allow-all   Grant every capability (never overrides --no-* unconditional denials)" << std::endl;
  std::cerr << "  --allow-fs PATH   Allow filesystem READ+WRITE access under PATH (repeatable)" << std::endl;
  std::cerr << "  --allow-fs-read PATH   Allow filesystem READ access under PATH (repeatable)" << std::endl;
  std::cerr << "  --allow-fs-write PATH  Allow filesystem WRITE access under PATH (repeatable)" << std::endl;
  std::cerr << "  --deny-fs PATH    Deny filesystem access under PATH (wins over every fs allow)" << std::endl;
  std::cerr << "  --allow-net HOST  Allow network CONNECT+LISTEN for HOST (repeatable)" << std::endl;
  std::cerr << "  --allow-net-connect HOST  Allow network CONNECT to HOST (repeatable)" << std::endl;
  std::cerr << "  --allow-net-listen HOST   Allow network LISTEN on HOST (repeatable)" << std::endl;
  std::cerr << "  --deny-net HOST   Deny network access to HOST (wins over every net allow)" << std::endl;
  std::cerr << "  --allow-env VAR   Allow reading+writing environment variable VAR (repeatable)" << std::endl;
  std::cerr << "  --allow-env-read VAR   Allow reading environment variable VAR (repeatable)" << std::endl;
  std::cerr << "  --allow-env-write VAR  Allow writing environment variable VAR (repeatable)" << std::endl;
  std::cerr << "  --deny-env VAR    Deny environment variable VAR (wins over every env allow)" << std::endl;
  std::cerr << "  --allow-run       Allow spawning subprocesses" << std::endl;
  std::cerr << "  --no-run          Forbid spawning subprocesses (overrides --allow-run and -A)" << std::endl;
  std::cerr << "  --no-fs-read      Forbid every filesystem read (overrides all fs grants and -A)" << std::endl;
  std::cerr << "  --no-fs-write     Forbid every filesystem write (overrides all fs grants and -A)" << std::endl;
  std::cerr << "  --no-net-connect  Forbid every network connect (overrides all net grants and -A)" << std::endl;
  std::cerr << "  --no-net-listen   Forbid every network listen (overrides all net grants and -A)" << std::endl;
  std::cerr << "  --no-env-read     Forbid every environment read (overrides all env grants and -A)" << std::endl;
  std::cerr << "  --no-env-write    Forbid every environment write (overrides all env grants and -A)" << std::endl;
  std::cerr << "  --allow-native MOD  Allow loading native module MOD (repeatable)" << std::endl;
  std::cerr << "  --deny-native MOD Deny loading native module MOD (wins over every native allow)" << std::endl;
  std::cerr << "  --no-native       Forbid loading any native module" << std::endl;
  std::cerr << "  --allow-eval      Allow eval/exec in gated mode" << std::endl;
  std::cerr << "  --no-eval         Forbid eval/exec (resource doors stay open; overrides --allow-eval and -A)"
            << std::endl;
  std::cerr << "  --allow-signal    Allow signal.enableSignals/waitSignal in gated mode" << std::endl;
  std::cerr << "  --no-signal       Forbid signal.enableSignals/waitSignal (overrides --allow-signal and -A)"
            << std::endl;
  std::cerr << "  --allow-exit-handler  Allow registerExitHandler in gated mode (denied by default)" << std::endl;
  std::cerr << "  --no-exit-handler  Forbid registerExitHandler (overrides --allow-exit-handler and -A)" << std::endl;
  std::cerr << "  --allow-terminal  Allow terminal raw-mode operations in gated mode" << std::endl;
  std::cerr << "  --no-terminal     Forbid terminal raw-mode operations (overrides --allow-terminal and -A)"
            << std::endl;
  std::cerr << "  --allow-gc-collect  Allow gc.collect in gated mode" << std::endl;
  std::cerr << "  --no-gc-collect   Forbid gc.collect (overrides --allow-gc-collect and -A)" << std::endl;
  std::cerr << "  --max-heap BYTES  GC heap footprint ceiling" << std::endl;
  std::cerr << "  --max-output-bytes BYTES  stdout byte ceiling (stderr not counted)" << std::endl;
  std::cerr << "  --max-fs-bytes BYTES  per-call fs write-size ceiling" << std::endl;
  std::cerr << "  --max-coroutines N  live-coroutine ceiling" << std::endl;
  std::cerr << "  --verify-mode     Enable deterministic verification runtime" << std::endl;
  std::cerr << "  --verify-control CHANNEL  Verification control channel (unix:PATH|tcp:PORT|stdio)" << std::endl;
  std::cerr << "  --verify-seed N   Initial deterministic random seed" << std::endl;
  std::cerr << "  --verify-epoch-ms MS  Virtual wall-clock epoch in milliseconds" << std::endl;
  std::cerr << "  --tmp-root DIR    Verification temporary root" << std::endl;
  std::cerr << "  --bytecode-cache-dir DIR  Redirect bytecode cache root" << std::endl;
  std::cerr << "  --policy-locked   Lock the host-injected policy and ignore AL_OPTIONS" << std::endl;
  std::cerr << "  --ignore-options-env  Ignore AL_OPTIONS environment preload" << std::endl;
  std::cerr << "  --sandbox-os POLICY  Apply OS sandbox policy file (fail-closed)" << std::endl;
  std::cerr << "  --permission-broker PATH  Local permission broker socket (fail-closed)" << std::endl;
  std::cerr << "  --fault-inject RULE  Deterministic fault injection rules" << std::endl;
  std::cerr << "  --event-fd FD     Write structured JSONL events to FD" << std::endl;
  std::cerr << "  --watchdog-dump MODE  Watchdog dump mode: full|metadata|off" << std::endl;
  std::cerr << "  --watchdog-dump-path FILE  Watchdog dump output path" << std::endl;
  std::cerr << "  --expect-policy-digest HEX  Fail startup unless the effective digest matches" << std::endl;
  std::cerr << "  --stdout-diagnostics  Print diagnostics to stdout instead of stderr (transition valve)" << std::endl;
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
  // Capability flags share one binding point with the argp parser (see
  // ApplyCapabilityFlag); everything else stays in this chain.
  if (ApplyCapabilityFlag(arguments, key, arg)) {
    return true;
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
  } else if (strcmp(key, "pack-dir") == 0) {
    arguments->packDirs.push_back(arg);
  } else if (strcmp(key, "app-tag") == 0) {
    arguments->appTag = arg;
  } else if (strcmp(key, "app-version") == 0) {
    arguments->appVersion = arg;
  } else if (strcmp(key, "stdout-diagnostics") == 0) {
    arguments->stdoutDiagnostics = true;
  } else if (strcmp(key, "verify-mode") == 0) {
    arguments->verifyMode = true;
  } else if (strcmp(key, "verify-control") == 0) {
    arguments->verifyControl = arg ? arg : "";
  } else if (strcmp(key, "ignore-options-env") == 0) {
    arguments->ignoreOptionsEnv = true;
  } else if (strcmp(key, "policy-locked") == 0) {
    arguments->policyLocked = true;
  } else if (strcmp(key, "tmp-root") == 0) {
    arguments->tmpRoot = arg ? arg : "";
  } else if (strcmp(key, "bytecode-cache-dir") == 0) {
    arguments->cacheRoot = arg ? arg : "";
  } else if (strcmp(key, "sandbox-os") == 0) {
    arguments->sandboxOs = arg ? arg : "";
  } else if (strcmp(key, "fault-inject") == 0) {
    arguments->faultInject = arg ? arg : "";
  } else if (strcmp(key, "watchdog-dump") == 0) {
    arguments->watchdogDump = arg ? arg : "";
  } else if (strcmp(key, "watchdog-dump-path") == 0) {
    arguments->watchdogDumpPath = arg ? arg : "";
  } else if (strcmp(key, "expect-policy-digest") == 0) {
    arguments->expectPolicyDigest = arg ? arg : "";
  } else if (strcmp(key, "event-fd") == 0) {
    std::string fdError;
    int parsedFd = -1;
    if (!ParseEventFdValue(arg, &parsedFd, &fdError)) {
      std::fprintf(stderr, "al: --event-fd: %s\n", fdError.c_str());
      std::exit(EXIT_FAILURE);
    }
    arguments->eventFd = parsedFd;
  } else if (strcmp(key, "verify-seed") == 0) {
    arguments->hasVerifySeed = true;
    arguments->verifySeed = arg ? std::strtoull(arg, nullptr, 10) : 0;
  } else if (strcmp(key, "verify-epoch-ms") == 0) {
    arguments->verifyEpochMs = arg ? std::strtoll(arg, nullptr, 10) : 0;
  } else if (strcmp(key, "permission-broker") == 0) {
    arguments->permissionBroker = arg ? arg : "";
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
  arguments.eventFd = -1;
  const struct arguments policyBaseline = ApplyPolicyChannels(&arguments, argc, argv);

  int boundary = FindArgBoundary(argc, argv);
  WarnMisplacedControlOptions(argc, argv, boundary);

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
      // The boundary scan stops at the first positional (or right after a
      // --code entry string), so this branch sees at most one positional: the
      // script file. A second one means the scan was bypassed (SFX-free hand
      // call) - GNU argp rejects it the same way instead of silently running
      // the first positional only.
      if (arguments.scriptFile[0] == '?') {
        arguments.scriptFile = arg;
      } else {
        PrintUsage();
        exit(1);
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
        bool consumedValue = false;
        if (ShortOptionTakesArg(arg[j])) {
          if (arg[j + 1] != '\0') {
            shortArg = &arg[j + 1];
            consumedValue = true;
          } else if (i + 1 < argCount) {
            shortArg = argv[++i];
            consumedValue = true;
          }
        } else if (ShortOptionIsToggle(arg[j]) && arg[j + 1] == '=') {
          // Attached toggle value: -b=disable binds "=disable" (the leading
          // '=' is stripped in ParseOptionWin) and ends the cluster.
          shortArg = &arg[j + 1];
          consumedValue = true;
        }
        if (!ParseOptionWin(&arguments, key, shortArg)) {
          PrintUsage();
          exit(1);
        }
        if (consumedValue) {
          break;
        }
      }
    }
  }

  FinishPolicyChannels(&arguments, policyBaseline, argc, argv);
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
  {"run", 'r', "ENABLED", OPTION_ARG_OPTIONAL, "Interpret code (default: enabled). Use --run=disable to disable"},
  {"interpret", 0, 0, OPTION_ALIAS},
  {"output", 'o', "<FILE>", 0, "Output bytecode to FILE [to-be-supported]"},
  {"code", 2, "<CODE>", 0, "Execute code string. Auto-detected if arg is not .al file"},
  {"bytecode-cache", 'b', "ENABLED", OPTION_ARG_OPTIONAL,
   "Enable module bytecode cache (default: enabled). Use --bytecode-cache=disable to disable"},
  {"jit", 'j', "ENABLED", OPTION_ARG_OPTIONAL,
   "Enable JIT compilation (default: enabled). Use --jit=disable to disable"},
  {"jit-dump", 4, 0, 0, "Dump JIT compiled machine code to stderr (hex bytes) for debugging"},
  {"from-cache", 'f', 0, 0, "Run from .alc bytecode cache without source files"},
  {"bundle", 'B', 0, 0, "Create .alb bundle directory from compiled program"},
  {"bundle-output", 3, "<DIR>", 0, "Output bundle directory path (used with --bundle)"},
  {"pack", 5, 0, 0, "Create a self-extracting single-file executable"},
  {"pack-lib", 6, "<FILE>", 0, "Extra file copied into the packed payload (repeatable, used with --pack)"},
  {"pack-dir", 12, "<DIR>", 0,
   "Copy every file below DIR into the packed payload under its relative path (repeatable, used with --pack)"},
  {"app-tag", 9, "<TAG>", 0, "Application tag for the packed trailer (default: output file name)"},
  {"app-version", 10, "<VER>", 0, "Release string advertised to the packed app via AL_APP_VERSION"},
  {"permission", 11, 0, 0, "Enable the capability gate: fs/net/env/spawn default-deny"},
  {"permission-audit", 13, 0, 0, "Record capability violations on stderr instead of denying"},
  {"allow-all", 'A', 0, 0, "Grant every capability (escape valve; never overrides --no-* unconditional denials)"},
  {"allow-fs", 14, "<PATH>", 0, "Allow filesystem READ+WRITE access under PATH (repeatable; empty value = all)"},
  {"deny-fs", 15, "<PATH>", 0, "Deny filesystem access under PATH (repeatable; wins over every fs allow)"},
  {"allow-net", 16, "<HOST>", 0, "Allow network CONNECT+LISTEN for HOST (repeatable; empty value = all)"},
  {"allow-env", 17, "<VAR>", 0, "Allow environment variable VAR (repeatable; empty value = all)"},
  {"allow-run", 18, "<EXE>", OPTION_ARG_OPTIONAL,
   "Allow spawning subprocesses; bare grants all, --allow-run=<path|name> adds a rule"},
  {"deny-run", 61, "<EXE>", 0, "Deny spawning executable EXE (path or name; repeatable)"},
  {"tmp-root", 62, "<DIR>", 0, "Verification temporary root directory"},
  {"bytecode-cache-dir", 63, "<DIR>", 0, "Redirect bytecode cache root directory"},
  {"verify-mode", 64, 0, 0, "Enable deterministic verification runtime"},
  {"verify-control", 78, "<CHANNEL>", 0, "Verification control channel (unix-socket path, named pipe, or stdio)"},
  {"ignore-options-env", 77, 0, 0, "Ignore AL_OPTIONS environment preload"},
  {"policy-locked", 67, 0, 0, "Lock the host-injected policy and ignore AL_OPTIONS"},
  {"sandbox-os", 68, "<POLICY>", 0, "Enable OS sandbox from policy file"},
  {"fault-inject", 69, "<POLICY>", 0, "Enable deterministic fault injection policy"},
  {"watchdog-dump", 70, "<MODE>", 0, "Watchdog dump mode: full|metadata|off"},
  {"event-fd", 71, "<FD>", 0, "Write structured JSONL events to file descriptor FD"},
  {"verify-seed", 72, "<N>", 0, "Initial random seed for the verification runtime"},
  {"verify-epoch-ms", 73, "<MS>", 0, "Initial wall-clock epoch in milliseconds for the virtual clock"},
  {"permission-broker", 74, "<PATH>", 0, "Local permission broker socket path (fail-closed)"},
  {"watchdog-dump-path", 75, "<FILE>", 0, "Watchdog dump output file path"},
  {"expect-policy-digest", 76, "<HEX>", 0, "Fail startup unless the effective policy digest matches"},
  {"allow-native", 19, "<MOD>", 0, "Allow loading native module MOD (repeatable; empty value = all)"},
  {"no-native", 20, 0, 0, "Forbid loading any native module (implies the permission gate)"},
  {"allow-eval", 21, 0, 0, "Allow eval/exec in gated mode"},
  {"timeout-ms", 22, "<MS>", 0, "Wall-clock budget in ms (0 = none); requires the permission gate"},
  {"timeout-hard", 23, 0, 0, "With --timeout-ms: abort via the watchdog instead of a catchable error"},
  {"allow-signal", 24, 0, 0, "Allow signal.enableSignals/waitSignal in gated mode"},
  {"no-eval", 25, 0, 0, "Forbid eval/exec (solo gate: resource gates stay open; overrides --allow-eval and -A)"},
  {"allow-fs-read", 32, "<PATH>", 0, "Allow filesystem READ access under PATH (repeatable; empty value = all)"},
  {"allow-fs-write", 33, "<PATH>", 0, "Allow filesystem WRITE access under PATH (repeatable; empty value = all)"},
  {"allow-net-connect", 34, "<HOST>", 0, "Allow network CONNECT to HOST (repeatable; empty value = all)"},
  {"allow-net-listen", 35, "<HOST>", 0, "Allow network LISTEN on HOST (repeatable; empty value = all)"},
  {"deny-net", 36, "<HOST>", 0, "Deny network access to HOST (repeatable; wins over every net allow)"},
  {"allow-env-read", 37, "<VAR>", 0, "Allow reading environment variable VAR (repeatable; empty value = all)"},
  {"allow-env-write", 38, "<VAR>", 0, "Allow writing environment variable VAR (repeatable; empty value = all)"},
  {"deny-env", 39, "<VAR>", 0, "Deny environment variable VAR (repeatable; wins over every env allow)"},
  {"deny-native", 40, "<MOD>", 0, "Deny loading native module MOD (repeatable; wins over every native allow)"},
  {"no-run", 41, 0, 0, "Forbid spawning subprocesses (overrides --allow-run and -A)"},
  {"no-fs-read", 45, 0, 0,
   "Forbid every filesystem read (overrides all fs grants and -A; effective in ungated runs too)"},
  {"no-fs-write", 46, 0, 0,
   "Forbid every filesystem write (overrides all fs grants and -A; effective in ungated runs too)"},
  {"no-net-connect", 47, 0, 0,
   "Forbid every network connect (overrides all net grants and -A; effective in ungated runs too)"},
  {"no-net-listen", 48, 0, 0,
   "Forbid every network listen (overrides all net grants and -A; effective in ungated runs too)"},
  {"no-env-read", 49, 0, 0,
   "Forbid every environment read (overrides all env grants and -A; effective in ungated runs too)"},
  {"no-env-write", 50, 0, 0,
   "Forbid every environment write (overrides all env grants and -A; effective in ungated runs too)"},
  {"allow-exit-handler", 42, 0, 0, "Allow registerExitHandler in gated mode (denied by default)"},
  {"no-exit-handler", 52, 0, 0, "Forbid registerExitHandler (overrides --allow-exit-handler and -A)"},
  {"allow-terminal", 43, 0, 0, "Allow terminal raw-mode operations in gated mode"},
  {"no-terminal", 53, 0, 0, "Forbid terminal raw-mode operations (overrides --allow-terminal and -A)"},
  {"allow-gc-collect", 44, 0, 0, "Allow gc.collect in gated mode"},
  {"no-gc-collect", 54, 0, 0, "Forbid gc.collect (overrides --allow-gc-collect and -A)"},
  {"no-signal", 51, 0, 0, "Forbid signal.enableSignals/waitSignal (overrides --allow-signal and -A)"},
  {"max-heap", 26, "<BYTES>", 0, "GC heap footprint ceiling (soft budget error; wins per run)"},
  {"max-output-bytes", 27, "<BYTES>", 0, "stdout byte ceiling (catchable budget error; stderr not counted)"},
  {"max-fs-bytes", 28, "<BYTES>", 0, "per-call fs write-size ceiling (writeFile/writeBytes/appendFile)"},
  {"max-coroutines", 29, "<N>", 0, "live-coroutine ceiling (spawn throws a catchable error)"},
  {"stdout-diagnostics", 30, 0, 0, "Transition valve: print diagnostics to stdout instead of stderr"},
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
  // Capability flags share one binding point with the hand-rolled parser
  // (see ApplyCapabilityFlag); argp hands over the long name for each key.
  static const struct {
    int key;
    const char *name;
  } kCapabilityKeys[] = {
    {11, "permission"},        {13, "permission-audit"}, {'A', "allow-all"},     {14, "allow-fs"},
    {32, "allow-fs-read"},     {33, "allow-fs-write"},   {15, "deny-fs"},        {16, "allow-net"},
    {34, "allow-net-connect"}, {35, "allow-net-listen"}, {36, "deny-net"},       {17, "allow-env"},
    {37, "allow-env-read"},    {38, "allow-env-write"},  {39, "deny-env"},       {18, "allow-run"},
    {61, "deny-run"},          {41, "no-run"},           {45, "no-fs-read"},     {46, "no-fs-write"},
    {47, "no-net-connect"},    {48, "no-net-listen"},    {49, "no-env-read"},    {50, "no-env-write"},
    {19, "allow-native"},      {40, "deny-native"},      {20, "no-native"},      {21, "allow-eval"},
    {25, "no-eval"},           {24, "allow-signal"},     {51, "no-signal"},      {42, "allow-exit-handler"},
    {52, "no-exit-handler"},   {43, "allow-terminal"},   {53, "no-terminal"},    {44, "allow-gc-collect"},
    {54, "no-gc-collect"},     {22, "timeout-ms"},       {23, "timeout-hard"},   {26, "max-heap"},
    {27, "max-output-bytes"},  {28, "max-fs-bytes"},     {29, "max-coroutines"},
  };
  for (const auto &entry : kCapabilityKeys) {
    if (entry.key == key) {
      if (!ApplyCapabilityFlag(arguments, entry.name, arg)) {
        return ARGP_ERR_UNKNOWN;
      }
      return 0;
    }
  }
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
      arguments->interpret = (arg && (strcmp(arg, "disable") == 0 || strcmp(arg, "0") == 0)) ? false : true;
      break;
    case 'o':
      arguments->output = arg;
      break;

    case 2:
      arguments->codeString = arg;
      break;

    case 'b':
      arguments->bytecodeCache = (arg && (strcmp(arg, "disable") == 0 || strcmp(arg, "0") == 0)) ? false : true;
      break;

    case 'j':
      arguments->jitEnabled = (arg && (strcmp(arg, "disable") == 0 || strcmp(arg, "0") == 0)) ? false : true;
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

    case 12:
      arguments->packDirs.push_back(arg);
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

    case 30:
      arguments->stdoutDiagnostics = true;
      break;

    case 62:
      arguments->tmpRoot = arg ? arg : "";
      break;
    case 63:
      arguments->cacheRoot = arg ? arg : "";
      break;
    case 64:
      arguments->verifyMode = true;
      break;
    case 78:
      arguments->verifyControl = arg ? arg : "";
      break;
    case 77:
      arguments->ignoreOptionsEnv = true;
      break;
    case 67:
      arguments->policyLocked = true;
      break;
    case 68:
      arguments->sandboxOs = arg ? arg : "";
      break;
    case 69:
      arguments->faultInject = arg ? arg : "";
      break;
    case 70:
      arguments->watchdogDump = arg ? arg : "";
      break;
    case 71: {
      std::string fdError;
      int parsedFd = -1;
      if (!ParseEventFdValue(arg, &parsedFd, &fdError)) {
        std::fprintf(stderr, "al: --event-fd: %s\n", fdError.c_str());
        std::exit(EXIT_FAILURE);
      }
      arguments->eventFd = parsedFd;
      break;
    }
    case 72:
      arguments->hasVerifySeed = true;
      arguments->verifySeed = arg ? std::strtoull(arg, nullptr, 10) : 0;
      break;
    case 73:
      arguments->verifyEpochMs = arg ? std::strtoll(arg, nullptr, 10) : 0;
      break;
    case 74:
      arguments->permissionBroker = arg ? arg : "";
      break;
    case 75:
      arguments->watchdogDumpPath = arg ? arg : "";
      break;
    case 76:
      arguments->expectPolicyDigest = arg ? arg : "";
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
      // A command line without an entry program is reported by main, with
      // the same missing-script diagnostic the hand parser's platforms get
      // (the value-taking options can bind the script path as their value).
      // Self-extracting apps (noScriptOk) legitimately run without a script
      // argument: their entry program is embedded in the binary.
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
  // The event descriptor uses -1 as its unset sentinel (the source-run
  // parsers initialize it the same way). Zero-initialized memory would hand
  // the runtime descriptor 0 -- the terminal for an interactively launched
  // app -- as its structured event sink.
  arguments.eventFd = -1;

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
  if (terminalActions == 0) {
    // The inherited policy channel is the one control input a packed app
    // takes: a run under an enforcing capability policy publishes it, and the
    // embedded program applies it as a locked baseline, like every other
    // interpreter that run starts. The baseline only denies, so an inherited
    // value never widens what the artifact does by default, and the pick-up
    // notice on stderr tells the host the policy arrived. AL_OPTIONS stays
    // unread: a shipped artifact keeps its own defaults. App arguments are
    // never control options here, so the command line is not consulted.
    ApplyInheritedPolicy(&arguments);
    arguments.policyOptions = CollectPolicyOptions(arguments, 0, nullptr);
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
  arguments.eventFd = -1;
  const struct arguments policyBaseline = ApplyPolicyChannels(&arguments, argc, argv);

  int boundary = FindArgBoundary(argc, argv);
  WarnMisplacedControlOptions(argc, argv, boundary);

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
  FinishPolicyChannels(&arguments, policyBaseline, argc, argv);
  return arguments;
#endif
}
