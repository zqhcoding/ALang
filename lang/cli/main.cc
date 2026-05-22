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
#include "compiler/cache/bytecode_cache.h"
#include "emit/c_emitter.h"
#include "lexer/lexer.h"
#include "options.h"
#include "parser/parser.h"
#include "vm/vm.h"

#include <chrono>
#include <filesystem>
namespace fs = std::filesystem;

using namespace lang;

// Helper to convert duration to milliseconds
template<typename Duration>
double ToMs(const Duration& d) {
  return std::chrono::duration<double, std::milli>(d).count();
}

/* Command-Line Interface */
int main(int argc, char **argv) {
  struct arguments args = GetOptions(argc, argv);

  LOG_OUT << "args: " << args.args[0] << ", " << args.lex << ", " << args.parse << ", " << args.compile << ", "
          << args.silent << ", " << args.interpret << ", " << args.output;

  // Determine input source: code string or file
  std::string filename;
  lexer::Lexer *lexer = nullptr;
  bool usingCodeString = (args.code_string != nullptr);

  // Timing instrumentation
  auto t_start = std::chrono::high_resolution_clock::now();
  auto t_lexer_start = t_start;
  auto t_lexer_end = t_start;
  auto t_parser_start = t_start;
  auto t_parser_end = t_start;
  auto t_compiler_start = t_start;
  auto t_compiler_end = t_start;
  auto t_vm_start = t_start;
  auto t_vm_end = t_start;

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
    t_lexer_start = std::chrono::high_resolution_clock::now();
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
    t_lexer_start = std::chrono::high_resolution_clock::now();
    lexer = new lexer::Lexer(filename);
  }

  if (args.lex && !args.silent) {
    lexer->Dump();
  }

  t_lexer_end = std::chrono::high_resolution_clock::now();
  t_parser_start = t_lexer_end;
  auto parser = parser::Parser(lexer);
  parser.ParseCode();
  t_parser_end = std::chrono::high_resolution_clock::now();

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

  // Main program bytecode caching (skip for code strings)
  std::vector<compiler::Code> cachedCodes;
  compiler::CachedHeader cachedHeader;
  bool useMainCache = false;
  compiler::BytecodeCache mainCache;
  compiler::Compiler *compiler = nullptr;

  if (!usingCodeString && args.bytecode_cache) {
    // Use filename as "module name" for main program
    std::string mainModuleName = filename;
    size_t lastSlash = mainModuleName.find_last_of('/');
    if (lastSlash != std::string::npos) {
      mainModuleName = mainModuleName.substr(lastSlash + 1);
    }
    size_t lastDot = mainModuleName.find_last_of('.');
    if (lastDot != std::string::npos) {
      mainModuleName = mainModuleName.substr(0, lastDot);
    }

    std::string cachePath = mainCache.GetCachePath(mainModuleName, filename);
    if (mainCache.IsValid(cachePath, filename)) {
      if (mainCache.Load(cachePath, cachedCodes, cachedHeader)) {
        useMainCache = true;
        LOG_OUT << "Loaded main program from cache: " << cachePath;
      }
    }
  }

  if (useMainCache) {
    // Use cached codes directly, skip compilation
    t_compiler_end = t_parser_end;

    // Dump cached bytecode if requested
    if (args.compile && !args.silent) {
      compiler::BytecodeCache::Dump(cachedCodes);
    }
  } else {
    t_compiler_start = t_parser_end;
    // Set bytecode cache enabled/disabled from CLI option
    compiler::Compiler::SetBytecodeCacheEnabled(args.bytecode_cache);
    compiler = new compiler::Compiler(&parser);
    compiler->Compile();
    t_compiler_end = std::chrono::high_resolution_clock::now();

    if (args.compile && !args.silent) {
      compiler->Dump();
    }

    // Save main program to cache
    if (!usingCodeString && args.bytecode_cache && compiler != nullptr) {
      std::string mainModuleName = filename;
      size_t lastSlash = mainModuleName.find_last_of('/');
      if (lastSlash != std::string::npos) {
        mainModuleName = mainModuleName.substr(lastSlash + 1);
      }
      size_t lastDot = mainModuleName.find_last_of('.');
      if (lastDot != std::string::npos) {
        mainModuleName = mainModuleName.substr(0, lastDot);
      }

      std::string cachePath = mainCache.GetCachePath(mainModuleName, filename);
      mainCache.Save(cachePath, compiler->codes(), mainModuleName, filename);
      LOG_OUT << "Saved main program to cache: " << cachePath;
    }
  }

  if (args.interpret) {
    t_vm_start = t_compiler_end;
    auto t_vm_construct_start = t_vm_start;

    // Use cachedCodes or compiler codes
    const std::vector<compiler::Code> &codesToRun = useMainCache ? cachedCodes : compiler->codes();

    // Pass correct filename to VM
    std::string vmFilename = useMainCache ? cachedHeader.sourcePath : filename;
    auto vm = vm::VM(codesToRun, vmFilename);
    auto t_vm_construct_end = std::chrono::high_resolution_clock::now();
    vm.Run();
    auto t_vm_run_end = std::chrono::high_resolution_clock::now();
    t_vm_end = t_vm_run_end;

    // Print detailed timing if requested
    if (args.timing) {
      auto t_end = t_vm_end;
      double lexer_ms = ToMs(t_lexer_end - t_lexer_start);
      double parser_ms = ToMs(t_parser_end - t_parser_start);
      double compiler_ms = useMainCache ? 0.0 : ToMs(t_compiler_end - t_compiler_start);
      double cache_load_ms = useMainCache ? ToMs(t_compiler_end - t_parser_end) : 0.0;
      double vm_construct_ms = ToMs(t_vm_construct_end - t_vm_construct_start);
      double vm_run_ms = ToMs(t_vm_run_end - t_vm_construct_end);
      double vm_total_ms = ToMs(t_vm_end - t_vm_start);
      double total_ms = ToMs(t_end - t_start);
      double startup_ms = ToMs(t_lexer_start - t_start);

      std::cout << "\n=== Phase Timing Report ===\n";
      std::cout << "Startup (before lexer): " << startup_ms << " ms (" << (startup_ms / total_ms * 100) << "%)\n";
      std::cout << "Lexer:    " << lexer_ms << " ms (" << (lexer_ms / total_ms * 100) << "%)\n";
      std::cout << "Parser:   " << parser_ms << " ms (" << (parser_ms / total_ms * 100) << "%)\n";
      if (useMainCache) {
        std::cout << "Cache Load:  " << cache_load_ms << " ms (" << (cache_load_ms / total_ms * 100) << "%)\n";
      } else {
        std::cout << "Compiler: " << compiler_ms << " ms (" << (compiler_ms / total_ms * 100) << "%)\n";
      }
      std::cout << "VM Construct: " << vm_construct_ms << " ms (" << (vm_construct_ms / total_ms * 100) << "%)\n";
      std::cout << "VM Run:       " << vm_run_ms << " ms (" << (vm_run_ms / total_ms * 100) << "%)\n";
      std::cout << "VM Total:     " << vm_total_ms << " ms (" << (vm_total_ms / total_ms * 100) << "%)\n";
      std::cout << "Total:    " << total_ms << " ms\n";
      std::cout << "===========================\n";
    }
  } else if (args.timing) {
    // Print timing for non-interpret mode
    auto t_end = t_compiler_end;
    double lexer_ms = ToMs(t_lexer_end - t_lexer_start);
    double parser_ms = ToMs(t_parser_end - t_parser_start);
    double compiler_ms = useMainCache ? 0.0 : ToMs(t_compiler_end - t_compiler_start);
    double cache_load_ms = useMainCache ? ToMs(t_compiler_end - t_parser_end) : 0.0;
    double total_ms = ToMs(t_end - t_start);
    double startup_ms = ToMs(t_lexer_start - t_start);

    std::cout << "\n=== Phase Timing Report ===\n";
    std::cout << "Startup (before lexer): " << startup_ms << " ms (" << (startup_ms / total_ms * 100) << "%)\n";
    std::cout << "Lexer:    " << lexer_ms << " ms (" << (lexer_ms / total_ms * 100) << "%)\n";
    std::cout << "Parser:   " << parser_ms << " ms (" << (parser_ms / total_ms * 100) << "%)\n";
    if (useMainCache) {
      std::cout << "Cache Load:  " << cache_load_ms << " ms (" << (cache_load_ms / total_ms * 100) << "%)\n";
    } else {
      std::cout << "Compiler: " << compiler_ms << " ms (" << (compiler_ms / total_ms * 100) << "%)\n";
    }
    std::cout << "Total:    " << total_ms << " ms\n";
    std::cout << "===========================\n";
  }

  delete lexer;
  if (compiler != nullptr) {
    delete compiler;
  }
  return 0;
}