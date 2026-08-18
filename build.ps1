param(
    [switch]$D,
    [string]$log = "",
    [switch]$i,
    [switch]$r,
    [string]$L = "ON",
    [switch]$A,
    [switch]$h
)

$VERSION = "v0.1"

function usage {
    Write-Host "Usage:"
    Write-Host "powershell build.ps1 [-D] [-log lexer,parser,compiler,vm,tensor,ops,runtime,py] [-i] [-h] [-L ON|OFF]"
    Write-Host ""
    Write-Host "Options:"
    Write-Host "    -D Debug version (O0 + debug symbols), default Release version (O3)"
    Write-Host "    -log Enable log print of modules, separated by comma (e.g. -log parser,compiler)"
    Write-Host "    -i Enable increment building, default off"
    Write-Host "    -r Enable run tensor, default off"
    Write-Host "    -L ON|OFF Enable/disable libhv file logging (libhv.YYYYMMDD.log), default ON"
    Write-Host "    -A Enable AddressSanitizer (ASAN), default off"
    Write-Host "    -h Print usage"
}

function Get-VsGeneratorArgs {
    param([string]$vsPath)
    $vsInstance = $vsPath
    $devenv = Join-Path $vsPath "Common7\IDE\devenv.exe"
    if (Test-Path $devenv) {
        $vsVersion = (Get-Item $devenv).VersionInfo.ProductVersion
        $vsInstance = "$vsPath,version=$vsVersion"
    }
    return @("-G", "Visual Studio 17 2022", "-A", "x64", "-DCMAKE_GENERATOR_INSTANCE=$vsInstance")
}

function Find-VisualStudio {
    $vsPath = $null
    $vswhere = "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $vsPath = & $vswhere -latest -property installationPath 2>$null
    }
    if (-not $vsPath) {
        $candidates = @(
            "C:\Program Files\Microsoft Visual Studio\2022\Community",
            "C:\Program Files\Microsoft Visual Studio\2022\Professional",
            "C:\Program Files\Microsoft Visual Studio\2022\Enterprise",
            "C:\Program Files\Microsoft Visual Studio\2022\BuildTools",
            "C:\Program Files (x86)\Microsoft Visual Studio\2022\Community",
            "C:\Program Files (x86)\Microsoft Visual Studio\2022\Professional",
            "C:\Program Files (x86)\Microsoft Visual Studio\2022\Enterprise",
            "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
        )
        foreach ($c in $candidates) {
            if (Test-Path (Join-Path $c "VC\Auxiliary\Build\vcvars64.bat")) {
                $vsPath = $c
                break
            }
        }
    }
    return $vsPath
}

# ASan / MSVC builds link against clang_rt.asan_dynamic-x86_64.dll. The DLL is
# produced by the MSVC toolchain and shipped in <MSVC>\bin\Hostx64\x64, which is
# exactly the directory vcvars64.bat prepends to PATH. So instead of copying the
# runtime next to every binary, we prepend that toolchain dir to PATH (like a
# VS Developer PowerShell), letting every child process resolve the DLL at load.
function Find-AsanRuntimeDll {
    $vsPath = Find-VisualStudio
    if (-not $vsPath) { return $null }
    $msvcRoot = Join-Path $vsPath "VC\Tools\MSVC"
    if (-not (Test-Path $msvcRoot)) { return $null }
    Get-ChildItem -Path $msvcRoot -Recurse -Filter "clang_rt.asan_dynamic-x86_64.dll" -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1 -ExpandProperty FullName
}

if ($h) {
    usage
    exit 0
}

# Build configuration
$buildType = "Release"
$debugFlag = ""
$debugLogOut = ""
$runTensor = "-DENABLE_RUN_TENSOR=off"
$asan = ""
$incBuild = $false

if ($D) {
    $buildType = "Debug"
    $debugFlag = "-DDEBUG=on"
}

