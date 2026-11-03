# Copyright 2024 ZQH
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

import os

# _py.pyd is ASan-instrumented on Windows and links
# clang_rt.asan_dynamic-x86_64.dll. Python's loader ignores PATH for
# extension-module dependencies, so use the sanctioned os.add_dll_directory()
# to expose the MSVC toolchain bin dir set by build.ps1 (AL_ASAN_DLL_DIR).
_asan_dll_dir = os.environ.get("AL_ASAN_DLL_DIR")
if _asan_dll_dir and os.name == "nt":
    os.add_dll_directory(_asan_dll_dir)

from apy import jit, alg
from _py import DALangPy_
import argparse

_arg_parser = argparse.ArgumentParser()
_arg_parser.add_argument('--dump', '-d', type=bool, default=False, required=False, help="if dump compiler information")
_args = _arg_parser.parse_args()


@jit(dump_compiler=_args.dump)
def run_check(x, y):
    print('hello world.\n')
    z = x * y
    z = z + x - y
    z = z / y
    return z

assert run_check(12, 6) == 13

# Embed-host re-entry canary: compile once in module (graph) mode, then call
# the compiled function repeatedly. Each entry must evaluate against fresh
# argument storage - replaying the previous call's graph build dereferences
# stale parameter storage and crashes the host process.
#
# The tensor graph runtime is opt-in (ENABLE_RUN_TENSOR). A build without it
# refuses graph codes with a clean runtime error instead of running them, so
# the canary accepts exactly that refusal when the runtime is absent.
_alg_src = """def f(n):
  total = 0
  i = 0
  while i < n {
    total = total + i
    i = i + 1
  }
  return total
"""

_alg_host = DALangPy_.get_instance()
_alg_host.compile(_alg_src, True, False)
_alg_disabled_msg = "tensor graph runtime is disabled in this build"
try:
    assert _alg_host((10,)) == 45
    assert _alg_host((3000,)) == 4498500
    assert _alg_host((100,)) == 4950
except RuntimeError as _e:
    assert _alg_disabled_msg in str(_e), str(_e)

# Decorator flow (tensor-graph mode expects tensor args; a zero-arg constant
# body exercises the compile-per-call cycle without the tensor runtime):
@alg
def _alg_decorated():
    return 42

try:
    assert _alg_decorated() == 42
    assert _alg_decorated() == 42
except RuntimeError as _e:
    assert _alg_disabled_msg in str(_e), str(_e)

print("The result is correct. 'apy' module has been installed successfully.")