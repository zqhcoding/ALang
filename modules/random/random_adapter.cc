#include "random_adapter.h"

#include <atomic>
#include <cstdint>
#include <limits>
#include <random>
#include <string>

namespace {

void RaiseErr(LangModuleApi *api, const char *typeName, const std::string &msg) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg.c_str();
  api->RaiseError(api, &info);
}

// The generator named in the SPEC: SplitMix64. It is a pure function of the
// 64-bit state, so the same seed yields the same sequence on every platform
// and in every build.
struct SplitMix64 {
  uint64_t state{0};

  uint64_t Next() {
    state += 0x9E3779B97F4A7C15ULL;
    uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
  }
};

// The module API of the VM the current call serves. The per-thread engine
// reads it once, when the thread draws its first value.
std::atomic<LangModuleApi *> g_callApi{nullptr};

// One generator per thread: worker threads run coroutines concurrently, and
// a shared state would race. A thread seeds its generator from the VM's own
// generator the first time it uses it, so a run whose generator the host
// seeded (--verify-seed, math.seed) yields the same sequence here too; the
// VM generator is itself seeded from the operating system in an ordinary
// run, and the operating system is the fallback without a VM generator.
SplitMix64 &Engine() {
  static thread_local SplitMix64 engine = [] {
    SplitMix64 fresh;
    LangModuleApi *api = g_callApi.load(std::memory_order_acquire);
    const LangPolicyApi *policy = api != nullptr ? api->policy : nullptr;
    if (policy != nullptr && policy->NextRandomU64 != nullptr) {
      fresh.state = policy->NextRandomU64(api);
      return fresh;
    }
    std::random_device device;
    for (int i = 0; i < 2; i++) {
      fresh.state = (fresh.state << 32) | device();
    }
    return fresh;
  }();
  return engine;
}

// Uniform value in [0, count) by rejection sampling, so no remainder class
// is favoured. count is at least 1.
uint64_t Below(uint64_t count) {
  if (count == 1) {
    return 0;
  }
  const uint64_t threshold = (0 - count) % count;
  uint64_t value = Engine().Next();
  while (value < threshold) {
    value = Engine().Next();
  }
  return value % count;
}

// Largest byte count random.bytes accepts in one call.
constexpr int64_t kMaxBytes = 1 << 24;

}  // namespace

// random.seed([n]) -> void. n reseeds the calling thread's generator; with
// no argument the generator is reseeded from the operating system.
LangSlot RandomSeed(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  g_callApi.store(api, std::memory_order_release);
  if (argc > 1) {
    RaiseErr(api, "TypeError", "random.seed takes at most one int argument");
    return api->MakeVoid(api);
  }
  if (argc == 1 && args[0].type != LANG_SLOT_INT && args[0].type != LANG_SLOT_VOID) {
    RaiseErr(api, "TypeError", "random.seed requires an int argument");
    return api->MakeVoid(api);
  }
  if (argc == 1 && args[0].type == LANG_SLOT_INT) {
    Engine().state = static_cast<uint64_t>(args[0].value.intVal);
    return api->MakeVoid(api);
  }
  Engine() = SplitMix64();
  std::random_device device;
  uint64_t state = 0;
  for (int i = 0; i < 2; i++) {
    state = (state << 32) | device();
  }
  Engine().state = state;
  return api->MakeVoid(api);
}

// random.int(min, max) -> int, both ends included.
LangSlot RandomInt(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  g_callApi.store(api, std::memory_order_release);
  if (argc != 2 || args[0].type != LANG_SLOT_INT || args[1].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "random.int requires two int arguments");
    return api->MakeVoid(api);
  }
  const int64_t lo = args[0].value.intVal;
  const int64_t hi = args[1].value.intVal;
  if (lo > hi) {
    RaiseErr(api, "ValueError", "random.int: min must not exceed max");
    return api->MakeVoid(api);
  }
  const uint64_t span = static_cast<uint64_t>(hi) - static_cast<uint64_t>(lo);
  if (span == std::numeric_limits<uint64_t>::max()) {
    return api->MakeInt(api, static_cast<int64_t>(Engine().Next()));
  }
  const uint64_t offset = Below(span + 1);
  return api->MakeInt(api, static_cast<int64_t>(static_cast<uint64_t>(lo) + offset));
}

// random.float() -> float in [0, 1). 53 significant bits, the precision of
// a double, so the result never rounds up to 1.
LangSlot RandomFloat(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  g_callApi.store(api, std::memory_order_release);
  if (argc != 0) {
    RaiseErr(api, "TypeError", "random.float takes no arguments");
    return api->MakeVoid(api);
  }
  const double value = static_cast<double>(Engine().Next() >> 11) * (1.0 / 9007199254740992.0);
  return api->MakeFloat(api, value);
}

// random.bytes(n) -> bytes
LangSlot RandomBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  g_callApi.store(api, std::memory_order_release);
  if (argc != 1 || args[0].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "random.bytes requires one int argument");
    return api->MakeVoid(api);
  }
  const int64_t count = args[0].value.intVal;
  if (count < 0 || count > kMaxBytes) {
    RaiseErr(api, "ValueError", "random.bytes: count must be between 0 and " + std::to_string(kMaxBytes));
    return api->MakeVoid(api);
  }
  std::string out(static_cast<size_t>(count), '\0');
  for (size_t i = 0; i < out.size(); i += 8) {
    const uint64_t word = Engine().Next();
    for (size_t k = 0; k < 8 && i + k < out.size(); k++) {
      out[i + k] = static_cast<char>((word >> (8 * k)) & 0xFF);
    }
  }
  return api->MakeBytes(api, out.data(), out.size());
}

// random.choice(list) -> element
LangSlot RandomChoice(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  g_callApi.store(api, std::memory_order_release);
  if (argc != 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "random.choice requires a list argument");
    return api->MakeVoid(api);
  }
  const int len = api->Len(api, args[0]);
  if (len <= 0) {
    RaiseErr(api, "ValueError", "random.choice: the list is empty");
    return api->MakeVoid(api);
  }
  const uint64_t index = Below(static_cast<uint64_t>(len));
  return api->Get(api, args[0], api->MakeInt(api, static_cast<int64_t>(index)), 0);
}

// random.shuffle(list) -> list. In-place Fisher-Yates; the list itself is
// returned.
LangSlot RandomShuffle(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  g_callApi.store(api, std::memory_order_release);
  if (argc != 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "random.shuffle requires a list argument");
    return api->MakeVoid(api);
  }
  const int len = api->Len(api, args[0]);
  for (int64_t i = len - 1; i > 0; i--) {
    const int64_t j = static_cast<int64_t>(Below(static_cast<uint64_t>(i) + 1));
    const LangSlot keyI = api->MakeInt(api, i);
    const LangSlot keyJ = api->MakeInt(api, j);
    const LangSlot left = api->Get(api, args[0], keyI, 0);
    const LangSlot right = api->Get(api, args[0], keyJ, 0);
    api->Set(api, args[0], keyI, right, LANG_SET_PUT);
    api->Set(api, args[0], keyJ, left, LANG_SET_PUT);
  }
  return args[0];
}
