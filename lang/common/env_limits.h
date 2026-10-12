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

#ifndef __COMMON_ENV_LIMITS_H__
#define __COMMON_ENV_LIMITS_H__

#include "logger.h"

#include <cstdlib>
#include <string_view>

namespace lang {
// Strict numeric env-var limit resolution shared by the parser (nesting
// depth, AL_PARSE_DEPTH) and the VM (function-recursion frame depth,
// AL_RECURSION_LIMIT). The whole value must parse as an integer in
// [1, kMaxEnvLimit]; anything else prints a warning and falls back to the
// default rather than killing the run -- knob-style env vars should tolerate
// typos (unlike a bare std::stoi, which throws on garbage).
constexpr long kMaxEnvLimit = 1000000;

inline long ResolveEnvLimit(const char *envName, long defaultVal) {
  const char *env = std::getenv(envName);
  if (env == nullptr || env[0] == '\0') {
    return defaultVal;
  }
  char *end = nullptr;
  const long value = std::strtol(env, &end, 10);
  if (end == env || *end != '\0' || value < 1 || value > kMaxEnvLimit) {
    LOG_W << "invalid " << envName << " '" << env << "', using default " << defaultVal;
    return defaultVal;
  }
  return value;
}

// Graph-mode dummy runs (AL_GRAPH_DUMMY_RUN=on): BuildGraph executes the
// graph body once in "dummy run" mode to collect tensor shapes without
// invoking the real kernel launchers. Checked on the hot graph-call path,
// hence the one-time-read statics.
inline bool EnableDummyRun() {
  static const char dummyRunEnvName[] = "AL_GRAPH_DUMMY_RUN";
  static const char *dummyRunCStr = std::getenv(dummyRunEnvName);
  static const bool dummyRunGraph = (dummyRunCStr != nullptr) && (std::string_view(dummyRunCStr) == "on");
  return dummyRunGraph;
}
}  // namespace lang

#endif  // __COMMON_ENV_LIMITS_H__
