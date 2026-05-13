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

#include "common/common.h"
#include "compiler/compiler.h"
#include "emit/c_emitter.h"
#include "lexer/lexer.h"
#include "options.h"
#include "parser/parser.h"
#include "vm/vm.h"

#include <filesystem>
namespace fs = std::filesystem;

using namespace lang;

/* Command-Line Interface */
int main(int argc, char **argv) {
  struct arguments args = GetOptions(argc, argv);

  LOG_OUT << "args: " << args.args[0] << ", " << args.lex << ", " << args.parse << ", " << args.compile << ", "
          << args.silent << ", " << args.interpret << ", " << args.output;

  // Determine input source: code string or file
  std::string filename;
  lexer::Lexer *lexer = nullptr;
  bool usingCodeString = (args.code_string != nullptr);

  // Auto-detect: if --code not explicitly used, check if args[0] is a file
  if (!usingCodeString) {
    const std::string arg0 = args.args[0];
    // If it ends with .al OR exists as a file, treat as file
    bool isFile = (arg0.size() >= 3 && arg0.substr(arg0.size() - 3) == ".al");
    if (!isFile) {
      try {
        isFile = fs::exists(arg0);
      } catch (...) {
        isFile = false;
      }
    }
    if (!isFile) {
      // Treat as code string
      usingCodeString = true;
      args.code_string = args.args[0];
      filename = "<code-string>";
    }
  }

  if (usingCodeString) {
    // Execute program from code string
    lexer = new lexer::Lexer(args.code_string);
    filename = "<code-string>";
  } else {
    // Handle the source file path.
    const std::string filenameArg = args.args[0];
    const auto path = fs::path(filenameArg);
    try {
      filename = fs::canonical(path).string();
    } catch (fs::filesystem_error &ex) {
      std::cout << "error: wrong path: " << path << std::endl;
      exit(EXIT_FAILURE);
    }
    lexer = new lexer::Lexer(filename);
  }

  if (args.lex && !args.silent) {
    lexer->Dump();
  }

  auto parser = parser::Parser(lexer);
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
      std::string inputFile = usingCodeString ? "code_string" : filename;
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

      // Find runtime library path (relative to executable or cwd)
      std::string runtimePath;
      if (!usingCodeString) {
        runtimePath = filename;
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
      } else {
        // For code string, use current working directory to find runtime
        runtimePath = fs::current_path().string();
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

  delete lexer;
  return 0;
}
