// Compile the vendored cJSON source with C linkage under clang++ so its
// symbols match the extern "C" declarations in cJSON.h (the UT harness
// compiles every listed source with the C++ driver). The vendored file
// itself stays untouched.
extern "C" {
#include "cJSON.c"
}
