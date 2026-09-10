# tofix Issue #12: NUL 字节在常量路径被截断 + 字符串比较按 C 语义截断

- **红方修复**：2026-09-10
- **对应 issue**：`issue_12_nul_byte_string_truncation_20260909.md`（中，常量池数据损坏 + 比较语义）
- **状态**：tofix（待蓝军验收）

## 根因（双根因，均已定位到行并修复）

**A. 常量路径 strlen 截断**：`Constant` 的 `value.str` 为裸 C 指针，`strLen` 仅用于 bytes；所有经 `const char*` → `std::string` 隐式转换的消费点（Intern、池拷贝、缓存序列化、`BuildStringPool`）在首个 NUL 处截断。
**B. 比较路径 C 语义**：`CompareSlots`（string_view(c_str())）、`COMPARE_OP`（strcmp）、fused 比较指令、list contains/indexOf/sort/min/max 全部按 C 字符串截断比较（`chr(0) == ""` 为 true）。

## 修复内容

### A. 常量携带长度（strLen 扩展到 str/fstr）

| 文件 | 变更 |
|---|---|
| `compiler.h` | `strLen` 注释扩展为 bytes/str/fstr；新增 `ConstantString(cons)` 辅助（strLen 非零按长度取，零回退 strlen——标识符名常量不可能含 NUL，回退精确，空串两种方式等价） |
| `compiler.cc` | CompileLiteral str/fstr 记录 `strLen = value.size()`；类属性字面量默认值、默认参数同；4 处 re-intern 站点改 `InternString(ConstantString(...))`（原隐式转换正是截断点）；`FindConstantIndex` str/fstr 去重改 `ConstantString(cons) == str`（原 strcmp 去重使 `"a\0b"` 与 `"a"` 碰撞）；`StabilizeModuleCodes` 两处池拷贝长度感知 |
| `bytecode_cache.cc` | `BuildStringPool` 常量/argDefaults 收集长度感知（原截断收集导致序列化查表 not-found——实测暴露于本修复）；`SerializeConstant` 长度感知；`DeserializeConstant` 回读置 `strLen = pool[ref].size()`；Dump 两处同步 |
| `bytecode_cache.h` | `kCacheVersion` **保持 1 不变**：缓存格式与旧版双向兼容（字符串走长度前缀的共享池，旧缓存可读、新缓存可被旧实现读取；差异仅在含 NUL 常量的内容本身）。项目未发布、不存在线上旧缓存，不引入版本号变更；stdlib/测试缓存由 build.sh 与 run.sh 按源文件时间戳正常再生成 |
| `gc.h` | `Intern(const char*, size_t)` 重载 |
| `vm.cc` | `ConvertConstType` / `StabilizeConstants` / `PreInternCodeStringConstants` 三处 intern 改 `Intern(ConstantString(cons))` |

### B. 比较路径 NUL 安全（与 `SlotEqual` 的 data 比较语义统一）

| 位置 | 变更 |
|---|---|
| `vm.cc CompareSlots` | string_view(c_str()) → 按 `GcStrData::data()/size()` 全字节视图比较 |
| `vm.h COMPARE_OP` | strcmp → `GcStrData::compare`（basic_string，char_traits memcmp 语义；interned 指针相等快路径保留） |
| `vm.cc RunCoroSlice` 热路径 | 等长分支 strcmp → `memcmp`（与该分支既有的首字节**无符号**比较一致） |
| `vm.cc InstCompareLocalConstJumpFalse` | 对常量侧按 `strLen`（或 strlen 回退）+ memcmp 全内容比较 |
| `vm.cc list contains/indexOf`（4 处）| `strcmp == 0` → `data == data` |
| `vm.cc sort/min/max`（3 处）| `strcmp < 0` → `data < data` |

**行为变化说明**：strcmp 按有符号 char 比较，memcmp/char_traits 按无符号——对含 ≥0x80 字节的字符串**排序**结果有变：新序 = UTF-8 码位序（CJK 排在 ASCII 后，符合直觉且与 x86 JIT 首字节无符号比较一致）；无相等性判断之外的测试钉住旧序，套件全绿。等值/不等值对 NUL 自由字符串零变化。

## 验证记录（macOS arm64 / Apple M4，2026-09-10）

1. **守卫转正**：`tests/lexer/test_nul_byte_string.al` 6 断言全过（`"\x00".len==1`、`"a\x00b".len==3`、`chr(0)=="\x00"` 字面量等价、`chr(0) != ""`、`"" != chr(0)`）；`tests/basic/test_chr_nul_byte.al` 无回归。
2. **缓存往返**：`.alc` 创建 + 加载双路径（run.sh --double 两轮）下 NUL 字面量语义一致（最小复现 `x = "\x00"` 曾暴露 `BuildStringPool` 截断收集 → `GetStringIndex not found` 错误，已修复归零）。`kCacheVersion` 保持 1（格式双向兼容，见上表）；未含 NUL 常量的既有缓存（含 stdlib 全部）加载即正确，无需重建。
3. **全套件**：752 项 / 735 过 / 17 失败（= #13 状态 + 本守卫转正；剩余 = 11 个阶段 4 RED + 6 个 issue #24）。SPEC 349/349；ut/lexer（含科学计数法 span 断言）全过。
4. **对比正确性抽查**：`"abc" == "abc"`、`"a" < "b"`、dict/set 键查找、list sort/min/max、fused compare 指令（`if x == "str"`）经既有 string/dict/set/SPEC 类别全量覆盖，无回归。
