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

#ifndef __CLI_OPTIONS_H__
#define __CLI_OPTIONS_H__

#include <string>
#include <vector>
#if defined(_WIN32) || defined(__APPLE__)
#include <cstring>
#include <iostream>
#else
#include <argp.h>
#endif

struct arguments {
  const char *scriptFile;
  std::vector<std::string> scriptOpts;
  bool lex;
  bool parse;
  bool compile;
  bool silent;
  bool interpret;
  bool timing;
  const char *output;
  const char *codeString;
  bool bytecodeCache;
  bool fromCache;
  bool createBundle;
  const char *bundleOutput;
  // --pack: build a self-extracting single-file executable (implies bundle
  // compilation, no interpretation). --pack-lib: extra files copied into the
  // payload root by basename (repeatable).
  bool packApp;
  std::vector<std::string> packLibs;
  // --app-tag: application tag carried in the SFX trailer (empty = derive
  // from the output file name). Must identify the app, not the release:
  // uninstall sweeps every extraction cache under <tag>-*.
  const char *appTag;
  // --app-version: release string carried in the SFX trailer and advertised
  // to the embedded program through AL_APP_VERSION (empty = absent).
  const char *appVersion;
  // --install / --uninstall: stub-level distribution lifecycle for packed
  // apps (copy self into the user-local bin dir / remove that copy plus this
  // app's extraction cache entry). Mutually exclusive terminal actions
  // processed right after option parsing, before any script handling.
  bool installApp;
  bool uninstallApp;
  // --version on a packed app: print "<app tag> <app version>" from the
  // trailer and exit (terminal action like install/uninstall).
  bool versionApp;
  // === Capability gate (execution governance, design/ai_safety_plan.md) ===
  // --permission / --agent enable the gate; --allow-*/--deny-* shape the
  // policy; -A grants everything; --permission-audit records violations.
  bool capabilityEnabled;
  bool agentBundle;
  bool capabilityAudit;
  bool allowAll;
  std::vector<std::string> allowFs;
  std::vector<std::string> denyFs;
  std::vector<std::string> allowNet;
  std::vector<std::string> allowEnv;
  bool allowRun;
  bool noNative;
  bool allowNativeAll;
  std::vector<std::string> allowNative;
  bool allowEval;
  bool signalAllow;
  bool noEval;
  long maxHeapBytes;
  long maxOutputBytes;
  long maxFsBytes;
  long maxCoroutines;
  bool stdoutDiagnostics;
  // --timeout-ms: wall-clock budget (0 = none); --timeout-hard aborts via
  // the watchdog instead of throwing the catchable budget error.
  long timeoutMs;
  bool timeoutHard;
  bool jitEnabled;
  bool jitDump;
  // Self-extracting single-file apps carry their entry program inside the
  // binary, so a missing positional script argument is valid there. When set,
  // no script/no --code no longer triggers the usage error (POSIX argp).
  bool noScriptOk;
};

struct arguments GetOptions(int argc, char **argv, bool noScriptOk = false);

#endif  // __CLI_OPTIONS_H__