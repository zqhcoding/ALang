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
  // payload root by basename (repeatable). --pack-dir: every file below a
  // directory copied into the payload under its path relative to that
  // directory (repeatable), so same-named files keep their layout.
  bool packApp;
  std::vector<std::string> packLibs;
  std::vector<std::string> packDirs;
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
  // Layered flags: --permission sets the base posture (default-deny),
  // --allow-*/--deny-* grant or refuse per operation (direction split for
  // fs/net/env), and every --no-* is a hard denial that beats every grant
  // and -A (also effective in ungated runs). Budgets live in --max-*/--timeout-*.
  // Composition order is documented in ApplyCapabilityPolicy (main.cc).
  bool capabilityEnabled;
  bool capabilityAudit;
  // True when any capability-posture flag other than --no-eval was applied.
  // --no-eval is a solo gate: it opens the resource doors only when it is the
  // sole posture flag. Stacking it on --permission (or any grant/deny) keeps
  // the requested gate and just adds the Eval denial.
  bool capabilityGateRequested;
  bool allowAll;
  std::vector<std::string> allowFs;
  std::vector<std::string> allowFsRead;
  std::vector<std::string> allowFsWrite;
  std::vector<std::string> denyFs;
  std::vector<std::string> allowNet;
  std::vector<std::string> allowNetConnect;
  std::vector<std::string> allowNetListen;
  std::vector<std::string> denyNet;
  std::vector<std::string> allowEnv;
  std::vector<std::string> allowEnvRead;
  std::vector<std::string> allowEnvWrite;
  std::vector<std::string> denyEnv;
  bool allowRun;
  std::vector<std::string> allowRunRules;
  std::vector<std::string> denyRunRules;
  bool noRun;
  bool noFsRead;
  bool noFsWrite;
  bool noNetConnect;
  bool noNetListen;
  bool noEnvRead;
  bool noEnvWrite;
  bool noNative;
  std::vector<std::string> denyNative;
  bool allowNativeAll;
  std::vector<std::string> allowNative;
  bool allowEval;
  bool noEval;
  bool signalAllow;
  bool noSignal;
  bool allowExitHandler;
  bool noExitHandler;
  bool allowTerminal;
  bool noTerminal;
  bool allowGcCollect;
  bool noGcCollect;
  long maxHeapBytes;
  long maxOutputBytes;
  long maxFsBytes;
  long maxCoroutines;
  bool stdoutDiagnostics;
  // Verification runtime options.
  bool verifyMode;
  std::string verifyControl;
  bool ignoreOptionsEnv;
  bool policyLocked;
  // Inherited policy channel: set when AL_INHERITED_OPTIONS carried a
  // locked policy baseline from the run that started this interpreter.
  bool inheritedPolicy;
  // Raw control-option text read from the environment channels, and the
  // canonical text this run publishes to the interpreters it starts.
  std::string inheritedOptions;
  std::string envOptions;
  std::string policyOptions;
  std::string tmpRoot;
  std::string cacheRoot;
  std::string sandboxOs;
  std::string sandboxSummaryJson;
  std::string faultInject;
  std::string watchdogDump;
  std::string watchdogDumpPath;
  std::string permissionBroker;
  std::string expectPolicyDigest;
  int eventFd;
  bool hasVerifySeed;
  unsigned long long verifySeed;
  long long verifyEpochMs;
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

// Publishes the control options of a run under an enforcing capability
// policy to the interpreters it starts (the inherited policy channel that
// the option parsers read back). An empty value clears the channel.
void SetInheritedPolicyOptions(const std::string &options);

#endif  // __CLI_OPTIONS_H__