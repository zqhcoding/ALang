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

#define MACRO_HELPER(x) #x
#define MACRO(x) #x "=" MACRO_HELPER(x)
#pragma message(MACRO(__GNUC__))

#include "common/common.h"
#include "compiler/compiler.h"
#include "emit/c_emitter.h"
#include "lexer/lexer.h"
#include "options.h"
#include "parser/parser.h"
#include "vm/vm.h"

#if __has_include(<filesystem>)
#pragma message("Using filesystem library: <filesystem>")
#include <filesystem>
namespace fs = std::filesystem;
#else
#pragma message("No filesystem library found.")
#define NO_FILESYSTEM_LIBRARY
namespace fs {
std::string Canonical(const std::string &path) {
#ifdef _MSC_VER
#pragma message("Not make canonical path.")
  return path;
#else
  char pathBuffer[PATH_MAX + 1] = {0};
  return std::string(realpath(path.c_str(), pathBuffer));
#endif
}
}  // namespace fs
#endif

using namespace lang;

/* Command-Line Interface */
int main(int argc, char **argv) {
  struct arguments args = GetOptions(argc, argv);

  LOG_OUT << "args: " << args.args[0] << ", " << args.lex << ", " << args.parse << ", " << args.compile << ", "
          << args.silent << ", " << args.interpret << ", " << args.output;

  // Handle the source file path.
  const std::string filenameArg = args.args[0];
#ifdef NO_FILESYSTEM_LIBRARY
  std::string filename = fs::Canonical(filenameArg);
#else
  const auto path = fs::path(filenameArg);
  std::string filename;
  try {
    filename = fs::canonical(path).string();
  } catch (fs::filesystem_error &ex) {
    std::cout << "error: wrong path: " << path << std::endl;
    exit(EXIT_FAILURE);
  }
#endif

  auto lexer = lexer::Lexer(filename);
  if (args.lex && !args.silent) {
    lexer.Dump();
  }

  auto parser = parser::Parser(&lexer);
  parser.ParseCode();
  if (args.parse && !args.silent) {
    parser.DumpAst();
  }

  // C emit mode
  if (args.emit_c) {
    auto emitter = emit::CEmitter(&parser);
    emitter.Emit();

    std::string cOutputFile;
    if (args.c_output != nullptr) {
      cOutputFile = args.c_output;
    } else if (args.compile_c) {
      // Generate default output filename from input
      std::string inputFile = filenameArg;
      size_t dotPos = inputFile.rfind('.');
      if (dotPos != std::string::npos) {
        cOutputFile = inputFile.substr(0, dotPos) + ".c";
      } else {
        cOutputFile = inputFile + ".c";
      }
    }

    if (args.c_output != nullptr || args.compile_c) {
      emitter.WriteToFile(cOutputFile);
      std::cout << "C code written to: " << cOutputFile << std::endl;
    } else {
      std::cout << emitter.GetCCode();
    }

    // Compile C code with gcc
    if (args.compile_c) {
      std::string exeFile;
      size_t dotPos = cOutputFile.rfind('.');
      if (dotPos != std::string::npos) {
        exeFile = cOutputFile.substr(0, dotPos);
      } else {
        exeFile = cOutputFile + ".out";
      }

      // Find runtime library path
      std::string runtimePath = filenameArg;
      size_t slashPos = runtimePath.rfind('/');
      if (slashPos != std::string::npos) {
        runtimePath = runtimePath.substr(0, slashPos);
      }
      slashPos = runtimePath.rfind('/');
      if (slashPos != std::string::npos) {
        runtimePath = runtimePath.substr(0, slashPos);
      }
      slashPos = runtimePath.rfind('/');
      if (slashPos != std::string::npos) {
        runtimePath = runtimePath.substr(0, slashPos);
      }
      std::string runtimeHeader = runtimePath + "/lang/c/emit/c_runtime.h";
      std::string runtimeLib = runtimePath + "/build/lang/c/emit/libc_runtime.a";

      std::string gccCmd = "gcc -o " + exeFile + " " + cOutputFile + " -I" + runtimePath + "/lang/c/emit";
      if (fs::exists(runtimeLib)) {
        gccCmd += " " + runtimeLib;
      }

      std::cout << "Compiling: " << gccCmd << std::endl;
      int ret = system(gccCmd.c_str());
      if (ret == 0) {
        std::cout << "Compiled successfully: " << exeFile << std::endl;

        // Run the compiled executable
        if (args.run_c) {
          std::cout << "Running: " << exeFile << std::endl;
          std::cout << "--- Output ---" << std::endl;
          ret = system(exeFile.c_str());
          std::cout << "--- End ---" << std::endl;
        }
      } else {
        std::cerr << "Compilation failed with code: " << ret << std::endl;
        return EXIT_FAILURE;
      }
    }

    return EXIT_SUCCESS;
  }

  auto compiler = compiler::Compiler(&parser);
  compiler.Compile();
  if (args.compile && !args.silent) {
    compiler.Dump();
  }

  if (args.interpret) {
    auto vm = vm::VM(&compiler);
    vm.Run();
  }
  return 0;
}
