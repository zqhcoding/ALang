// Corpus-name traps shared by the VM guiding errors and the gen-stubs LLM
// context bundle (design/ai_affinity_plan.md section 3.2). Single source of
// truth: load_store.cc's GuidingNameHint consumes the VM-side table; the
// als --gen-stubs --llm bundle renders it for model system prompts.
#ifndef AL_COMMON_CORPUS_HINTS_H_
#define AL_COMMON_CORPUS_HINTS_H_

namespace lang {
namespace common {

struct CorpusHint {
  const char *name;  // the name a model habitually writes from another language
  const char *hint;  // the ALang spelling or construct to use instead
};

inline const CorpusHint kCorpusHints[] = {
  {"None", "ALang uses 'void' for the absence of a value (spec 22.3)"},
  {"null", "ALang uses 'void' for the absence of a value (spec 22.3)"},
  {"nil", "ALang uses 'void' for the absence of a value (spec 22.3)"},
  {"undefined", "ALang uses 'void' for the absence of a value (spec 22.3)"},
  {"go", "use 'co f()' to spawn a coroutine (spec 14.1)"},
  {"async", "use 'co f()' to spawn a coroutine (spec 14.1)"},
  {"await", "use 'co f()' to spawn a coroutine (spec 14.1)"},
  {"echo", "use 'print(x)' or '<: x' for output (spec 22.3.6)"},
  {"puts", "use 'print(x)' or '<: x' for output (spec 22.3.6)"},
  {"console", "use 'print(x)' or '<: x' for output (spec 22.3.6)"},
  {"log", "use 'print(x)' or '<: x' for output (spec 22.3.6)"},
  {"lambda", "anonymous functions use 'function(v) { ... }' (spec 6.1)"},
};

inline const char *kForInHint = "'in' is not the for-in separator; use ':' -- 'for x : arr'";
inline const char *kCatchParensHint = "catch variables are written without parentheses: 'catch e {'";
inline const char *kConstructorHint =
  "ALang has no constructors; use attribute initializers and 'Point(name=value)' initializer calls";
inline const char *kLambdaParseHint = "anonymous functions use 'function(v) { ... }' -- ALang has no 'lambda' keyword";

}  // namespace common
}  // namespace lang

#endif  // AL_COMMON_CORPUS_HINTS_H_