if ($log -ne "") {
    $modules = $log.Split(',')
    foreach ($m in $modules) {
        $debugLogOut += " -DDEBUG_LOG_OUT_$m=on"
    }
}

if ($r) {
    $runTensor = "-DENABLE_RUN_TENSOR=on"
}

if ($A) {
    $buildType = "Debug"
    $debugFlag = "-DDEBUG=on"
    $asan = "-DENABLE_ASAN=on"
}

$incBuild = $i

$env:ENABLE_LIBHV_LOG = $L

$scriptPath = Split-Path -Parent $MyInvocation.MyCommand.Path
$currentPath = Get-Location
$buildDir = Join-Path $currentPath "build"
$outputDir = Join-Path $currentPath "output"
$stdlibDir = Join-Path $currentPath "stdlib"
$agentDir = Join-Path $currentPath "agent\lama\.al"

$langCmakeArgs = @("-DLANG_VERSION=$VERSION", "-DCMAKE_BUILD_TYPE=$buildType", $debugFlag, $debugLogOut, $runTensor, $asan) | Where-Object { $_ -ne "" }
$pyCmakeArgs = @("-DCMAKE_BUILD_TYPE=$buildType", $debugFlag, $debugLogOut, $runTensor, $asan) | Where-Object { $_ -ne "" }

Write-Host "=== A-Lang Build Script (Windows) ==="
Write-Host "Build type: $buildType"
Write-Host "Build directory: $buildDir"
Write-Host "Output directory: $outputDir"

# Create build directory
if (-not (Test-Path $buildDir)) {
    New-Item -ItemType Directory -Path $buildDir -Force | Out-Null
    Write-Host "Created build directory: $buildDir"
}

# CMake configuration + build
Push-Location $buildDir
try {
    if (-not $incBuild) {
        Remove-Item "$buildDir\*" -Recurse -Force -ErrorAction SilentlyContinue
        Write-Host "Configuring CMake..."

        $cmakeGen = @()
        $vsPath = Find-VisualStudio
        if ($vsPath) {
            $cmakeGen = Get-VsGeneratorArgs $vsPath
            Write-Host "Using Visual Studio generator at: $vsPath"
        }

        cmake $currentPath @cmakeGen @langCmakeArgs @pyCmakeArgs "-DCMAKE_POLICY_VERSION_MINIMUM=3.5"
        if ($LASTEXITCODE -ne 0) {
            throw "CMake configuration failed"
        }
    }

    Write-Host "Building..."
    if ($vsPath) {
        # On MSVC, build each target individually to isolate failures
        # (pcre2 third-party test targets may fail due to /WX)
        $targets = @("al", "lang", "_py", "socket", "http", "re", "math", "array", "fs", "time", "os", "json", "pty", "sys", "debug")
        foreach ($t in $targets) {
            $buildOutput = cmake --build . --config $buildType --target $t 2>&1 | Out-String
            if ($LASTEXITCODE -ne 0) {
                Write-Host "  FAILED: $t"
                Write-Host $buildOutput
                throw "Build failed for target: $t"
            }
        }
        # Verify critical targets
        $alPath = Join-Path $buildDir "lang\$buildType\al.exe"
        if (-not (Test-Path $alPath)) {
            throw "Build failed: al.exe not found"
        }
        Write-Host "Build succeeded (al.exe + modules)"
    } else {
        cmake --build . --config $buildType
        if ($LASTEXITCODE -ne 0) {
            throw "Build failed"
        }
    }
}
finally {
    Pop-Location
}

# For ASan builds, prepend the MSVC toolchain bin dir to PATH so child
# processes (al.exe stdlib compile, smoke tests, module DLL loading) resolve
# clang_rt.asan_dynamic-x86_64.dll the same way vcvars64.bat does. No DLL is
# copied next to the binary. Runs for both fresh and incremental builds.
if ($asan -ne "") {
    $asanRuntimeDll = Find-AsanRuntimeDll
    if (-not $asanRuntimeDll) {
        throw "ASan build enabled but clang_rt.asan_dynamic-x86_64.dll not found. Install the MSVC 'C++ AddressSanitizer' component or build without -A."
    }
    $asanBinDir = Split-Path $asanRuntimeDll -Parent
    if ($env:PATH -notlike "*$asanBinDir*") {
        $env:PATH = "$asanBinDir;$env:PATH"
    }
    Write-Host "  ASan runtime on PATH: $asanBinDir"
}

