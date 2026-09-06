# probe_stdin.ps1
# Diagnostic probe + mode switch for the ALang VM stdin console-branch decision.
#
# The VM's stdin handling takes different code paths depending on the type of
# the standard-input handle (fd 0):
#   * Real console (conhost) with ENABLE_VIRTUAL_TERMINAL_INPUT set
#       -> "VT-ReadFile branch"  (lang/c/vm/vm.cc:571-590)
#          StdinReadyCallback may issue a blocking ReadFile on the console
#          handle when WaitForSingleObject signals on a non-character record
#          (key-up / focus / window / mouse). This is the hang-prone path.
#   * Pipe (redirected or ConPTY pseudo-console)
#       -> "pipe branch"         (lang/c/vm/vm.cc pipe path; event_loop.cc:799-801)
#          Drains records safely and never calls ReadFile on a console.
#
# [Console]::IsInputRedirected is only a .NET approximation and can disagree
# with the VM's real check (GetConsoleMode on the stdin handle). This probe
# calls GetConsoleMode/SetConsoleMode directly on the stdin handle.
#
# Every console input-mode flag can be toggled ON/OFF with a named parameter,
# e.g. to disable the hang-prone non-character record sources (mouse/window):
#   powershell -ExecutionPolicy Bypass -File scripts\probe_stdin.ps1 -MouseInput off -AutoPosition off
# Reverse direction works the same way (-MouseInput on).
# Run this from the SAME terminal you use to launch the FreeLoop REPL
# (agent/freeloop: al repl.al, or the packed freeloop.exe).

[CmdletBinding()]
param(
    [string]$ProcessedInput,
    [string]$LineInput,
    [string]$EchoInput,
    [string]$WindowInput,
    [string]$MouseInput,
    [string]$InsertMode,
    [string]$QuickEditMode,
    [string]$ExtendedFlags,
    [string]$AutoPosition,
    [string]$VirtualTerminalInput
)

$ErrorActionPreference = 'Stop'

# Each opt-in flag takes on/off. Empty (not supplied) means "no change".
# ValidateSet is intentionally NOT used: PowerShell 5.1 validates an unsupplied
# [ValidateSet] string param (default "") against the set and fails binding.
$VALID_OPTS = @('on', 'off')
$OptNames = @('ProcessedInput', 'LineInput', 'EchoInput', 'WindowInput', 'MouseInput',
              'InsertMode', 'QuickEditMode', 'ExtendedFlags', 'AutoPosition', 'VirtualTerminalInput')
foreach ($n in $OptNames) {
    $v = Get-Variable -Name $n -ValueOnly
    if (-not [System.String]::IsNullOrEmpty($v)) {
        if ($VALID_OPTS -notcontains $v) {
            throw "Parameter -$n accepts only 'on' or 'off' (got '$v')."
        }
    }
}

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class StdinProbeWin32 {
    [DllImport("kernel32.dll")] public static extern IntPtr GetStdHandle(int n);
    [DllImport("kernel32.dll", SetLastError = true)] public static extern bool GetConsoleMode(IntPtr h, out uint m);
    [DllImport("kernel32.dll", SetLastError = true)] public static extern bool SetConsoleMode(IntPtr h, uint m);
    [DllImport("kernel32.dll", SetLastError = true)] public static extern uint GetFileType(IntPtr h);
    [DllImport("kernel32.dll")] public static extern uint GetConsoleCP();
    [DllImport("kernel32.dll")] public static extern uint GetConsoleOutputCP();
}
"@

# Windows constants
$STD_INPUT_HANDLE = -10
$FILE_TYPE_CHAR = 0x0002
$FILE_TYPE_PIPE = 0x0003

