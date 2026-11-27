# ALang 审计方测试 · 阶段 1 报告（GC/RC 内存安全专项）

- **日期**: 2026-08-16
- **状态**: 完成
- **基线**: tests/run.sh --single 391/392（唯一失败 http 并发网络测试，环境相关，与本阶段无关）
- **ASan**: `bash build.sh -A` 构建，9+10 个 GC 用例全部 0 错误（无 UAF（use-after-free，释放后使用）、double-free（重复释放）、heap-overflow（堆越界））

## 1. 本阶段总结

| 项目 | 数量 |
|------|------|
| 覆盖测试模块 | gc.cc / gc.h / vm.h Slot / vm.cc GcMarkRoots 与 GcRef/GcUnref 调用点 |
| 新增 GC/RC 测试用例 | 10 个（tests/gc/） |
| 附带发现的 parser 缺陷 | 2 个（Issue 0、Issue 1，归入阶段 3 系统审计） |
| 高/中/低 缺陷 | 高 1 / 中 1 / 低 0 |
| SPEC 歧义点 | 1 个（字面量下标组合，Issue 1 标注 spec-ambiguous） |
| GC/RC 本身发现的缺陷 | 0（RC/GC 路径未发现内存错误） |

## 2. 本阶段缺陷清单

### Issue 0【高】字符串字面量接收者方法/属性访问解析失败
- **分类**: 语法解析bug（SPEC 语义偏离）
- **SPEC**: §9.6.6 `"aaa".replace("a","b")`、§9.6.7 `result = "a,b,c".split(",")` 为明确合法示例
- **源码证据**: `lang/c/parser/parser.cc:323-334`，字面量主表达式返回时不执行 ParseCall/ParseSubscript/ParseAttribute 后缀
- **复现**: `tests/operators/test_literal_receiver_method.al`（当前预期失败）
- **现象**: `"abc".len`、`"abc".upper()`、`"a,b".split(",")` 等全部报 `warning: can not handle token: [Separator: .]` 且语句失效

### Issue 1【中】字面量后接下标/切片后缀静默丢弃或报错
- **分类**: 语法解析bug（静默错误结果）
- **SPEC**: line 20 将 `[ ]` 定义为「数组字面量**和**下标访问」→ 组合应合法或明确报错；未显式给出字面量下标示例，标【spec-ambiguous】
- **源码证据**: 同 Issue 0 根因
- **复现**: `tests/operators/test_literal_subscript.al`（当前预期失败）
- **现象**: `[10,20,30][1]` 静默返回整个数组；`{"k":1}["k"]` 静默返回整个字典；`[1,2,3][0:2]` 解析失败 exit 1；变量形式 `v[0]`/`v[0:2]` 全部正常

## 3. 本阶段全套测试用例集合

新增（tests/gc/，全部含 `.env` 强制低阈值 GC，全部通过）：

| 用例 | 覆盖机制 |
|------|----------|
| test_rc_intrinsic_balance.al | split/join/slice/range/~arr/list/dict/set 的 C++ 路径 GcRef/GcUnref 手动平衡 |
| test_gc_upvalue_cycle.al | 闭包 upvalue 环 + traceInProgress guard + 拆除后 churn |
| test_gc_exception_value.al | throw 容器/字符串值 + GC（thrownValue_ 追踪）、跨层 re-throw |
| test_gc_dict_intern_escape.al | interned 键 + unique 字符串/对象值逃逸 + GC |
| test_gc_deep_return.al | 深嵌套返回值逃逸 + 帧栈（含 stale frame）追踪 |
| test_gc_string_build.al | += / join 长字符串构建 + GC（字符串 keep-alive / DecRefChildStrings） |
| test_gc_coro_alloc.al | 协程 HeapFrame 保存栈 + yield + GC |
| test_gc_container_clear.al | list/dict/set 元素替换/clear/pop/remove 的 RC 增减 churn |
| test_gc_mixed_cycle_string.al | 跨容器类型环 + interned/unique 字符串叶 + set 成员 |
| test_gc_flatattrs_growth.al | 多属性对象 flatAttrs 缓冲池增长 + 动态属性 |

回归守卫（tests/operators/，当前预期失败，修复后转正）：

| 用例 | 对应 Issue |
|------|-----------|
| test_literal_receiver_method.al | Issue 0 |
| test_literal_subscript.al | Issue 1 |

## 4. 本阶段遗留疑问 & SPEC 歧义点

1. **【spec-ambiguous】字面量下标组合**（Issue 1）：SPEC 未明确「字面量+后缀」是否合法。建议补全规范。若该组合合法，应修复 parser；若设计上不支持，应输出明确的语法错误，而不是静默丢弃。
2. **mem_suite 已知 FAIL_LEAK**：`gc/mem_suite` 的 VmRSS 采样依赖 Linux `/proc`，macOS 无法运行；ASan 下所有 mem_suite 源码 0 错误。该 RSS 增长问题需在 Linux 机器复验。
3. **`[10,20,30][1]` 静默丢弃机制**：`[1]` 独立成行时会被当作合法空表达式语句。字面量后缀与「列表字面量后跟列表表达式」的歧义需在阶段 3 深入。

## 5. ASan 验证记录

- `bash build.sh -A`（PYTHON_BIN=/opt/homebrew/bin/python3，check_api 因 Apple-signed python 失败，但二进制已生成并链接 `libclang_rt.asan_osx_dynamic.dylib`）
- 运行 10 个新 GC 用例 + 6 个既有 gc 用例 + 7 个 mem_suite 源码：全部 exit 0 且 0 个 ASan 错误
- 验证后已恢复 release 二进制（`bash build.sh`）

## 6. 结论

GC/RC 实现本身未发现内存安全缺陷：RC 计数平衡、mark-sweep 多遍回收、字符串 keep-alive、闭包 upvalue 追踪、temp root、slab、finalizer 均通过 ASan 压力验证。阶段 1 附带发现 2 个 parser 语义缺陷（Issue 0/1），已记录并在阶段 3 系统审计。

阶段 1 已完成，请确认是否进入阶段 2（JIT（即时编译）正确性专项）。