# Compile stdlib .al modules to .alc
Write-Host "=============================="
Write-Host "Compiling stdlib modules..."
Write-Host "=============================="

if (Test-Path $stdlibDir) {
    $stdlibBuildDir = Join-Path $buildDir "stdlib"
    New-Item -ItemType Directory -Path $stdlibBuildDir -Force | Out-Null

    # Locate alang binary
    $alBin = Join-Path $buildDir "lang\$buildType\al.exe"
    if (-not (Test-Path $alBin)) {
        $alBin = Join-Path $buildDir "lang\al.exe"
    }
    if (-not (Test-Path $alBin)) {
        $alBin = Join-Path $buildDir "lang\Release\al.exe"
    }
    if (-not (Test-Path $alBin)) {
        throw "al.exe not found after build (expected at $alBin); stdlib .alc compilation aborted"
    } else {
        # Gather native .dll modules
        $stdlibNativeDir = Join-Path $buildDir "stdlib_native"
        New-Item -ItemType Directory -Path $stdlibNativeDir -Force | Out-Null

        $moduleDirs = Get-ChildItem "$buildDir\modules\*" -Directory
        foreach ($modDir in $moduleDirs) {
            $dllPaths = @(
                "$modDir\*.dll",
                "$modDir\$buildType\*.dll",
                "$modDir\Release\*.dll"
            )
            foreach ($dllPath in $dllPaths) {
                $dlls = Get-ChildItem $dllPath -ErrorAction SilentlyContinue
                foreach ($dll in $dlls) {
                    Copy-Item $dll.FullName $stdlibNativeDir\
                }
            }
        }

        # Also copy hv.dll (dependency of http module). libhv is built by CMake
        # with RUNTIME_OUTPUT_DIRECTORY=<build>/bin, so the DLL lives at
        # build/bin/<buildType>/hv.dll (Debug/Release), not build/lib.
        $libhvPaths = @(
            "$buildDir\bin\$buildType\hv.dll",
            "$buildDir\bin\Release\hv.dll",
            "$buildDir\lib\$buildType\libhv.dll",
            "$buildDir\lib\libhv.dll",
            "$buildDir\modules\http\libhv-src\lib\libhv.dll"
        )
        $hvDll = $null
        foreach ($path in $libhvPaths) {
            if (Test-Path $path) { $hvDll = $path; break }
        }
        if ($hvDll) {
            Copy-Item $hvDll "$stdlibNativeDir\hv.dll"
        } else {
            throw "hv.dll not found in build tree; http module cannot load"
        }

        # ASan runtime DLL resolves via the MSVC toolchain bin dir on PATH (set
        # above), same as vcvars64.bat; nothing to copy here.

        # Compile each stdlib module
        $alFiles = Get-ChildItem "$stdlibDir\*.al"
        foreach ($alFile in $alFiles) {
            $moduleName = [System.IO.Path]::GetFileNameWithoutExtension($alFile.Name)
            Write-Host "  Compiling stdlib module: $moduleName"

            # Remove any stale .alc so the module is recompiled from source
            Get-ChildItem "$stdlibDir" -Recurse -Filter "${moduleName}.alc" -ErrorAction SilentlyContinue | Remove-Item -Force

            $env:ALANG_PATH = $stdlibNativeDir
            $compileOutput = & $alBin $alFile.FullName 2>&1 | Out-String
            $compileExit = $LASTEXITCODE
            Remove-Item Env:\ALANG_PATH -ErrorAction SilentlyContinue

            if ($compileExit -ne 0) {
                throw "al.exe failed (exit $compileExit) compiling stdlib module '$moduleName':`n$compileOutput"
            }

            # Find generated .alc
            $alcFound = $null
            $alcCandidates = Get-ChildItem "$stdlibDir" -Recurse -Filter "${moduleName}.alc" -ErrorAction SilentlyContinue
            if ($alcCandidates) {
                $alcFound = $alcCandidates[0].FullName
            }
            if (-not $alcFound) {
                $alcCandidates = Get-ChildItem "$buildDir" -Recurse -Filter "${moduleName}.alc" -ErrorAction SilentlyContinue
                if ($alcCandidates) {
                    $alcFound = $alcCandidates[0].FullName
                }
            }

            if ($alcFound) {
                Copy-Item $alcFound "$stdlibBuildDir\${moduleName}.alc"
                Write-Host "  Found .alc: $alcFound"
            } else {
                throw "stdlib module '$moduleName' produced no .alc (compiler ran but emitted no cache):`n$compileOutput"
            }
        }
    }
}

