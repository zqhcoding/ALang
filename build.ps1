param(
    [switch]$D,
    [string]$log = "",
    [switch]$i,
    [switch]$r,
    [string]$L = "ON",
    [switch]$A,
    [switch]$h
)

# PowerShell does not expand combined switches like '-Ai' into '-A -i'.
# Such tokens land in $args as unbound arguments and are silently ignored,
# which would build the wrong configuration (e.g. -Ai -> Release). Fail fast.
if ($args.Count -gt 0) {
    throw "Unrecognized argument(s): $($args -join ' '). PowerShell does not expand combined switches; pass each switch separately (e.g. '-A -i')."
}

# Force English messages from MSBuild/cl.exe (VSLANG=1033). Localized
# (e.g. Chinese) tooling output is GBK/ANSI-encoded; when the bytes are decoded
# as UTF-8 by the console they appear as garbled text (mojibake). English
# output is pure ASCII and unaffected by the decoding path.
$env:VSLANG = "1033"

$VERSION = "v0.1"

function usage {
    Write-Host "Usage:"
    Write-Host "powershell build.ps1 [-D] [-log lexer,parser,compiler,vm,tensor,ops,runtime,py] [-i] [-h] [-L ON|OFF]"
    Write-Host ""
    Write-Host "Options:"
    Write-Host "    -D Debug version (O0 + debug symbols), default Release version (O3)"
    Write-Host "    -log Enable log print for specific modules, separated by comma (e.g. -log parser,compiler)"
    Write-Host "    -i Enable increment building, default off. Reuses the cached CMake"
    Write-Host "       configuration (build type / ASan / generator) from the last full build;"
    Write-Host "       -D/-A/-G options are ignored except for consistency warnings."
    Write-Host "    -r Enable run tensor, default off"
    Write-Host "    -L ON|OFF Enable/disable libhv file logging (libhv.YYYYMMDD.log), default ON"
    Write-Host "    -A Enable AddressSanitizer (ASAN), default off"
    Write-Host "    -h Print usage"
    Write-Host ""
    Write-Host "Note: PowerShell does not expand '-Ai' into '-A -i'; pass switches separately."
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

# Read a cache variable from a CMakeCache.txt file. Returns $null when the
# file or the variable does not exist.
function Get-CMakeCacheValue {
    param([string]$cachePath, [string]$name)
    if (-not (Test-Path $cachePath)) { return $null }
    $pattern = "^" + [regex]::Escape($name) + ":[^=]*=(.*)$"
    $match = Select-String -Path $cachePath -Pattern $pattern | Select-Object -First 1
    if ($match) { return $match.Matches[0].Groups[1].Value }
    return $null
}

# Convert a PE relative virtual address (RVA) to a file offset using the
# section table. Returns -1 when the RVA falls outside every section.
function Convert-RvaToOffset {
    param([byte[]]$bytes, [int]$numSections, [int]$sectOff, [uint32]$rva)
    for ($i = 0; $i -lt $numSections; $i++) {
        $s = $sectOff + ($i * 40)
        if (($s + 40) -gt $bytes.Length) { break }
        $va     = [BitConverter]::ToUInt32($bytes, $s + 12)
        $vsz    = [BitConverter]::ToUInt32($bytes, $s + 8)
        $rawSz  = [BitConverter]::ToUInt32($bytes, $s + 16)
        $rawPtr = [BitConverter]::ToUInt32($bytes, $s + 20)
        $span   = [Math]::Max($vsz, $rawSz)
        if ($rva -ge $va -and $rva -lt ($va + $span)) {
            return $rawPtr + ($rva - $va)
        }
    }
    return -1
}

# Extract the real import DLL names from a PE file by walking its Import
# Directory Table. This is precise: unlike a raw byte scan it does NOT match
# ".dll" substrings inside string literals / resources / error messages, which
# used to cause spurious "unresolvable dependency" build failures.
function Get-PeImports {
    param([string]$path)
    try {
        $bytes = [IO.File]::ReadAllBytes($path)
        if ($bytes.Length -lt 64) { return @() }
        # DOS header: e_lfanew (PE header offset) lives at 0x3C.
        $peOff = [BitConverter]::ToInt32($bytes, 0x3C)
        if ($peOff -lt 0 -or ($peOff + 24 + 2) -gt $bytes.Length) { return @() }
        if ([Text.Encoding]::ASCII.GetString($bytes, $peOff, 4) -ne "PE`0`0") { return @() }
        # COFF header: NumberOfSections at peOff+6, SizeOfOptionalHeader at peOff+20.
        $numSections = [BitConverter]::ToUInt16($bytes, $peOff + 6)
        $optSize     = [BitConverter]::ToUInt16($bytes, $peOff + 20)
        $optOff      = $peOff + 24
        if (($optOff + $optSize) -gt $bytes.Length) { return @() }
        # Optional header magic discriminates PE32 vs PE32+; the data directory
        # table starts at different offsets for the two formats.
        $magic = [BitConverter]::ToUInt16($bytes, $optOff)
        if ($magic -eq 0x10B) { $dataDirOff = $optOff + 96 }      # PE32
        elseif ($magic -eq 0x20B) { $dataDirOff = $optOff + 112 }  # PE32+
        else { return @() }
        # Data directory[1] = Import Table; its VirtualAddress is at +8.
        $importRva = [BitConverter]::ToUInt32($bytes, $dataDirOff + 8)
        if ($importRva -eq 0) { return @() }
        # Section table immediately follows the optional header.
        $sectOff = $optOff + $optSize
        $impOff = Convert-RvaToOffset $bytes $numSections $sectOff $importRva
        if ($impOff -lt 0) { return @() }
        # Walk import descriptors (20 bytes each) until the Name RVA is zero.
        $names = @{}
        for ($d = 0; ; $d++) {
            $descOff = $impOff + ($d * 20)
            if (($descOff + 20) -gt $bytes.Length) { break }
            $nameRva = [BitConverter]::ToUInt32($bytes, $descOff + 12)
            if ($nameRva -eq 0) { break }
            $nameOff = Convert-RvaToOffset $bytes $numSections $sectOff $nameRva
            if ($nameOff -lt 0) { continue }
            # Read the null-terminated ASCII DLL name.
            $name = ""
            $j = $nameOff
            while ($j -lt $bytes.Length -and $bytes[$j] -ne 0) {
                $name += [char]$bytes[$j]
                $j++
            }
            if ($name -ne "") { $names[$name] = $true }
        }
        return @($names.Keys)
    } catch {
        Write-Warning "  Get-PeImports failed for $path : $($_.Exception.Message)"
        return @()
    }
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

# Incremental builds must reuse the CMakeCache.txt left by the last full
# configure. Without this, -i silently falls back to Release defaults and
# desynchronizes the build tree (wrong --config, missing ASan runtime setup,
# wrong generator branch). Mirrors build.sh semantics; on Windows we
# additionally recover the generator because VS is multi-config.
$vsPath = $null
if ($incBuild) {
    $cacheFile = Join-Path $buildDir "CMakeCache.txt"
    if (-not (Test-Path $cacheFile)) {
        throw "Incremental build (-i) requested but no cached configuration exists at:`n  $cacheFile`nRun a full build (without -i) first."
    }
    $cachedBuildType = Get-CMakeCacheValue $cacheFile "CMAKE_BUILD_TYPE"
    $cachedAsan = Get-CMakeCacheValue $cacheFile "ENABLE_ASAN"
    $cachedGenerator = Get-CMakeCacheValue $cacheFile "CMAKE_GENERATOR"

    if ($cachedBuildType) {
        if (($D -or $A) -and ($cachedBuildType -ne $buildType)) {
            Write-Host "WARNING: -D/-A given but incremental build keeps cached build type '$cachedBuildType' (run a full build to switch)."
        }
        $buildType = $cachedBuildType
    }
    if ($cachedAsan -eq "ON") {
        if (-not $A) {
            Write-Host "NOTE: cached configuration has ASan enabled; keeping ASan for this incremental build (full build without -A to disable)."
        }
        $buildType = "Debug"
        $debugFlag = "-DDEBUG=on"
        $asan = "-DENABLE_ASAN=on"
    } elseif ($A) {
        Write-Host "WARNING: -A given but cached configuration was built without ASan; run a full build to enable it."
    }
    if ($cachedGenerator -like "Visual Studio*") {
        $vsPath = Find-VisualStudio
        if ($vsPath) {
            Write-Host "Using Visual Studio generator at: $vsPath (from cache)"
        }
    }
}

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
        $targets = @("al", "lang", "_py", "socket", "http", "re", "math", "array", "fs", "time", "os", "json", "pty", "sys", "debug", "path")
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

            # NOTE: no stale-.alc pre-deletion here. al.exe validates the
            # bytecode cache by source content hash + size + mtime
            # (bytecode_cache.cc) and recompiles automatically on mismatch,
            # so deleting first would only defeat incremental caching.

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
    $modules = @("socket", "http", "re", "math", "array", "fs", "time", "os", "json", "pty", "sys", "debug", "path")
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

    # ==========================================================================
    # Dependency-aware OpenSSL bundling (replaces hardcoded DLL name lists)
    #
    # Strategy:
    #   1. Byte-scan the freshly-built http.dll and hv.dll to extract the actual
    #      DLL names they import (e.g. libcrypto-4-x64.dll, WS2_32.dll, etc.).
    #   2. For each non-self dependency, simulate the Windows DLL search order:
    #        <target>\lib  →  <opensslRoot>\bin  →  <opensslRoot>\lib  →  System32
    #   3. If found only in System32, use Authenticode signature to distinguish
    #      genuine Windows components (Microsoft-signed) from third-party DLLs
    #      that happen to be installed there (unsigned or non-Microsoft cert).
    #   4. If a third-party DLL is found in System32 but NOT in the OpenSSL root,
    #      copy from System32 as a last resort with a warning about provenance.
    #   5. If a dependency is not found anywhere, fail the build immediately.
    # ==========================================================================

    # -- Step 1: Extract import names from the freshly-built DLLs --
    # Prefer the real PE import directory table (precise — no false positives
    # from ".dll" strings in literals/resources).  Fall back to a byte scan
    # only when the PE parse fails (non-standard binaries), since the byte
    # scan is deliberately imprecise.
    $dllNamePattern = '[a-zA-Z0-9_\-.]+\.dll'
    $importNames = @{}
    foreach ($dll in @("$targetDir\lib\http.dll", "$targetDir\lib\hv.dll")) {
        if (-not (Test-Path $dll)) { continue }
        $selfName = [IO.Path]::GetFileName($dll)
        $peImports = Get-PeImports $dll
        if ($peImports.Count -gt 0) {
            foreach ($name in $peImports) {
                if ($name -ine $selfName) { $importNames[$name] = $true }
            }
        } else {
            $bytes = [IO.File]::ReadAllBytes($dll)
            $text  = [Text.Encoding]::ASCII.GetString($bytes)
            [regex]::Matches($text, $dllNamePattern) | ForEach-Object {
                $name = $_.Value
                if ($name -ine $selfName) {
                    $importNames[$name] = $true
                }
            }
        }
    }

    # -- Step 2: Determine OpenSSL root from CMakeCache (single source of truth) --
    # OPENSSL_INCLUDE_DIR is the only reliable path find_package(OpenSSL) writes
    # on all Windows installs (Shining Light, vcpkg, MSYS2, etc.).  Root is two
    # directory levels above include/ (e.g. C:/…/OpenSSL-Win64/include → root).
    $cacheFile = Join-Path $buildDir "CMakeCache.txt"
    $opensslRoot = $null
    if (Test-Path $cacheFile) {
        $match = Select-String -Path $cacheFile -Pattern "^OPENSSL_INCLUDE_DIR:PATH=(.*)$" | Select-Object -First 1
        if ($match) {
            $incDir   = $match.Matches[0].Groups[1].Value
            # OPENSSL_INCLUDE_DIR is <root>/include — one level up is root
            $rootGuess = Split-Path $incDir -Parent
            if ($rootGuess) { $opensslRoot = $rootGuess }
        }
    }

    # -- Step 3: Resolve each dependency and bundle non-OS third-party DLLs --
    $depsCopied = @()
    foreach ($depName in $importNames.Keys) {
        # Skip if already present in the target (e.g. hv.dll copied earlier)
        if (Test-Path "$targetDir\lib\$depName") { continue }

        $resolved = $null
        $source   = ""

        # Search order: target → OpenSSL root → System32
        $searchOrder = @()
        $searchOrder += "$targetDir\lib"
        if ($opensslRoot) {
            $searchOrder += (Join-Path $opensslRoot "bin")
            $searchOrder += (Join-Path $opensslRoot "lib")
        }
        $searchOrder += "$env:SystemRoot\System32"

        foreach ($dir in $searchOrder) {
            $candidate = Join-Path $dir $depName
            if (Test-Path $candidate) {
                $resolved = $candidate
                $source   = $dir
                break
            }
        }

        if (-not $resolved) {
            # api-ms-win-* are Windows API Set forwarders (UCRT) — always
            # available on Windows 10+ but have no physical file in System32,
            # so nothing to resolve or bundle.  Mirrors the audit skip below.
            if ($depName -like "api-ms-win-*") { continue }
            # clang_rt.asan* are the AddressSanitizer runtime DLLs shipped in
            # the MSVC toolchain bin dir. For ASan builds that dir is already
            # prepended to PATH (resolved by the loader), so they must NOT be
            # bundled. Mirrors the audit skip below.
            if ($depName -like "clang_rt.asan*") { continue }
            # Not found anywhere — hard failure: unresolvable dependency
            throw "Dependency '$depName' (imported by http.dll/hv.dll) not found in target, OpenSSL root, or System32"
        }

        # If the only source is System32, check whether it is a genuine
        # Windows component via Authenticode signature.  Third-party DLLs
        # that happen to sit in System32 (e.g. OpenSSL installed by the
        # Shining Light project) are NOT signed by Microsoft and should
        # still be bundled to ensure portability.
        if ($source -eq "$env:SystemRoot\System32") {
            $sig = Get-AuthenticodeSignature $resolved -ErrorAction SilentlyContinue
            $isMicrosoft = ($sig.Status -eq "Valid") -and
                           ($sig.SignerCertificate.Subject -like "*Microsoft*")
            if ($isMicrosoft) {
                # Genuine Windows component — do NOT bundle; it is available
                # on every Windows machine and bundling it risks version skew.
                continue
            }
            # Third-party DLL in System32 — prefer OpenSSL root copy for
            # provenance traceability; fall back to System32 with a warning.
            $rootCopy = $null
            if ($opensslRoot) {
                foreach ($sub in @("bin", "lib")) {
                    $c = Join-Path (Join-Path $opensslRoot $sub) $depName
                    if (Test-Path $c) { $rootCopy = $c; break }
                }
            }
            if ($rootCopy) {
                $resolved = $rootCopy
                $source   = $opensslRoot
            } else {
                Write-Host "  WARNING: Bundling '$depName' from System32 (no copy found in OpenSSL root $opensslRoot)" -ForegroundColor Yellow
            }
        }

        Copy-Item $resolved "$targetDir\lib\$depName"
        $depsCopied += "$depName (from $source)"
    }

    if ($depsCopied.Count -gt 0) {
        Write-Host "  (Bundled non-OS dependencies: $($depsCopied -join ', '))"
    }

    # ==========================================================================
    # Post-collection dependency audit
    #
    # Re-scan every .dll in target/lib to ensure ALL import dependencies are
    # resolvable: either present in target/lib (bundled) or a genuine Windows
    # component (Authenticode-signed by Microsoft).  Any unresolvable or
    # non-Microsoft third-party dependency that is NOT bundled means the build
    # output is not self-contained — fail the build to surface this early.
    # ==========================================================================
    $auditDlls = Get-ChildItem "$targetDir\lib\*.dll" -ErrorAction SilentlyContinue
    foreach ($dllFile in $auditDlls) {
        $dllName = $dllFile.Name
        # Use the precise PE import table; fall back to a byte scan only when
        # the PE parse fails (see Step 1 for why the byte scan is imprecise).
        $peImports = Get-PeImports $dllFile.FullName
        if ($peImports.Count -gt 0) {
            $deps = $peImports | Sort-Object -Unique
        } else {
            $bytes = [IO.File]::ReadAllBytes($dllFile.FullName)
            $text  = [Text.Encoding]::ASCII.GetString($bytes)
            $deps  = [regex]::Matches($text, $dllNamePattern) | ForEach-Object { $_.Value } | Sort-Object -Unique
        }
        foreach ($dep in $deps) {
            # Case-insensitive: the Windows loader matches DLL names without
            # regard to case (hv.dll vs HV.DLL).
            if ($dep -ieq $dllName) { continue }
            # Check target/lib first (bundled)
            if (Test-Path "$targetDir\lib\$dep") { continue }
            # api-ms-win-* are Windows API Set forwarders (UCRT), always available
            # on Windows 10+ but not present as regular files in System32.
            if ($dep -like "api-ms-win-*") { continue }
            # clang_rt.asan* resolve via the MSVC toolchain bin dir on PATH for
            # ASan builds (never bundled), same as api-ms-win-* API sets.
            if ($dep -like "clang_rt.asan*") { continue }
            # Check System32 — must be a signed Windows component
            $sysDll = Join-Path "$env:SystemRoot\System32" $dep
            if (Test-Path $sysDll) {
                $sig = Get-AuthenticodeSignature $sysDll -ErrorAction SilentlyContinue
                $isMicrosoft = ($sig.Status -eq "Valid") -and
                               ($sig.SignerCertificate.Subject -like "*Microsoft*")
                if ($isMicrosoft) { continue }
                # Non-Microsoft DLL in System32 that was NOT bundled → audit fail
                throw "Audit failed: '$dllName' depends on '$dep' which exists in System32 but is not a Windows component (unsigned / non-Microsoft). Bundle it or install it in target/lib."
            }
            # Not found anywhere → audit fail
            throw "Audit failed: '$dllName' depends on '$dep' which could not be resolved in target/lib or System32"
        }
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
