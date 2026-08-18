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
# to expose the MSVC toolchain bin dir set by build.ps1 (ALANG_ASAN_DLL_DIR).
_asan_dll_dir = os.environ.get("ALANG_ASAN_DLL_DIR")
if _asan_dll_dir and os.name == "nt":
    os.add_dll_directory(_asan_dll_dir)

from apy import jit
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
print("The result is correct. 'apy' module has been installed successfully.")