# Collect artifacts
Write-Host "=============================="
Write-Host "Collecting artifacts..."
Write-Host "=============================="

$targetDirs = @($outputDir, $agentDir)
foreach ($targetDir in $targetDirs) {
    Write-Host "Collecting to: $targetDir"

    # Clean
    if (Test-Path $targetDir) {
        Remove-Item "$targetDir\*" -Recurse -Force -ErrorAction SilentlyContinue
    }
    New-Item -ItemType Directory -Path "$targetDir\bin" -Force | Out-Null
    New-Item -ItemType Directory -Path "$targetDir\lib" -Force | Out-Null

    # Copy al binary
    $alExe = Join-Path $buildDir "lang\$buildType\al.exe"
    if (-not (Test-Path $alExe)) {
        $alExe = Join-Path $buildDir "lang\al.exe"
    }
    if (-not (Test-Path $alExe)) {
        $alExe = Join-Path $buildDir "lang\Release\al.exe"
    }
    if (-not (Test-Path $alExe)) {
        throw "al.exe not found after build; artifact collection aborted"
    }
    Copy-Item $alExe "$targetDir\bin\al.exe"
    # Create alang alias (copy or rename)
    Copy-Item "$targetDir\bin\al.exe" "$targetDir\bin\alang.exe"

    # Copy native modules
    $modules = @("socket", "http", "re", "math", "array", "fs", "time", "os", "json", "pty", "sys", "debug")
    foreach ($mod in $modules) {
        # On MSVC: $mod.dll (no lib prefix); On Linux: lib$mod.so
        $candidates = @(
            (Join-Path $buildDir "modules\$mod\$buildType\$mod.dll"),
            (Join-Path $buildDir "modules\$mod\Release\$mod.dll"),
            (Join-Path $buildDir "modules\$mod\$buildType\lib$mod.dll"),
            (Join-Path $buildDir "modules\$mod\Release\lib$mod.dll"),
            (Join-Path $buildDir "modules\$mod\lib$mod.dll")
        )
        $modDll = $null
        foreach ($c in $candidates) {
            if (Test-Path $c) { $modDll = $c; break }
        }
        if (-not $modDll) {
            throw "Required module DLL not found after build: $mod.dll (looked in $buildDir\modules\$mod)"
        }
        Copy-Item $modDll "$targetDir\lib\$([System.IO.Path]::GetFileName($modDll))"
    }

    # Copy libhv.dll (dependency of http module; built at build/bin/<cfg>/hv.dll)
    $libhvCandidates = @(
        "$buildDir\bin\$buildType\hv.dll",
        "$buildDir\bin\Release\hv.dll",
        "$buildDir\lib\Release\libhv.dll",
        "$buildDir\lib\$buildType\libhv.dll",
        "$buildDir\lib\libhv.dll",
        "$buildDir\modules\http\libhv-src\lib\libhv.dll"
    )
    $libhvCopied = $false
    foreach ($path in $libhvCandidates) {
        if (Test-Path $path) {
            Copy-Item $path "$targetDir\lib\hv.dll"
            $libhvCopied = $true
            break
        }
    }
    if (-not $libhvCopied) {
        throw "hv.dll not found in build tree; http module will fail to load at runtime"
    }

    # Copy stdlib .alc
    $stdlibBuildDir = Join-Path $buildDir "stdlib"
    if (Test-Path $stdlibBuildDir) {
        $alcFiles = Get-ChildItem "$stdlibBuildDir\*.alc" -ErrorAction SilentlyContinue
        foreach ($alc in $alcFiles) {
            Copy-Item $alc.FullName "$targetDir\lib\"
        }
    }

    # Verify all required artifacts made it into the target dir
    foreach ($mod in $modules) {
        if (-not (Test-Path "$targetDir\lib\$mod.dll")) {
            throw "Artifact missing after collection: $targetDir\lib\$mod.dll"
        }
    }
    if (-not (Test-Path "$targetDir\lib\hv.dll")) {
        throw "Artifact missing after collection: $targetDir\lib\hv.dll"
    }

    # Copy spec
    $specFile = Join-Path $currentPath "A_LANG_SPECIFICATION.md"
    if (Test-Path $specFile) {
        Copy-Item $specFile "$targetDir\A_LANG_SPECIFICATION_${VERSION}.md"
    }

    Write-Host "  $targetDir\bin\al.exe"
    Write-Host "  $targetDir\bin\alang.exe"
}