# Console input-mode flags
$ENABLE_PROCESSED_INPUT     = 0x0001
$ENABLE_LINE_INPUT          = 0x0002
$ENABLE_ECHO_INPUT          = 0x0004
$ENABLE_WINDOW_INPUT        = 0x0008
$ENABLE_MOUSE_INPUT         = 0x0010
$ENABLE_INSERT_MODE         = 0x0020
$ENABLE_QUICK_EDIT_MODE     = 0x0040
$ENABLE_EXTENDED_FLAGS      = 0x0080
$ENABLE_AUTO_POSITION       = 0x0100
$ENABLE_VIRTUAL_TERMINAL_INPUT = 0x0200

# name -> (bitmask, param value), in fixed display order
$Flags = @(
    @{ Label = 'PROCESSED_INPUT';              Mask = $ENABLE_PROCESSED_INPUT;              Value = $ProcessedInput },
    @{ Label = 'LINE_INPUT';                   Mask = $ENABLE_LINE_INPUT;                   Value = $LineInput },
    @{ Label = 'ECHO_INPUT';                   Mask = $ENABLE_ECHO_INPUT;                   Value = $EchoInput },
    @{ Label = 'WINDOW_INPUT';                 Mask = $ENABLE_WINDOW_INPUT;                 Value = $WindowInput },
    @{ Label = 'MOUSE_INPUT';                  Mask = $ENABLE_MOUSE_INPUT;                  Value = $MouseInput },
    @{ Label = 'INSERT_MODE';                  Mask = $ENABLE_INSERT_MODE;                  Value = $InsertMode },
    @{ Label = 'QUICK_EDIT_MODE';              Mask = $ENABLE_QUICK_EDIT_MODE;              Value = $QuickEditMode },
    @{ Label = 'EXTENDED_FLAGS';               Mask = $ENABLE_EXTENDED_FLAGS;               Value = $ExtendedFlags },
    @{ Label = 'AUTO_POSITION';                Mask = $ENABLE_AUTO_POSITION;                Value = $AutoPosition },
    @{ Label = 'VIRTUAL_TERMINAL_INPUT (VT)';  Mask = $ENABLE_VIRTUAL_TERMINAL_INPUT;       Value = $VirtualTerminalInput }
)

$h = [StdinProbeWin32]::GetStdHandle($STD_INPUT_HANDLE)
$mode = [uint32]0
$probeOk = [StdinProbeWin32]::GetConsoleMode($h, [ref]$mode)
$fileType = [StdinProbeWin32]::GetFileType($h)
$lastErr = [System.Runtime.InteropServices.Marshal]::GetLastWin32Error()

# ---------------- Apply requested flag changes ----------------
$anyRequested = @($Flags | Where-Object { -not [System.String]::IsNullOrEmpty($_.Value) }).Count -gt 0
if ($anyRequested -and $probeOk) {
    Write-Host "Applying requested console input-mode changes ..."
    $newMode = $mode
    foreach ($f in $Flags) {
        if ([System.String]::IsNullOrEmpty($f.Value)) {
            continue
        }
        $want = (($f.Value -eq 'on'))
        $had = (($newMode -band $f.Mask) -ne 0)
        if ($want -and (-not $had)) { $newMode = $newMode -bor $f.Mask }
        if ((-not $want) -and $had)  { $newMode = $newMode -band (-bnot $f.Mask) }
        $applied = [StdinProbeWin32]::SetConsoleMode($h, $newMode)
        if (-not $applied) {
            Write-Warning ("SetConsoleMode({0}) failed: {1}" -f $f.Label, ([System.Runtime.InteropServices.Marshal]::GetLastWin32Error()))
        }
    }
    # Re-read the authoritative state after applying
    $mode = [uint32]0
    $probeOk = [StdinProbeWin32]::GetConsoleMode($h, [ref]$mode)
    Write-Host "Requested changes applied; re-read state below.$([Environment]::NewLine)"
} elseif ($anyRequested -and (-not $probeOk)) {
    Write-Warning "Cannot apply mode changes: stdin is not a console handle (GetConsoleMode failed)."
}

