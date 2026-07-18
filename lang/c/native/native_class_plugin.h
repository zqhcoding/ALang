#pragma once
#include <string>

namespace lang {
namespace native {

// Phase 1: Scan directory for native class .so files and register skeleton factories.
// Called once at startup from main(), before any compilation or VM execution.
void InitNativeClassPlugins(const std::string &dir);

}  // namespace native
}  // namespace lang