if ($libhvCopied) {
    Write-Host "  (libhv.dll included)"
} else {
    throw "hv.dll not found in build tree; http module will fail to load at runtime"
}

Write-Host "=============================="

# Run essential tests
Write-Host "=============================="
Write-Host "Run al execution test cases:"

$testAlBin = Join-Path $outputDir "bin\al.exe"
if (-not (Test-Path $testAlBin)) {
    throw "Test binary not found: $testAlBin"
}
$sampleDir = Join-Path $currentPath "lang\sample"
$fib = Join-Path $sampleDir "fibonacci_20.al"
if (Test-Path $fib) {
    Write-Host "# 1/2: $fib"
    & $testAlBin $fib
    if ($LASTEXITCODE -ne 0) {
        throw "Smoke test failed (exit $LASTEXITCODE): $fib"
    }
}
$llm = Join-Path $sampleDir "llm_sample.al"
if (Test-Path $llm) {
    Write-Host "# 2/2: $llm"
    & $testAlBin $llm
    if ($LASTEXITCODE -ne 0) {
        throw "Smoke test failed (exit $LASTEXITCODE): $llm"
    }
}

Write-Host "=============================="
Write-Host "Run py test case:"
Write-Host "python check_api.py"
Write-Host "=============================="
$pyPath = "$buildDir\py\$buildType;$currentPath\py\python"
if (-not (Test-Path "$buildDir\py\$buildType")) {
    $pyPath = "$buildDir\py;$currentPath\py\python"
}
$env:PYTHONPATH = $pyPath
Write-Host "PYTHONPATH=$pyPath"
$checkApi = Join-Path $currentPath "py\python\check_api.py"
if (Test-Path $checkApi) {
    # _py.pyd is ASan-instrumented and links clang_rt.asan_dynamic-x86_64.dll.
    # Python's DLL loader ignores PATH for extension-module dependencies, so we
    # expose the MSVC toolchain bin dir through the sanctioned
    # os.add_dll_directory() API (check_api.py reads this env var) instead of
    # copying the runtime next to the .pyd.
    if ($asan -ne "" -and $asanRuntimeDll) {
        $env:ALANG_ASAN_DLL_DIR = Split-Path $asanRuntimeDll -Parent
    }
    python $checkApi
    if ($LASTEXITCODE -ne 0) {
        throw "Python API smoke test failed (exit $LASTEXITCODE)"
    }
}

Write-Host "=============================="
Write-Host "Build complete."