Write-Host ""
Write-Host "============================================================"
Write-Host " ALang VM stdin console-branch probe"
Write-Host "============================================================"
Write-Host ""

Write-Host " --- Standard-input handle (fd 0) ---"
"Handle           0x{0:X}" -f ([int64]$h.Handle)
"GetConsoleMode   $probeOk (lastError=$lastErr)"
"GetFileType      0x{0:X}  (2=CHAR/console, 3=PIPE)" -f $fileType
Write-Host ""
Write-Host " --- Console input mode flags ---"
if ($probeOk) {
    foreach ($f in $Flags) {
        $on = (($mode -band $f.Mask) -ne 0)
        "{0,-28} {1}" -f $f.Label, $(if ($on) { 'ON' } else { 'OFF' })
    }
} else {
    " (not a console handle: mode unavailable)"
}
Write-Host ""
"Input codepage     {0}" -f [StdinProbeWin32]::GetConsoleCP()
"Output codepage    {0}" -f [StdinProbeWin32]::GetConsoleOutputCP()
Write-Host ""
Write-Host " --- .NET approximation (for comparison only) ---"
"Console.IsInputRedirected  {0}" -f [Console]::IsInputRedirected
Write-Host ""

# ---------------- Verdict ----------------
$isChar = ($fileType -eq $FILE_TYPE_CHAR)
$isPipe = ($fileType -eq $FILE_TYPE_PIPE)
$vtOn = $probeOk -and (($mode -band $ENABLE_VIRTUAL_TERMINAL_INPUT) -ne 0)
$mouseOn = $probeOk -and (($mode -band $ENABLE_MOUSE_INPUT) -ne 0)
$autoPosOn = $probeOk -and (($mode -band $ENABLE_AUTO_POSITION) -ne 0)

Write-Host " --- Decisive branch the VM will take ---"
Write-Host ""
if ($probeOk -and $isChar -and $vtOn) {
    Write-Host "  ==> VT-ReadFile branch (lang/c/vm/vm.cc:571-590)"
    Write-Host "      GetConsoleMode SUCCEEDS + real console + VT input ON."
    Write-Host "      StdinReadyCallback may issue a BLOCKING ReadFile on the console"
    Write-Host "      when WaitForSingleObject signals on a non-character record"
    Write-Host "      (key-up / focus / window / mouse). This is the HANG-PRONE path"
    Write-Host "      addressed by commit ca7608f3."
    if ($mouseOn) {
        Write-Host "      >>> MOUSE_INPUT is ON: mouse move/click/wheel generates non-character"
        Write-Host "          MOUSE_EVENT records that keep ReadFile blocked. Prime hang trigger."
    }
    if ($autoPosOn) {
        Write-Host "      >>> AUTO_POSITION is ON: console window auto-position generates extra"
        Write-Host "          window/position event records (also non-character)."
    }
    Write-Host "      To reproduce/avoid: -MouseInput off -AutoPosition off  (or on for repro)."
} elseif ($probeOk -and $isChar) {
    Write-Host "  ==> Console, but VT input is OFF (legacy cooked mode)."
    Write-Host "      Reads go through DrainConsoleRecords (no blocking ReadFile). Safe."
} elseif (-not $probeOk) {
    Write-Host "  ==> Pipe / non-console branch (lang/c/vm/vm.cc pipe path)."
    Write-Host "      GetConsoleMode FAILED on stdin => the VM drains records safely and"
    Write-Host "      never calls ReadFile on a console. Consistent with ConPTY."
    if ($isPipe) {
        Write-Host "      FILE_TYPE=PIPE confirms a redirected/ConPTY input stream."
    }
} else {
    Write-Host "  ==> Unrecognized combination; see flags above."
}
Write-Host ""
Write-Host "  Reproducing the hang requires the VT-ReadFile branch above AND a"
Write-Host "  non-character record landing while the scheduler polls stdin."
Write-Host ("=" * 60)
Write-Host ""
