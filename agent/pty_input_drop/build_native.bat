@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d D:\repo\alang\agent\pty_input_drop
cl /nologo /O2 /W4 /D_CRT_SECURE_NO_WARNINGS native_child.c /Fe:native_child.exe
