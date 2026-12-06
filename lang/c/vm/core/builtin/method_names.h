// Canonical method-name tables for the five VM builtin container/string
// types. Single source of truth for:
//   - the did-you-mean suggestions at the "unknown X method" throw sites
//     (each table mirrors that type's dispatch chain in the sibling
//     <type>_methods.cc files, including the deliberate alias spellings;
//     misspelled names rejected by a dedicated guiding-error stub in the
//     dispatch chain stay out of the table so they are never suggested)
//   - the als --gen-stubs builtins.json manifest (gen_stubs.cc includes
//     this header instead of keeping a private copy)
// Refresh both when adding a builtin method.
#ifndef AL_VM_BUILTIN_METHOD_NAMES_H_
#define AL_VM_BUILTIN_METHOD_NAMES_H_

namespace lang {
namespace vm {

inline constexpr const char *const kStringMethods[] = {
  "byte",   "bytes",  "byteLen", "char",       "contains", "count",   "endsWith", "find",
  "len",    "length", "lower",   "lstrip",     "repeat",   "replace", "reverse",  "rfind",
  "rstrip", "slice",  "split",   "startsWith", "strip",    "trim",    "upper"};
inline constexpr const char *const kListMethods[] = {
  "append", "clear",  "contains", "count",   "empty",  "filter", "first", "flatten",  "index",
  "insert", "join",   "last",     "len",     "length", "map",    "max",   "min",      "pop",
  "push",   "reduce", "remove",   "reverse", "slice",  "sort",   "sum",   "toString", "unique"};
inline constexpr const char *const kDictMethods[] = {
  "clear", "contains", "copy",  "empty", "filter", "get",    "has",    "insert", "items",    "join",
  "keys",  "map",      "merge", "pop",   "put",    "reduce", "remove", "slice",  "toString", "values"};
inline constexpr const char *const kSetMethods[] = {"add",    "clear",  "contains",     "copy", "difference", "empty",
                                                    "filter", "has",    "intersection", "join", "map",        "pop",
                                                    "remove", "toList", "toString",     "union"};
inline constexpr const char *const kBytesMethods[] = {"decode", "hex"};

}  // namespace vm
}  // namespace lang

#endif  // AL_VM_BUILTIN_METHOD_NAMES_H_
