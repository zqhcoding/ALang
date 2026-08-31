# probe_stdin.ps1
# Diagnostic probe for the ALang VM stdin console-branch decision on Windows.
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
# calls GetConsoleMode directly to report which branch a given terminal will
# exercise.
#
# Usage:
#   Run this from the SAME terminal you use to launch lama.cmd:
#     powershell -ExecutionPolicy Bypass -File scripts\probe_stdin.ps1

$ErrorActionPreference = 'Stop'

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class StdinProbeWin32 {
    [DllImport("kernel32.dll")] public static extern IntPtr GetStdHandle(int n);
    [DllImport("kernel32.dll", SetLastError = true)] public static extern bool GetConsoleMode(IntPtr h, out uint m);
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

function Show-ModeFlag {
    param([uint32]$Mode, [uint32]$Flag, [string]$Label)
    $on = (($Mode -band $Flag) -ne 0)
    "{0,-28} {1}" -f $Label, $(if ($on) { 'ON' } else { 'off' })
}

$h = [StdinProbeWin32]::GetStdHandle($STD_INPUT_HANDLE)
$mode = [uint32]0
$ok = [StdinProbeWin32]::GetConsoleMode($h, [ref]$mode)
$fileType = [StdinProbeWin32]::GetFileType($h)
$lastErr = [System.Runtime.InteropServices.Marshal]::GetLastWin32Error()

Write-Host ""
Write-Host "============================================================"
Write-Host " ALang VM stdin console-branch probe"
Write-Host "============================================================"
Write-Host ""

Write-Host " --- Standard-input handle (fd 0) ---"
"Handle           0x{0:X}" -f ([int64]$h.Handle)
"GetConsoleMode   $ok (lastError=$lastErr)"
"GetFileType      0x{0:X}  (2=CHAR/console, 3=PIPE)" -f $fileType
Write-Host ""
Write-Host " --- Console input mode flags ---"
if ($ok) {
    Show-ModeFlag $mode $ENABLE_PROCESSED_INPUT       "PROCESSED_INPUT"
    Show-ModeFlag $mode $ENABLE_LINE_INPUT            "LINE_INPUT"
    Show-ModeFlag $mode $ENABLE_ECHO_INPUT            "ECHO_INPUT"
    Show-ModeFlag $mode $ENABLE_WINDOW_INPUT          "WINDOW_INPUT"
    Show-ModeFlag $mode $ENABLE_MOUSE_INPUT           "MOUSE_INPUT"
    Show-ModeFlag $mode $ENABLE_INSERT_MODE           "INSERT_MODE"
    Show-ModeFlag $mode $ENABLE_QUICK_EDIT_MODE       "QUICK_EDIT_MODE"
    Show-ModeFlag $mode $ENABLE_EXTENDED_FLAGS        "EXTENDED_FLAGS"
    Show-ModeFlag $mode $ENABLE_AUTO_POSITION         "AUTO_POSITION"
    Show-ModeFlag $mode $ENABLE_VIRTUAL_TERMINAL_INPUT "VIRTUAL_TERMINAL_INPUT (VT)"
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
$vtOn = $ok -and (($mode -band $ENABLE_VIRTUAL_TERMINAL_INPUT) -ne 0)

Write-Host " --- Decisive branch the VM will take ---"
Write-Host ""
if ($ok -and $isChar -and $vtOn) {
    Write-Host "  ==> VT-ReadFile branch (lang/c/vm/vm.cc:571-590)"
    Write-Host "      GetConsoleMode SUCCEEDS + real console + VT input ON."
    Write-Host "      StdinReadyCallback may issue a BLOCKING ReadFile on the console"
    Write-Host "      when WaitForSingleObject signals on a non-character record"
    Write-Host "      (key-up / focus / window / mouse). This is the HANG-PRONE path"
    Write-Host "      addressed by commit ca7608f3. If this is the same branch as the"
    Write-Host "      remote repro, then local non-reproduction is a TIMING / RECORD /"
    Write-Host "      LLM-LOAD difference, NOT a branch difference."
} elseif ($ok -and $isChar) {
    Write-Host "  ==> Console, but VT input is OFF (legacy cooked mode)."
    Write-Host "      Reads go through DrainConsoleRecords (no blocking ReadFile). Safe."
} elseif (-not $ok) {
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
Write-Host "============================================================"
Write-Host ""
