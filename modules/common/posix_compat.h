#pragma once
// POSIX names of the MSVC C runtime. The module sources use the POSIX
// spelling on every platform; MSVC spells these functions with an underscore
// prefix, so the names are mapped there. Modules include this header next to
// the uses; the module API header itself renames nothing.

#ifdef _WIN32
#define strdup _strdup
#define getcwd _getcwd
#define chdir _chdir
#define rmdir _rmdir
#define getpid _getpid
#define popen _popen
#define pclose _pclose
#endif
