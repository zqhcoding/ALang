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
#include "parser/module_loader.h"
#include "vm/vm.h"

#include <chrono>
#include <filesystem>
namespace fs = std::filesystem;

using namespace lang;

// Helper to convert duration to milliseconds
template <typename Duration>
double ToMs(const Duration &d) {
  return std::chrono::duration<double, std::milli>(d).count();
}

/* Command-Line Interface */
int main(int argc, char **argv) {
  struct arguments args = GetOptions(argc, argv);

  LOG_OUT << "args: " << args.args[0] << ", " << args.lex << ", " << args.parse << ", " << args.compile << ", "
          << args.silent << ", " << args.interpret << ", " << args.output;

  // Determine input source: code string or file
  std::string filename;
  bool usingCodeString = (args.codeString != nullptr);
  if (usingCodeString) {
    filename = "<code-string>";
    StoreSource(filename, args.codeString);
  }

  // Timing instrumentation
  auto tStart = std::chrono::high_resolution_clock::now();
  auto tLexerStart = tStart;
  auto tLexerEnd = tStart;
  auto tParserStart = tStart;
  auto tParserEnd = tStart;
  auto tCompilerStart = tStart;
  auto tCompilerEnd = tStart;
  auto tVmStart = tStart;
  auto tVmEnd = tStart;
  auto tCacheStart = tStart;
  auto tCacheEnd = tStart;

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
      args.codeString = args.args[0];
      filename = "<code-string>";
    }
  }

  // Resolve filename for file input
  if (!usingCodeString) {
    const std::string filenameArg = args.args[0];
    const auto path = fs::path(filenameArg);
    try {
      filename = fs::canonical(path).string();
    } catch (fs::filesystem_error &ex) {
      std::cout << "error: wrong path: " << path << std::endl;
      exit(EXIT_FAILURE);
    }
  }

  // Extract module name from filename (for cache)
  std::string mainModuleName;
  if (!usingCodeString) {
    mainModuleName = filename;
    size_t lastSlash = mainModuleName.find_last_of('/');
    if (lastSlash != std::string::npos) {
      mainModuleName = mainModuleName.substr(lastSlash + 1);
    }
    size_t lastDot = mainModuleName.find_last_of('.');
    if (lastDot != std::string::npos) {
      mainModuleName = mainModuleName.substr(0, lastDot);
    }
  }

  // Bytecode caching variables
  std::vector<compiler::Code> cachedCodes;
  compiler::CachedHeader cachedHeader;
  bool useMainCache = false;
  compiler::BytecodeCache mainCache;
  std::string cachePath;

  if (!usingCodeString && args.bytecodeCache && args.interpret) {
    // Check cache BEFORE running lexer/parser/compiler
    cachePath = mainCache.GetCachePath(mainModuleName, filename);
    if (mainCache.IsValid(cachePath, filename)) {
      tCacheStart = std::chrono::high_resolution_clock::now();
      if (mainCache.Load(cachePath, cachedCodes, cachedHeader)) {
        useMainCache = true;
        tCacheEnd = std::chrono::high_resolution_clock::now();
        LOG_OUT << "Loaded main program from cache: " << cachePath;
      }
    }
  }

  lexer::Lexer *lexer = nullptr;
  parser::Parser *parser = nullptr;
  compiler::Compiler *compiler = nullptr;

  // Compile phases (skip if using cache)
  if (!useMainCache) {
    // Lexer phase
    tLexerStart = std::chrono::high_resolution_clock::now();
    if (usingCodeString) {
      lexer = new lexer::Lexer(args.codeString);
    } else {
      lexer = new lexer::Lexer(filename);
    }

    if (args.lex && !args.silent) {
      lexer->Dump();
    }
    tLexerEnd = std::chrono::high_resolution_clock::now();

    // Parser phase
    tParserStart = tLexerEnd;
    parser = new parser::Parser(lexer);
    parser->ParseCode();
    tParserEnd = std::chrono::high_resolution_clock::now();

    if (args.parse && !args.silent) {
      parser->DumpAst();
    }

    // C emit mode (requires parser, so check after parsing)
    if (args.emitC) {
      auto emitter = emit::CEmitter(parser);
      emitter.Emit();

      std::string cOutputFile;
      if (args.cOutput != nullptr) {
        cOutputFile = args.cOutput;
      } else if (args.compileC) {
        // Generate default output filename from input
        std::string inputFile = usingCodeString ? "code_string" : filename;
        size_t dotPos = inputFile.rfind('.');
        if (dotPos != std::string::npos) {
          cOutputFile = inputFile.substr(0, dotPos) + ".c";
        } else {
          cOutputFile = inputFile + ".c";
        }
      }

      if (args.cOutput != nullptr || args.compileC) {
        emitter.WriteToFile(cOutputFile);
        std::cout << "C code written to: " << cOutputFile << std::endl;
      } else {
        std::cout << emitter.GetCCode();
      }

      // Compile C code with gcc
      if (args.compileC) {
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
          if (args.runC) {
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

      // Clean up and exit for C emit mode
      delete lexer;
      delete parser;
      return EXIT_SUCCESS;
    }

    // Compiler phase
    tCompilerStart = tParserEnd;
    compiler::Compiler::SetBytecodeCacheEnabled(args.bytecodeCache);
    compiler = new compiler::Compiler(parser);
    compiler->Compile();
    tCompilerEnd = std::chrono::high_resolution_clock::now();

    if (args.compile && !args.silent) {
      compiler->Dump();
    }

    // Save to cache (if not using cache, create new cache)
    if (!usingCodeString && args.bytecodeCache && compiler != nullptr) {
      std::string saveCachePath = mainCache.GetCachePath(mainModuleName, filename);
      mainCache.Save(saveCachePath, compiler->codes(), mainModuleName, filename);
      LOG_OUT << "Saved main program to cache: " << saveCachePath;
    }
  } else {
    // Using cache - dump cached bytecode if requested
    if (args.compile && !args.silent) {
      compiler::BytecodeCache::Dump(cachedCodes, cachedHeader.moduleName);

      // Dump transitive module caches via BFS walk using dependency list
      std::unordered_set<std::string> dumpedModules;
      dumpedModules.insert(cachedHeader.moduleName);
      std::vector<std::string> dumpQueue = cachedHeader.dependencies;

      parser::ModuleLoader moduleLoader;
      while (!dumpQueue.empty()) {
        std::string modName = dumpQueue.back();
        dumpQueue.pop_back();
        if (dumpedModules.count(modName)) {
          continue;
        }
        dumpedModules.insert(modName);

        compiler::BytecodeCache modCache;
        std::vector<compiler::Code> modCodes;
        compiler::CachedHeader modHeader;
        // Find the .al source file to derive the .alc cache path
        auto modAlPath = moduleLoader.FindAlModuleFile(modName, cachedHeader.sourcePath);
        if (modAlPath.empty()) {
          continue;
        }
        std::string modCachePath = modCache.GetCachePath(modName, modAlPath);
        if (modCache.IsValid(modCachePath, modAlPath) && modCache.Load(modCachePath, modCodes, modHeader)) {
          compiler::BytecodeCache::Dump(modCodes, modName);
          // Add this module's dependencies to the queue
          for (const auto &dep : modHeader.dependencies) {
            if (!dumpedModules.count(dep)) {
              dumpQueue.push_back(dep);
            }
          }
        }
      }
    }
  }

  // VM execution
  if (args.interpret) {
    tVmStart = tCompilerEnd;
    auto tVmConstructStart = tVmStart;

    // Use cachedCodes or compiler codes
    const std::vector<compiler::Code> &codesToRun = useMainCache ? cachedCodes : compiler->codes();

    // Pass correct filename to VM
    std::string vmFilename = useMainCache ? cachedHeader.sourcePath : filename;
    auto vm = vm::VM(codesToRun, vmFilename);
    if (!useMainCache && compiler != nullptr) {
      vm.PreLoadModules(compiler->moduleCodesMap());
    }
    auto tVmConstructEnd = std::chrono::high_resolution_clock::now();
    vm.Run();
    auto tVmRunEnd = std::chrono::high_resolution_clock::now();
    tVmEnd = tVmRunEnd;

    // Print detailed timing if requested
    if (args.timing) {
      auto tEnd = tVmEnd;
      double lexerMs = useMainCache ? 0.0 : ToMs(tLexerEnd - tLexerStart);
      double parserMs = useMainCache ? 0.0 : ToMs(tParserEnd - tParserStart);
      double compilerMs = useMainCache ? 0.0 : ToMs(tCompilerEnd - tCompilerStart);
      double cacheLoadMs = useMainCache ? ToMs(tCacheEnd - tCacheStart) : 0.0;
      double vmConstructMs = ToMs(tVmConstructEnd - tVmConstructStart);
      double vmRunMs = ToMs(tVmRunEnd - tVmConstructEnd);
      double vmTotalMs = ToMs(tVmEnd - tVmStart);
      double totalMs = ToMs(tEnd - tStart);
      double startupMs = ToMs(tLexerStart - tStart);

      std::cout << "\n=== Phase Timing Report ===\n";
      std::cout << "Startup (before lexer): " << startupMs << " ms (" << (startupMs / totalMs * 100) << "%)\n";
      if (useMainCache) {
        std::cout << "Cache Load:  " << cacheLoadMs << " ms (" << (cacheLoadMs / totalMs * 100) << "%)\n";
      } else {
        std::cout << "Lexer:    " << lexerMs << " ms (" << (lexerMs / totalMs * 100) << "%)\n";
        std::cout << "Parser:   " << parserMs << " ms (" << (parserMs / totalMs * 100) << "%)\n";
        std::cout << "Compiler: " << compilerMs << " ms (" << (compilerMs / totalMs * 100) << "%)\n";
      }
      std::cout << "VM Construct: " << vmConstructMs << " ms (" << (vmConstructMs / totalMs * 100) << "%)\n";
      std::cout << "VM Run:       " << vmRunMs << " ms (" << (vmRunMs / totalMs * 100) << "%)\n";
      std::cout << "VM Total:     " << vmTotalMs << " ms (" << (vmTotalMs / totalMs * 100) << "%)\n";
      std::cout << "Total:    " << totalMs << " ms\n";
      std::cout << "===========================\n";
    }
  } else if (args.timing) {
    // Print timing for non-interpret mode
    auto tEnd = tCompilerEnd;
    double lexerMs = useMainCache ? 0.0 : ToMs(tLexerEnd - tLexerStart);
    double parserMs = useMainCache ? 0.0 : ToMs(tParserEnd - tParserStart);
    double compilerMs = useMainCache ? 0.0 : ToMs(tCompilerEnd - tCompilerStart);
    double cacheLoadMs = useMainCache ? ToMs(tCacheEnd - tCacheStart) : 0.0;
    double totalMs = ToMs(tEnd - tStart);
    double startupMs = ToMs(tLexerStart - tStart);

    std::cout << "\n=== Phase Timing Report ===\n";
    std::cout << "Startup (before lexer): " << startupMs << " ms (" << (startupMs / totalMs * 100) << "%)\n";
    if (useMainCache) {
      std::cout << "Cache Load:  " << cacheLoadMs << " ms (" << (cacheLoadMs / totalMs * 100) << "%)\n";
    } else {
      std::cout << "Lexer:    " << lexerMs << " ms (" << (lexerMs / totalMs * 100) << "%)\n";
      std::cout << "Parser:   " << parserMs << " ms (" << (parserMs / totalMs * 100) << "%)\n";
      std::cout << "Compiler: " << compilerMs << " ms (" << (compilerMs / totalMs * 100) << "%)\n";
    }
    std::cout << "Total:    " << totalMs << " ms\n";
    std::cout << "===========================\n";
  }

  // Clean up
  if (lexer != nullptr) {
    delete lexer;
  }
  if (parser != nullptr) {
    delete parser;
  }
  if (compiler != nullptr) {
    delete compiler;
  }
  return 0;
}