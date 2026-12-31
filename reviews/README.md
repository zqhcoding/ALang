# ALang 审计方安全与兼容性测试 · 分阶段计划书

> 维护说明：本计划书为总纲。每阶段完成后刷新「进度跟踪」表并追加该阶段报告链接。子任务 issue 单见 `./issues/`，汇总见 `./issues/summary.md`。

## 1. 整体目标与范围

**目标**：系统性挖掘 ALang 实现缺陷，重点验证「SPEC 预期行为 ↔ 实际代码实现」一致性，覆盖内存安全、JIT 正确性、GC/RC、前端语义、类型系统、控制流、错误处理、边界 fuzz 全维度。

**真值标准**：以 `A_LANG_SPECIFICATION.md` 为真值。任何与 SPEC 描述不一致即缺陷（即使不崩溃）。SPEC 模糊/未定义处标记 `spec-ambiguous`。

**工作模式**：构造最小可运行 `.al` 测试用例暴露问题 → 输出 issue 单到 `./reviews/issues/issue_N_<分类>_<日期>.md`，汇总到 `summary.md`，用例文件写入 `./tests/<模块>/test_*.al`。开发者修复后更新 `tofix_issue_N.md`，审计方验收通过后重命名为 `tofix_issue_N_resolved.md`，执行回归并刷新状态。

**铁律（审计方纪律）**：审计方不放过任何一个问题。凡是在测试中遇到的问题——无论是否崩溃、是否已定位根因、是否已修复、是否属于并行开发的未提交改动——都必须记录到 `reviews/issues/` 并汇总到 `summary.md`。**审计方不改 ALang 实现代码**（避免与开发者并行特性冲突）；仅定位根因、附修复补丁建议，实现变更由开发者合入。已定位根因且验证过修复方案的记为 `open（修复方案已附）`。

**覆盖源码范围**：`lang/c/lexer/`、`lang/c/parser/`、`lang/c/compiler/`（含 cache、pass）、`lang/c/vm/`（vm.cc 13334 行、gc.cc/gc.h、event_loop、intrinsic、module_api）、`lang/c/jit/`、`lang/c/native/`、`lang/ir/`、`lang/rt/runtime/`、`lang/api/`、`py/`。

## 2. 阶段划分与执行顺序

优先级：内存 > JIT > GC/RC > 前端 > 类型/语义 > 控制流 > 容器/内置 > 错误处理 > 边界 fuzz。每阶段完成后输出该阶段完整成果，再进入下一阶段。

### 阶段 1：GC/RC 内存安全专项【高优先级】
- 测试模块：`lang/c/vm/gc.cc`、`gc.h`、`vm.cc`（GcRef/GcUnref 调用点、GcMarkRoots、HandleJitSideExit）
- SPEC 依据：§22.3 Slot/GC 引用计数、§22.5 GC、§21.7 GC 引用计数规则
- 测试目标：
  1. RC 增减正确性：临时对象计数、移动语义、双重释放、漏释放
  2. mark-sweep：根扫描完整性（栈/帧/模块/闭包 upvalue）、对象存活判定、字符串 keep-alive 规则（`refcount>0` 跳过）、DecRefChildStrings 二/三遍 pass
  3. ClearChildSlots 跳过子 GcUnref 的已知 trade-off 是否真无双重释放
  4. 闭包 upvalue 追踪（TraceSlot 中注释的 dangling ref → slab freelist corruption 修复点）
  5. TempRoots（AddTempRoot/RemoveTempRoot 在 list/set/dict intrinsic 中的覆盖）
  6. SlabAllocator size class 边界（64/96/128/176/256…8192/超限 malloc）、freelist 重用
  7. CallFinalizer 时机（FsContext 等 native 资源）
  8. GC 在异常路径/原生模块 DisableGC 期间触发的延迟
  9. 循环引用（自引用/二环/三环/容器混合环）
  10. 自适应阈值 vs ALANG_GC_THRESHOLD 固定模式 vs ALANG_GC_GROWTH
- 产出物：`tests/gc/test_rc_*.al`、`test_sweep_*.al`、`test_temproot_*.al`、`test_slab_*.al`、`test_finalizer_*.al`、`test_cycle_*.al`；issue 单
- 完成判定：ASan 下无 leak/double-free/use-after-free；`gc/mem_suite` 已知 FAIL_LEAK 重新评估；≥12 个 RC/GC 边界场景

### 阶段 2：JIT 编译正确性专项【高优先级】
- 测试模块：`lang/c/jit/trace_recorder.cc`、`trace_compiler.cc`、`trace_compiler_arm64.cc`、`x86_emitter`、`arm64_emitter`、`jit_runtime.cc`、`vm.cc`（InstJump 热点、do_hot_Jump、HandleJitSideExit）
- SPEC 依据：§22.6 全节
- 测试目标：热点阈值/回边/untraceable 永久回退、可追踪/abort 指令集、类型特化 guard 失败→side exit→trace 失效→重录、方法内联（≤15 指令白名单、local0=self、回滚）、类初始化缓存、**JIT vs 解释器语义一致性**（`-j` vs `-j=disable`）、寄存器池耗尽回退、JIT+GC（IR_NEW_OBJECT runtime helper）、JIT+协程、平台 mmap/写保护、`--jit-dump`
- 产出物：`tests/jit/test_equiv_*.al`、`test_guard_*.al`、`test_abort_*.al`、`test_inline_*.al`、`test_sideexit_*.al`、`test_untraceable_*.al`
- 完成判定：JIT 与解释器输出完全一致；guard 失败后正确继续；≥10 个 side exit/abort 场景

### 阶段 3：词法与语法解析专项
- 测试模块：`lang/c/lexer/`、`lang/c/parser/`
- SPEC 依据：§1 注释、§2 字面量、§3 变量、§15 运算符优先级、§16 特殊符号、§17 特殊语法
- 测试目标：标识符/关键字冲突、转义字符、数字字面量边界（0/负/±2^47/Inf/NaN/进制）、字符串边界（4096 行上限）、注释边界（嵌套块/未闭合）、非法字符（Unicode TODO）、缩进块闭合（phony `}`）、优先级/结合性表全验、嵌套块边界、空块、语法糖、畸形合法语法、深度嵌套 AST（栈溢出）
- 产出物：`tests/lexer/`、`tests/operators/`、`tests/basic/`
- 完成判定：优先级表 100% 覆盖；非法输入明确报错不崩溃；≥15 场景

### 阶段 4：类型系统与语义专项
- 测试模块：`lang/c/compiler/compiler.cc`（InferTypeFromExpr/ValidateTypeAnnotation/CompileTypeDecl）、`vm.cc`（InstDeclareVar/InstReturnVal/type()/.name）
- SPEC 依据：§3.3、§4.2、§18.2 void、§18.3 type()、§18.4 参数化类型、§18.5 编译时类型推断
- 测试目标：推断规则、验证错误信息精确、`list[*]`/void 宽容、函数返回类型 runtime 检查、`a:int` 未赋值使用报错、void 全语义、type()/容器区分、参数化多参数/嵌套、snake_case 拒绝
- 产出物：`tests/type_annot/`、`tests/void/`、扩展 `tests/SPEC/18_other/`
- 完成判定：类型表 100% 覆盖；≥12 场景

### 阶段 5：作用域、函数、控制流专项
- 测试模块：`lang/c/parser/parser.cc`、`lang/c/compiler/compiler.cc`、`vm.cc`（Frame/upvalue/InstCall*/Jump）
- SPEC 依据：§3.4、§5 全节、§6 全节、§13 协程
- 测试目标：变量遮蔽/块级/全局局部/提前引用/重复定义、闭包捕获（open/closed upvalue）、参数数量/默认参数/递归/高阶/提前 return/多返回值/返回不同类型、break/continue 嵌套多层 patching、分支穿透、空循环、循环边界、短路求值、for-in 隐藏索引/迭代中修改、range 三形式/负步长、extern 作用域、协程（创建/句柄/调度/嵌套/yield/waitGroup/异常传播）
- 产出物：`tests/control_flow/`、`tests/functions/`、`tests/coroutine/`
- 完成判定：闭包无泄漏；break/continue 正确；≥15 场景

### 阶段 6：运算符、内置函数、容器专项
- 测试模块：`vm.cc`（BINARY_OP/UNARY_*、InstLoadSubscript、intrinsic.cc）、`compiler.cc`（CompileBinary/AugAssign）
- SPEC 依据：§4 全节、§8 数组、§9 字符串、§10 字典、§11 集合、§18.6 内置函数
- 测试目标：算术混合强制（int/int→float、str+int→error、bool+bool→int、数组拼接新数组）、除零、位运算（`~` 双义 int 取反 vs `~arr` 反转）、比较类型规则、增强赋值、切片（step=0 错误/负索引/越界/未支持验证）、容器方法全集、内置函数、`.len` vs `len()`、0 基下标
- 产出物：`tests/operators/`、`tests/array/`、`tests/string/`、`tests/dict/`、`tests/set/`
- 完成判定：类型强制表 100%；`~` 双义验证；≥15 场景

### 阶段 7：错误处理、异常、原生模块、字节码缓存专项
- 测试模块：`lang/c/native/exception.cc`、`vm.cc`（InstTryEnter/Exit/Throw）、`bytecode_cache.cc`、`module_loader.cc`、`lang/api/lang_module.h`、`module_api.cc`
- SPEC 依据：§18.1、§20、§21、§26、§27、§12
- 测试目标：try/catch 全形态、throw 任意值、RuntimeError 可捕获、跨函数传播、finally-with-return（已知未支持）、错误格式/行号/退出码、.alc 缓存（哈希/版本/时间戳/stale）、模块循环导入（已知失败，归类）、原生模块 API（Make*/String 所有权/GcRef/ReleaseObject/CallFunction/yield）、模块私有成员拒绝、路径搜索顺序
- 产出物：`tests/exception/`、`tests/error/`、`tests/cache/`、`tests/module/`、`tests/native_module/`
- 完成判定：异常全路径；≥12 场景

### 阶段 8：边界变异与语法导向 Fuzz 专项
- 测试模块：全栈
- SPEC 依据：§22 数值限制
- 测试目标：深度嵌套 AST、超大字面量（2^47 边界截断符号翻转、超大数组、>4096 字符串）、空程序/最小合法、畸形合法语法、变异 fuzz（增删符号/替换字面量类型/嵌套重组）、极端创建销毁 100 万次/跨函数逃逸/异常路径 GC、NaN-boxing 边界、帧栈扩容、trace 1024 上限
- 产出物：`tests/fuzz/`、`tests/ut/`、变异脚本
- 完成判定：无崩溃；优雅报错；≥10 变异场景

## 3. 每阶段完成判定标准（统一）

1. 该阶段测试用例已写入仓库且每条用 `assert()` 验证（FAIL 路径必 `assert(false)`）；
2. 在 `output/bin/al` 批量运行通过（或记录为 expected failure 并归类）；
3. 缺陷全部输出 issue 单并汇总 `summary.md`；
4. 刷新 `README.md` 进度表；
5. 遗留疑问与 SPEC 歧义点单独列出。

## 3.1 Issue 单内容要求（强制）

每张 issue 单（`reviews/issues/issue_N_*.md`）必须包含：

1. **复现测试用例路径（必填）**：`## 复现测试用例` 章节必须写明已写入仓库的回归守卫用例文件路径（`tests/<模块>/test_*.al`），并说明其当前状态（预期失败/已通过）。最小复现代码可作为补充，但不得替代仓库内的用例文件路径。
2. **SPEC 引用**：引用 `A_LANG_SPECIFICATION.md` 的章节号/行号。
3. **源码证据**：`lang/c/` 下根因文件与行号。
4. **风险等级与危害**：高/中/低 + 现象描述。
5. **日期与状态**。

`summary.md` 的「测试用例路径」列必须与 issue 单中记录的仓库内用例文件路径一致。

## 3.2 问题单文件命名与状态流转协议（红/审计方共同遵守）

> 本协议定义问题单的文件命名与状态流转，开发方（开发者）与审计方（测试）必须一致遵守，
> 避免命名分歧导致状态混乱。

### 3.2.1 文件命名协议

| 阶段 | 文件命名 | 创建者 | 说明 |
|------|----------|--------|------|
| 发现 | `issue_N_<分类>_<日期>.md` | 审计方 | **文件名不含状态字段**。状态以文件内「状态」行与 `summary.md` 状态列为唯一权威。示例：`issue_3_postfix_cout_segv_20260817.md` |
| 修复 | `tofix_issue_N.md` | 开发方 | 开发者合入修复时创建，记录根因、修复内容、验证记录 |
| 验收通过 | `tofix_issue_N_resolved.md` | 审计方 | 审计方回归验收通过后 `git mv` 重命名，表示问题已完成 |

**取号规则（强制）**：两族文件名中的 `N` 共享同一个序号空间——`issue_N_*`、`tofix_issue_N.md`、`tofix_issue_N_resolved.md` 是同一张单在生命周期各阶段的文件形态，不是三条独立序列。新单取号 = 两族目录中现有最大编号 + 1（`_resolved` 文件计入）。取号前必须以数值方式提取目录内全部编号后取最大；**禁止**用字典序（`ls | sort | tail`）推断最大值——`issue_99` 在字典序中排在 `issue_100` 之后，会把已用大号误判为可用，造成编号冲突或回退占用。创建前先核对 `summary.md` 末行与目录实际文件，两者不一致时以目录为准并补齐 `summary.md`。

### 3.2.2 状态流转

```
open（审计方发现）→ tofix（开发方修复完成，等待验收）→ resolved（审计方验收通过）
                                    ↘ non-issue / ask（特殊处置）
```

- `summary.md` 状态列与 issue 文档「状态」行必须同步刷新；
- **文件名不得反映状态**（`open`/`tofix`/`resolved` 均不进入 issue_N 文件名），
  避免重命名历史与状态重复维护；
- 验收通过后仅 tofix 文件加 `_resolved` 后缀，issue_N 文件保持原名。

### 3.2.3 红/审计方职责

- **审计方（本计划书）**：测试发现缺陷 → 创建 issue 单（含已写入仓库的守卫测试用例）→ 验收开发方修复 → 回归通过后 `tofix_issue_N.md` → `tofix_issue_N_resolved.md` 并刷新 summary 状态。
- **开发方（开发者）**：合入修复 → 创建 `tofix_issue_N.md`（记录根因/修复/验证）→ 请求审计方验收。
- 双方均不得修改对方已写入仓库的守卫测试用例（守卫测试是修复是否转正的标准）。

### 3.2.4 已应用实例

- 2026-08-19：issues #0-#5 全部验收通过，`tofix_issue_N.md` 重命名为 `tofix_issue_N_resolved.md`（N=0..5）；issue 文件名移除 `open` 字段（如 `issue_3_postfix_cout_segv_20260817.md`）。

### 3.2.5 各文档用途矩阵与常见违规

每张单只对应一个编号 N；下列文档各司其职，不能互相替代。

| 文档 | 用途 | 谁写 | 何时 |
|------|------|------|------|
| `issue_N_<分类>_<日期>.md` | 发现单：现象、复现（含守卫用例路径）、SPEC 引用、源码证据、根因方向、风险、验收标准 | 审计方 | 发现缺陷时 |
| `tofix_issue_N.md` | 修复单：根因、修复内容、验证记录 | 开发方 | 合入修复时（由发现单 `git mv` 而来或按发现单内容新建） |
| `tofix_issue_N_resolved.md` | 完成文件：验收通过后的重命名形态 | 审计方 | 回归验收通过时 |
| `summary.md` | 唯一索引：每单一行（编号/风险/摘要/状态），状态列权威 | 双方（各自动作后刷新） | 建单、状态变化时 |
| `README.md`（本文档） | 协议、阶段计划与进度总纲 | 审计方维护 | — |

**常见违规清单（均为验收阻塞项）**：

1. **编号冲突**：未查目录与 `summary.md` 就取号，占用他人已用编号（如同一编号出现两个文件）。创建前按 §3.2.1 取号规则数值取最大 + 1。
2. **用字典序取号**：`ls | sort | tail` 的尾部不是最大编号，见 §3.2.1。
3. **形态错配**：发现缺陷时直接创建 `tofix_issue_N.md`——`tofix_*` 是修复记录形态，发现单必须建 `issue_N_<分类>_<日期>.md`。
4. **守卫用例缺位**：issue 单不附已写入仓库的 `tests/<模块>/test_*.al` 路径，或守卫与单分离提交。
5. **summary.md 漏行**：建单/改状态后未同步索引行。
6. **文件名携带状态**：`open`/`tofix`/`resolved` 进入 issue_N 文件名（违反 §3.2.2）。
7. **编号引用进代码或提交信息**：违反 §3.3——单号只存在于 `reviews/` 文档内。

### 3.3 代码注释与提交信息纪律（红蓝共同遵守）

1. **代码注释必须自包含**：`lang/` 与 `tests/` 的注释只承载技术事实与 SPEC 章节引用。**禁止**出现 issue 单编号（`issue #N`）、阶段/批次代号（`stage N`、`Phase N`、`Tier N`、红蓝批次名）或验收过程叙事——这些内容只存在于 `reviews/` 文档中，脱离文档后对读者毫无意义。
2. **git 提交信息必须自包含**：提交标题与正文描述技术内容本身，同样**禁止**上述代号字眼；需要指向过程记录时使用 `reviews/` 下的具体文件路径。
3. 违反处理：按本协议回溯改写（内容 fixup 回引入提交、提交信息经 msg-filter 全量清理），并视为验收阻塞项。

## 4. 阶段产出格式（每阶段结束按此输出）

1. 阶段总结：覆盖模块、高/中/低缺陷数、SPEC 歧义点数
2. 缺陷清单（按风险降序，含编号/分类/SPEC 引用/源码证据/复现用例路径/风险等级/危害）
3. 全套测试用例集合（仓库内路径）
4. 遗留疑问 & SPEC 歧义点
5. 提示：是否进入阶段 X+1

## 5. 进度跟踪

| 阶段 | 状态 | 缺陷数 | 备注 |
|---|---|---|---|
| 1 GC/RC | **已完成（+2026-08-17 收尾强化，2026-08-19 全部验收）** | 高3(已验收)/低1（+parser 附带 高1/中1 已验收） | 见 issues #0 #1 #2 #3 #4 #5 |
| 2 JIT | **#6/#7/#8 全部验收通过** | 致命1(#7)/高2(#6,#8) | 三平台验收 resolved：#6 CLI 短选项等价性通过；#7 guard 测试 7/7 通过（含 M=1000 录制期翻转守卫）；#8 ARM64 status 读取 bug 已修复（116eb75，LDR X16→LDR W16），33/33 JIT 全过，benchmark 正确性全过 |
| 3 Lexer/Parser | **开发方修复完成（2026-09-10），待审计方验收** | 高1/中4/低2（#9–#15 全部 tofix） | 5 个 RED 守卫全部转正（BOM/Unicode/嵌套/NUL/尾点浮点）；7 张 tofix 单 + 新增守卫 8 个 + ut/unicode；AL_PARSE_DEPTH 深度上限、XID 标识符、Tier-2 caret、NUL 安全比较；详见 `../stage3_report.md` 与各 tofix_issue_N.md |
| 4 类型系统 | **已完成（2026-09-10，隔离仓 <checkout>）；开发方修复 + 审计方验收通过（2026-09-11，#16–#23 全部 resolved）** | 中6/中低1/低1（#16–#23，全部 resolved） | 25 新测试（type_annot 23：11 RED + 12 正向；SPEC 同步 2；void 补齐）；歧义 4 项全定论写入 SPEC §3.3.5/§18.4/§18.5；修复提交 037a5959..a730fa35，主套件 763/763；见 `../stage4_report.md` |
| 5 作用域/函数/控制流 | **已完成（2026-09-13）+ 修复验收通过（2026-09-15）+ GC 收尾专项完成（2026-09-15）** | 高3/中2/低4 全部完成；+ #60/#61/#62 resolved（#60 析构器、#61 socket 容器化+注册表、#62 sys strdup 纪律）、#63 resolved（2026-09-16 验收；九类泄漏收尾 + harness ASan-UT 预载缺口：跟踪集合、pcre2 RAII、http marshal/in-flight/errHost 接管、fs 注册表/覆盖孤儿/字面量；Linux 权威验证独立复跑泄漏命中 0、843/845 仅余 2 项既有抖动、SPEC 357/357） | 验收含 rebase 冲突消解（上游 finally 机制 + 归属校验，冗余栈全清）；单轮 838/838 + SPEC 357/357；GC 收尾：LSan 泄漏验证并入 harness 默认判定（698 项 0 泄漏）、#60 析构器修复（基线对照完成）、#61 立单、GCC Release 构建缺口修复（`130dcd2f`） |
| 6 运算符/内置/容器 | **已完成 + 修复验收通过（2026-09-17 审计 / 09-18 三平台补验 / 09-19 开发方修复 / 09-19 审计方验收 #64–#74 完成）** | 高3/中5/低3 全部完成（#73 non-issue 确认） | 25 新测试；修复后 macOS 910/910 双轮 + SPEC 371/371；首轮验收阻塞的 conv_int_str +555% 回归与微漂移经 21a100d8 消除（A/B（新旧构建交替对照）复验：binop_int +1.4%、char_at −0.9%，无确定性回归）；Windows 实机验证 RC=0 + 开发方套件 909/909 + 审计方复验守卫全过（连带修复 LLP64/pty 僵尸/popen 可移植化）；歧义 A1–A10；详见 `../stage6_report.md` §7 |
| 7A 异常/缓存/模块/原生 API | **修复验收通过（2026-09-27 审计方验收，#75–#83 全部 resolved）** | 高1/中2/低-中2/低4（#75–#83 全部 tofix） | 9 张 issue 全部合入（每单一提交，守卫随修复转正）：#75 typed catch 容器/类实例过滤（ ObjectTypeMatchesCatchFilter 镜像 type() 链 + 基类链）、#76 throw 容器字面量、#77 catch function、#78 SPEC 规则 6 定论、#79 未捕获报告去 laundering（原始 ExceptionInfo 直读）、#80 .alc 载荷校验和+fail-fast 反序列化+计数上限（kCacheVersion 按 Owner 规则保持 1）、#81 dump `<<32` 解码、#82 反射五件套过 CheckPrivateAccess（IsInternalObjectAccess 唯一允许表；vars/dir 剔除私有名）、#83 and/or 引导性错误。含连带特性：bytes+bytes 拼接（§9.8.2）。Linux/Windows 手动清单待远程执行 |
| 7B 内置函数/内置模块专项 | **修复验收通过（2026-09-27 审计方验收，#84–#90 完成：resolved；#89 三阶段全部完成 2026-10-01）** | **高1**(#90)/中1/低-中3/低3（#84–#90 全部 tofix；#88 Owner 定论 2026-09-27） | #84 eval/exec 编译失败可捕获 RuntimeError（真根因=解析器悬尾运算符静默丢语句，十个优先级层级全修）+ §18.6 同步；#85 json 消息带位置 + stringify 顶层严格；#87 json int64 原始数字文本保真（cJSON strtod 先行丢精度的结构性修复，marker 替换+位置映射）；#86 int() 与 float() 双侧严格解析（方案 b，"0755"→755，A2 未定义域收尾关闭）；#88 open 别名移除（符号池索引占位 + 调用抛引导 NameError，仅 `import fs`+`fs.open`）；#89 §21.1 工具链一致性文档化 + 中期 status 形态 `SetPendingError`（`08c18fa9`，VM 调用边界内抛出、每线程 api 克隆、JIT 天然不可达原生调用）+ 长期 ABI 稳定窗口成文；#90 TLS 校验默认开启 + verify/caBundle 七动词 + VerifyError + **服务端 TLS**（http.server cert=/key= 仅 https 监听；s_server 与自签 server 双守卫）。基准 53/53 正确性全过（上游已缩小工作负载，绝对值与 baselines.md 不可直接对比）；全套 **1012/1012** + SPEC 379/379 双轮全绿（上游含协程/slice/park 修复批次一并验证） |
| 7.5 协程全流程专项（插入） | **修复验收通过（2026-09-29，#91–#100；2026-09-30，#108–#113 全部 resolved）** | **高2**(#91,#92)+中4(#93–#96)+低4(#97–#100) 全部完成；+ 中1(#108)/中1(#109)/低1(#110) tofix | 开发方 37+ 提交全数处置：#91 主协程 mutex 守卫（all-asleep 检测实现后撤回——假阳性风险，挂死诊断留 watchdog）、#92 assist 循环 RUNNING 停车化（审计期挂死探针转绿）、#93–#94 校验补齐、#95 故障投递双运行时统一（并行形态为权威）+ 内建异常类放开构造、#96 泵包含（残留 #108：单 worker+stress 组合）、#97–#100 全过。守卫转正：11 审计测试解除并行-only gate + 断言收紧；4 平台测试新增（timers/process/fs_paths/console）；Windows 实机三模式全绿（24 语料）；SPEC 无信号抢占差异入 §13.3/§24.3.1/§13.11；断点续跑基建（run.sh+ps1，规则入 AGENTS.md）。**#108–#110 修复批次（59e4a74a+35aa2918）**：#108/#110 同根因（故障分类标记异常路径泄漏 → SliceFaultClassifyGuard RAII 化四驱动点；SystemExit 被泵包含致 rc=1）、#109（yield 停泊与抢占停泊轮转资格分离，main-yield 后单轮 pass 跳过）；macOS 全量 1053/1053 + stress 1039/1039 + SPEC 379/379 ×2 + mem_suite 29/29（两版中间方案经基线对照否决）；Windows 实机三守卫转绿 + SKIP exit(0) rc=0；详见 `reviews/issues/tofix_issue_108..110_resolved.md`。**第二批验收（2026-09-30，c25c3d10）**：#111 楔死修复（所有权规则 c094e749）全量 3 连跑 27 调度轮零楔死 + victim 96/96（**新开 #114**：阀门释放×观察驱动竞窗 double-run abort，parent 0/30 对照）；#112 自引用闭包（ed49509+affa2c65）三变体+语义保持全过；GC 批次改号 #113 验收通过（8/8 消崩，RSS 噪声咨询项一并收敛，tofix 补录）；**新开 #115**（mn_chaos 单worker+stress 饥饿，804e19fb 基线即 2/5，长期既有非批次引入）。台账 `reviews/issues/summary.md`、报告 `reviews/stage75_coro_report.md` §10 | **第三批复核（2026-10-01）**：#116 FreeAccess 交接案定论=无现行缺陷（冻结均为测量伪影，SIGSEGV 属旧构建 GC 已修）；连带修复 93189e56 漏改 SaveStandalone（bundle/自解包损坏，ut_cli 恢复）；vm stdout 监视竞窗加固；探针判据改正（按键响应）；#114/#115 复现驱动已写入仓库。报告 §11 |
| 7.6 未决收尾专项 + 批次审计 | **收尾完成 + 两轮批次审计/验收通过（2026-10-02）** | 收尾 8 单完成（#102–#105/#107/#114/#117 resolved、#89 resolved、#116 non-issue 定论）；**新开 #118**（低-中，#117 审计延伸）+ #115 open 维持 | 未决问题收尾专项（2026-10-01 起，执行者兼任红蓝）：#102–#105/#107/#114/#117 修复验收完成（tofix 档案齐备）；#89 阶段 2 status 形态落地；#116 FreeAccess 交接定论=无现行缺陷（冻结均为测量伪影）。**2026-10-02 开发方批次审计方审计**：6 提交逐 diff 通过——`50045312` EnqueueRunnable 集中化 Dekker 握手（恰一方入队、6 处裸 push_back 站点全安全）、`08c18fa9` SetPendingError（每线程克隆/所有权合规/全入口消费覆盖/JIT 不可达）、`c7d32c3f` co kwargs（本体有效，**新发现 #118** 静态解析遮蔽/重绑定分叉三形态 + spawn 缺参既有缺口，3 RED 守卫已写入仓库）、`f0f97dbb` stdout watch 注销串行化（锁序论证闭合）、`bb81041e` standalone 指纹、`df2a5115` 构建脚本。验证：7 守卫 × 4 模式 28/28；`probe_double_run_hunt` 四模式 × 40 轮 0 命中；聚焦回归 140/140 × 3 模式轮；全量双轮 **1059/1059 ×2** + SPEC **379/379 ×2**；benchmark 53/53 正确性全过 + 批次前后 A/B 六热点噪声级一致（绝对值抬升为机器态，两树同受影响）；#115 探针复跑 2/5 维持 open。**2026-10-02 tests 卫生批次（开发方）**：全量盘点 tests/——import_shadow fixture 树迁入 tests/module/（59 处导入同步，消费测试双模式全绿）、atui_liveness 交接件迁 tests/handover/（reviews 引用同步）、死 fixture simple_import/no_import 删除、52 个 TLS scratch 泄漏目录清除；**立单 #119–#123**：#119 TLS scratch 泄漏修复（test_server_tls try/finally 全路径清理 + if/else 反形守卫，tofix）、#120 delay_server dogfooding 迁移（受阻于 #123，open）、#121 mem_suite Python harness（open，附迁移方案与豁免申请）、**#122 编译器高危：顶层早退守卫假分支 JumpFalse 回填错落至守卫体 return → 模块静默退出假绿**（实施 #119 时当场抓获，`al -c` 字节码证据，守卫 RED）、**#123 http.server 单实例重叠慢 handler 串行化**（3s+3s 错峰实测 5.03s，双实例对照 3.03s 并发正常，spec-ambiguous 待决策，守卫 RED）。聚焦回归 module/cache/http/control_flow 108 项逐一核对（2 失败 = 两枚新 RED 守卫，零意外）。**2026-10-02 修复批次（开发方，"修复所有 open 单"指令）**：**#122 resolved-tofix**（真根因=return-function 拆分的指令流相邻配对启发式误命中——守卫体内 void return + 后续函数定义被交换且 Store 丢失/返回值改写/守卫跳转破坏三重；改 CallStmtHandler AST 相邻性配对（prevStmtNullReturn_/returnSplitPair_ 一次性授权）+ 交换时跳转目标重映射；守卫转绿）；**#118 tofix**（F-1 CompileCo 三道作用域拒绝 + moduleFuncRebindNames_ 15 写入站点；F-2 SpawnCoroFromStack 缺参默认值填补/missing required argument（方法分支同族）；SPEC §13.1 同步；四守卫转绿 + test_co_variants 旧契约行迁移）；#119 tofix 维持（已修待验收）；**#123 open（未修复，深挖后收手）**——vm:debug 现场排查收窄：派发 post 及时入队即处理、handler 协程生成即入队，但 READY 协程排队 ~2s 未被 worker 取走（handler 自报进入时刻=前序完成边界），根因收窄至 M:N 取队/协助拓扑；M:N 为 7.5 楔死高发区不接受盲改，投机泵改动已回退，待协程 id 映射 traced 会话定向定位；#120 维持 blocked-by-#123；#121 维持（平台受限：基于 /proc 的现场排查仅 Linux，Win32 采样需 sys 动词立项）。**验证**：全量双轮 **1065/1064 ×2**（唯一失败 = #123 RED 守卫，零意外；1059+6 新守卫逐一核对）+ benchmark 53 项正确性全过零回归（AL 侧对照 baselines.md 持平或更好）。**2026-10-02 coro 深挖批次（开发方，"修复所有 open 单"指令续）**：**#123 tofix**（真根因反转=hv 服务端单工作线程逐请求同步阻塞〔ctx handler 等 responseReady + setThreadNum(1)〕，与 M:N 调度器无关——vm:debug 的"READY 协程排队"读数为时钟错位误导；修复=非流式请求异步完成〔ctx handler 立即返回 HTTP_STATUS_NEXT，响应由完成路径 HttpHvRespondRequest 写出并接管 req 所有权〕；守卫转绿 + http 40/40 ×3）；**#115 tofix**（定论反转=运行时正确、测试不变量在对抗性调度下不健全——共享 RMW PRNG 合法丢更新后全 worker 收敛同一 op，混合塌缩；现场排查链：失败轮 0.012s + contains 全 hit=true + 快照跨轮一致；修复=op 抽取改每 worker 独立 LCG；探针 2/5 → 0/5 + 默认 ×3）；**#120 tofix**（#123 解除阻塞后重启迁移：delay_server.al + run.sh 就绪探测 + .py 删除；test_http_timeout 四段全过 + 重叠延迟真并发；SPEC 测试头注释英文化过钩子）；**#121 能力缺口闭合**（`sys.processMemory(pid)` 三平台原生动词落地：Linux /proc、macOS proc_pidinfo、Windows PSAPI；套件守卫 + SPEC §12.3.12 表同步；monitor 本体 ALang 移植待 Linux/Windows 验证验证后执行，plot_mem.py 按例外条款豁免）。**终验证**：全量双轮 **1066/1066 ×2 全绿**（1059+7 新守卫/测试逐一核对）+ benchmark 53 项零回归。开发方待审计方验收清单：#118/#119/#120/#122/#123/#115 六张 tofix 。**第二轮（同日午后批次）**：7 单处置——#118（`cb111cf7` 三道作用域拒绝+spawn 元数契约，15+1 写入站点穷举核对+假阳性探针 4/4）、#115（`dd5dc452` 定论反转经严格复核采纳：单 worker 单线程 ≠ 跨协程指令级顺序，微切片 RMW 丢更新属 Go 式合法语义，探针独立复跑 3×0/5）、#119（`4c28433e` scratch 0→0）、#120（`204c3b90` delay_server.al 并入 SPEC）、#122（`93dda20f` AST 相邻配对，守卫 RED→GREEN）、#123（`931db971` 异步完成，守卫转绿）全部 resolved；#121 动词 `sys.processMemory` 落地（`5cc27d5d` 审读通过：Make* 移交路径+抛点转换合规）mem_monitor 迁移未动工维持 open。验证：聚焦回归 268/268 ×2 + stress 168/168；全量双轮 **1066/1066 ×2** 零失败；benchmark 53/53 正确性全过、热点与本机态基线一致无回归。**2026-10-05 测试卫生续（开发方）**：套件不收集探针、看护职责归守卫——scheduler_probes 双驱动（probe_double_run_hunt/probe_chaos_single_stress）与 handover/atui_liveness 交接件移除（等价验证命令写入各单据复现用例节）；`test_co_yieldpark_wedge_repro.al` 更名 `test_co_yieldpark_wedge.al`；#116 活性判据转正为树内守卫 `tests/pty/test_pty_liveness_key_response.al` + fixture `app_liveness.al`（idle 静默 + 每键 bounded 渲染响应断言，FAIL 路径 assert 合规，RED 路径实测 3 FAIL + CheckAll AssertionError）；#114/#115/#116 与 summary 台账路径引用同步；Windows 实机 pty 守卫 7/7 绿|
| 7.7 未决单批次收尾（类簇/调度/判据/平台） | **修复验收通过（2026-10-08/09，兼任红蓝，tofix 档案齐备）** | 类簇高5（#144/#149/#150/#151 + 中1 #145）、调度中2（#148/#140）、判据低-中1（#143）、平台中1（#138）、低1（#142）全部 resolved；**#136 验收完成；#141 open 维持（审计推进）** | 执行者兼任红蓝。**类编译器裸名解析簇**（合并排查、逐单修复提交）：#144（`b50abafd`，`name(list)` 糖四处判定点加属性成员守卫，Inner(Get()) 实参表不再静默丢弃）、#150（`0a8a781d`，成员读取内联的属性名串不再被存量局部判定劫持为 StoreLocal——首版守卫过宽当场被 test_eval_complex/test_forward_ref_top_level 抓获后收窄）、#151（`d508a146`，裸成员读取/接收者属性优先（三实体路径）+ `builtin.<intrinsic>(...)` 逃逸通道，SPEC §7.5.8 同步）、#149（`55f15757`，无模块绑定的未知名在方法内回落隐式 this 动态派发（moduleTopLevelNames_ 守卫），兄弟分支可达）、#145（`8d5d375e`，真局部压过同名属性（读取+复合赋值存储））；类簇聚焦回归 331/331 ×2。**调度**：#148 双修（`50a13899` coordinatorPumping_ 泵窗口 kick + `bfdacb33` 泵前重扫可调度 READY 帧——根因两处叠加：单 worker 推送不 kick 事件环 + round-robin 唤醒「索引已越过」帧后泵吞等待目标唤醒事件；**win-host 实机修复前 5/5 确定性失败 → 修复后 PASS**）、#140（`abccf0c3`，按方向 1 重设计：保留预投喂删 feeder 协程，协程上下文 feedInput 覆盖由 test_co_input_prompt_once 承载）。**判据**：#143（`e0fa885a`，ASan 泄漏判定从 ReservedBytes 页棘轮改为相邻尾四分位 live 下限——ALLOC_TRACE 增发 live 对象数；三伪影 ASan 实测转 PASS（下限 27→21/515→57/4481→4225），真泄漏探针 +48 万对象正确 FAIL；三个候选调优参数实测无效，全部撤销；release mem_suite 29/29）。**平台**：#138（`819ff7ff`，fs.stat/scandir 增 hidden/system （Windows GetFileAttributesExW，POSIX 下始终为 false）+ Win32 ctime/atime；win-host attrib +h 对照探针 PASS-138）、#142（`19ba79ed`，StopEventLoop 以 stopped.exchange 幂等化，err.txt 数万行 ERROR → 0）。**构建断点连带修复**：22 处 CMakeLists GLOB 加 CONFIGURE_DEPENDS（`61c2dc6b`——<checkout> 陈旧 glob 致 crash_dump 符号链接失败，实测自愈）；轻量 UT 链接行补 crash_dump.cc（`8aa03296`）；crash_dump.cc Windows 无守卫包含 dirent.h 致 MSVC 构建断裂（win-host 实测 C1083）→ `_WIN32` 下 no-op 桩 `529f1a35`。**#136 验收**：safepoint_pool UT 五探针复跑全绿 + 全量三轮绿 + benchmark 无回归，tofix 转 resolved。**#141 审计推进**：九个 frame_->type 写点干净；发现真实写者类——FindLoadedName 的模块 attrs 路径可把 FlatHashMap 内部指针交给开放 upvalue，InstStoreUpvalue 的 *stackPtr 写在 attrs Rehash 后即野写（与 #137 签名同族）；修复方向 (c) 待语义定论，单内详录，护栏三件套默认在线。**验证**：全量三轮 **1113/1113 + 1097/1097 + 246/246 全绿** + benchmark AL 列全面持平或更优（baselines.md 2026-10-09 记录）；win-host 聚焦套件 coroutine/class/fs/string 三轮 247+247+153 全绿（bundle 经 win-verify 分支，远端已清理复原）|

| 8 边界/Fuzz | **稳定性强化第一波修复完成（2026-10-10，#163–#166 全完成）+ 新增单 #167/#168/#169（#168/#169 同日修复，#167 open 待根因定位）；#141 写者修复后 soak（长时间压测）复跑通过、完成推进。**2026-10-10 审计方全量审计验收**：33 张 resolved（守卫+对抗探针+全量验证 1130/1114/247+benchmark 带内）、实机复核收尾：#133/#138/#148/#140 复核通过转 resolved，#134（单轮 0/46 不复现）与 #137（Linux TSan）维持 open；3 张维持 open（#141/#146/#167）；新立 #170（MSVC 三连断，`1ff8d2f` 修复）+ #171/#172/#173（win-host W2 全量验证 Windows 面首次运行暴露三单）。流程遗留事项补齐：台账缺行 #124–#133/#146、tofix 档案补建 24 张、issue 状态行对齐、crash 附件清理。报告 `reviews/stage8_report.md`** | 首批 #152–#162 十单完成（2026-10-09）+ 稳定性强化 #163/#164/#165/#166 四单完成（2026-10-10，致命×3 + 高×1）；#168 高（trap 现场排查工具缺陷）同日修复、#169 中（setRawMode 漏 IEXTEN）同日修复；#167 高（mutex FIFO 抖动，既有竞态，open） | **#163 修复 `bebcba6a`**：五条方法分派路径绑定实例闭包 upvalues（FindMethodClosureWithUpvalues O(1) 布局定位 + retainedCallable 锚定）、PushFrame 复位 upvalues、Load/StoreUpvalue 空数组守卫转可捕获错；连带编译器修复类方法体缺 externDeclaredNames/tryDepth/enclosingTries 三函数级边界（方法内 `extern x` 泄漏致外层函数后续读取误编译为模块 LoadGlobal）。**#164 修复 `84ae3685`**：FindLoadedName 分级——帧 vars 源保持别名+弹帧闭合；非帧源（attrs 桶槽位/names 表项）捕获即快照 cell（同帧兄弟闭包经 Frame::captureCells 共享，get/set 互通；跨实例各自快照），attrs 桶指针不再进入开放 upvalue；PushFrame 复位 captureCells；ASan 双向 UAF 消除、#141 写者类消除。**#165 修复 `e193a186`**：RunCoroUntilDone 嵌套泵深度记账（默认 64，AL_CO_WAIT_CHAIN_DEPTH 可调）超限抛可捕获 RuntimeError + lang/common/crash_stack.h 每线程备用信号栈 + SA_ONSTACK（A/B：真溢出 0 字节 stderr → 193 行现场排查输出+dump+64 帧回溯）。**#166 修复 `eda11e7f`**：ParseCallArgs 两处静默出口改响亮 unterminated call 错误（合法续行形态显式验证保持；连带修正 path 两测试文件漏括号——守卫假绿放大器实证）。**#168 修复 `4229ba83`**：trap 保护前存在性核验（槽位全在共享 freelist/quarantine 才 mprotect）+ 共享 freelist 剥离 + trap 模式禁用 cache 分发 + Free 站点始终执行 VerifyPtr；FA soak TRAP=1 从 boot SIGBUS 转 15/15 全绿。**#169 修复 `3e0b6ba5`**：EnableRaw 补清 IEXTEN（^V/^O 不再被 line discipline 吞），pty 守卫真 tty 断言逐字节交付。**新开 #167**（高：mutex 死主 FIFO 交接概率性越序，三方同窗二分证实基线同样复现=既有竞态，守卫即常驻看护）。**#141 完成推进**：写者（#164 链）修复后 fa_pty_soak 15/15（默认护栏组零 bust）；完成标准 (b) 达成（修复前二进制金丝雀捕获毒值 Free 指纹，审计方场景驱动，已随 agent/ 资产清理删除、指纹记录内嵌 #141）；修复树复跑仍现字节错位指针新指纹=独立写者实锤，#141 保持 open 追猎。**性能注记**：#163 分派改动首跑曾致 class_instantiate 472→610（interned-id 解析未受 freeVarNames 门控），`6237d280` 门控后回到基线区间 489/20/215。**验证（2026-10-10 修复后）：全量三轮 1129+1113+247=2489 全绿 + benchmark 53/53 正确性全过** |
| 9 平台复现攻坚 + 竞态问题集中排查（2026-10-15/16，开发方） | **审计方验收完成（2026-10-25/26，见 reviews/stage9_report.md）：14/19 tofix 转正（#137 已 rename resolved）；#199 验收不通过（新立 #206 致命——环收集器轮次安全检查投毒，附已验证一行修复；#204 FULL 裁定预算批量环泄漏）；新立 #205/#207/#208/#209；#201 复现确认、#202 根因结论（环收集器默认化 × O(n²) 岛扫描 × ASan）；纪律项收尾（注释 9 处 + SPEC §24 补录 6 env）；Windows 面被 #209 构建断裂阻塞；#141/#171/#191 维持（待 Windows 主机修复/下游/钉版复跑）** | 高7（#137/#141/#171/#185/#186/#187/#188 全 tofix）+ 高1（#167 归因反转 tofix） | TSan 于 macOS arm64 打通（CMake 验证过时，方案入 `docs/agents/tsan.md`）：下游 5 份 SLABDEAD/UAF 转储逐份符号化归因——115403Z=#188（已修 `2e98a3a6` bytes 常量驻留 + strLen 编译器缺口）、115814Z/120601Z=死对象 unref（fetch_sub 腐坏 freelist）、115557Z/~VM ReleaseAllOpen 与 120013Z/GcMarkRoots=upvalue 池生命周期、014409Z=AdvanceIterator 无守卫读并发 realloc（同批修复）。TSan 追猎四类跨 worker 野写族修复 `ad1d86bc`（懒缓存 rehash UAF/等待槽原子化/容器快路径守卫/现场排查环原子化）+ `a625d3be` #167 归因反转（park 序 ≠ spawn 序，守卫重写 + lock.cc 回收加固）+ `88e46a15` GC native-retained 标志（#171/#187/#188 家族的根因：模块 API LangSlot 移交仅 GcRef 而 sweep 对 unmarked 非字符串对象无视 refcount——native 持有的事件/控件载荷被扫；FA 放大器配方 stress+GC1 从近乎必现到 6/6 干净、SWEEPLIVE 降一个数量级）+ `2835061c` pop-linkage bust 接飞行记录器；**新立 #189**（park 换栈 × 再派发竞窗：hf->stack 换出后帧被再派发，stress+GC1 热窗口 8/8（复现率随机器负载 0-100%，归因 bisect 待同负载）、守卫 RED 已写入仓库 test_co_park_swap_invariant.al）+ **新立 #190**（boot 期 Intern use-after-poison，import 程序 ASan 构建确定性崩：双根因——门控不对称【SealSharedSlot carve 封毒无条件 vs pop 解除被 MemDebugOn 门控，AL_MEM_DEBUG=0 必崩】+ `::mmap` 绕过拦截器继承陈旧 shadow；修复 `aa1687f0`+门控对称化，单内复现表全绿）。验证：TSan FA boot 7 warnings+SIGSEGV → 0；safepoint_pool UT 全 TSan 0 race；#137 验证矩阵（n=1×8/churn（反复创建并丢弃对象）×3）干净；#172 TRAP soak 15/15、#176 fs_finalize stress 5/5 本机不复现；全量套件 1148/1126/249 全绿 + benchmark 54/54 正确性全过无回归 |
| 审计轮（2026-11-07，全问题单修复验收 + 两周提交审计） | **完成（29 张 tofix 全部完成 resolved：A 组 22 张本机守卫终验、B 组 7 张平台受限按代码审阅验收；台账归一清零三处编号冲突；两周 378 提交审计新立 #272–#275 四单）** | 新立：中2（#272 弱容器算子面 RED / #273 wg×故障楔死 spec-ambiguous）+ 低-中2（#274 lsp 助手计长 / #275 类体空初始化器静默 RED·既有） | 聚焦验证：gc 56/56×5、coroutine 174/174×4、eventloop+socket 25/25×4、class+parser 79/79×3、lexer/error/exception/jit 192/192×3、os/functions 76/76×3、lsp 19/19×3、mem_suite 29/29。台账归一：#266 lsp 单重编 #270、app_kernel 大帧双单并档入 #262、socket teardown 单重编 #271（#240 归还 watchdog 诊断面单并补建对应的仓库内单据文件）、#266(full)/#268/#269 台账补录、#224/#231/#233/#234/#239 状态行同步 + tofix 档案 6 张补建、#137 状态行对齐。提交审计：GC 族模式矩阵四形态一致 + 弱引用注册表锁序审读闭合 + M:N churn 3×24000 零异常 + 38788633 论证成立；LSP 族增量同步界检审读通过 + 服务端 CJK 字节级探针绿（缺陷在测试助手计长）；前端容器化恢复路径 CLI 门控确认 + malformed 电池 10/10 优雅报错；发现 #275 经基线工作树对照定论既有。观察项 O-1（env fail-fast 走 SIGABRT+转储）/O-2（var 引导报错 DX）/O-3（越界 change 静默 skip）见报告。裁定：平台受限单代码审阅验收、聚焦套件制、冲突立即改号。报告 `reviews/audit_report_20261107.md` |
| 审计轮（2026-11-11，11-08 修复批验收 + 平台/下游受限单收尾 + 新面发现） | **完成（7 张验收完成 resolved：#272/#273/#274/#275/#277 + 补验 #190 + #240 复核；#191 台账对齐；#221 维持 open 加佐证；#187 维持 tofix 待下游；新立 #281）** | 新立：中1（#281 exception_churn 抛出值跨模式未回收 + mem_suite 判据短 span 盲区，A/B 定论既有 ≤11-08 验证树） | 守卫终验：weak 容器/SPEC wg/CJK 帧/空 RHS/fs 共享冲突五守卫全过（#277 POSIX 臂本机 + Windows 臂代码审阅裁定，win-host 断言补录遗留）；#190 本机 ASan 全矩阵（import boot 8/8 + 1 交互 2/2 + 缓存守卫 + module 类目 36/36×3）；#240 守卫 3/3×2 会话确认开发方 dump 证据。验证：聚焦 16 类目 + SPEC 双轮 754/754×2 + GC 轮 57/57（ASan 加严）全绿；benchmark release 重跑对照 baselines.md 全部持平或更优（下标热路径 #272 分支零可测成本）；mem_suite 18/19（exception_churn FAIL_BUDGET = #281 面暴露）。#278（11-10 批）验收记录完备抽验通过；11-08 后实现提交（pty 双模式 #280/AL_MODULE_PATH 多路径/PushFrame 重分配 #262/lsp watcher×2/Windows 桩/re.subn）配套守卫+SPEC 逐一核验全过。过程发现：`build.sh -i` 不翻转 ASan 开关（恢复 release 须全量构建），已记判据/基建项。报告 `reviews/audit_report_20261111.md` |
| 审计轮（2026-11-20，全部问题单修复情况审计 + 11-16 后实现批次审计 + 三平台验证重修） | **完成（验收完成 3 张：#291 已修未录补录 resolved、#288 ASan 三类目全绿完成确认、#296 closed invalid 误诊；台账补行 #293–#299；开放单复验 #285 10/10、#221 8/8、#268 形态恒定、#264 Linux 主机 扩面；新立 #300–#310 十单 + #277 实机重开；验证：worktree 全量 + ASan gc 六轮 + Linux 主机/Windows 主机聚焦 + benchmark）** | 新立：**高3**（#300 三平台构建断裂【gcc×2+MSVC×1，审计方代修实机验证】/ #302 安全标志错位 fail-open / #305 cycle 模式 DiagRound 空指针 SIGSEGV 双平台）+ 中6（#301/#303/#306/#308/#309 + #277 重开）+ 低-中2（#304/#310 closed non-issue） | P0 远程验证（用户指令优先）：Windows 主机自 11-14、Linux 主机 自 11-04 未验证——**三平台构建面全部断裂被抓获**（capability 批次平台宏切分 ×2 + MSVC C++20 u8string ×1），审计方按 #170/#209 先例代修并实机 rc=0；capability 攻击面矩阵 7/7+6/6+3/3 全过；诊断大改版唯一漂移 = did-you-mean 打破 NameError 消息钉（已前缀化同步转绿）；canary 守卫 Windows 可移植性三连修（CRLF/字面量漂移教训/路径分隔符）双平台转绿；开发方 11-20 在途改动经 worktree 纯净树隔离；#302 标志错位被审计方三次自踩（fail-open 危害实证）。报告 `reviews/audit_report_20261120.md` |
| 审计轮（2026-11-16，全部问题单修复情况审计 + 11-11 后实现提交审计） | **完成（验收完成 2 张：#282 高危单「已修未录」完成 resolved、#287 关单文件层补建 resolved；#285 open 补录；31 张 resolved 票状态行/表行台账对齐；11-11..11-16 共 71 提交审计：#281/#283/#284/#286 四张关单验收记录完备、守卫 ASan 直跑全过，GC 拆分/显式 collect/canary/记账专项与 socket/pty/http 修复批次逐 diff 审读；ASan 聚焦验证暴露 gc 系列五张新单：#288 双 sanitizer 运行时实例（logging/http/socket 三类目在 ASan 无可运行环境，机制本体 fab392bd 11-03）/ #289 弱容器包装提前释放（test_gc_weak_containers ASan 3/3 确定性 UAP，11-11 ×5 绿→窗口回归）/ #290 rcAudit 审计游走读封毒内存（新工具 c47df13c 首次 ASan 暴露）/ #291 resume_free UT 桩缺 SetAttr（68a33f5e 连带）/ #292 Full-Forensics 轮 8 项 480s 超时族（SWEEPKEEP 不可达持有者岛不收敛 + mem_suite 双 FAIL_BUDGET 同签名，f57d8f28 前后双测量定论）；#289/#290 工具卫生面开发方当日完成 `f57d8f28` 并经审计方验收（weak_containers 转绿 + wrapper_map_ownership/container_stress 新守卫 rc=0；rcAudit 游走封毒探测，strict 断言转 committed expected-red）** | 新立：高1（#289 窗口回归，当日完成）+ 中2（#290 工具 ASan 卫生 partial / #288 打包运行时实例）+ 低1（#291 测试桩）+ 中1（#292 收敛专项）；台账修正：#282 状态行+档案补建、#287 票文件补建（issue_287_open.md 命名违规还原）+ archive 陈旧 issue_100 引用改指 issue_286、tofix_issue_281/289_resolved.md 补建、summary #190 表行 resolved、#25 偏差注记 | 验证：六守卫 ASan 直跑 rc=0；聚焦 13 类目 + SPEC/UT/mem 子套件 ASan 七模式轮全量跑完（~310 失败归 #288 环境面，实质缺陷面 = #289/#290/#291 + Full-Forensics 族）；fix 后 --only gc 六模式轮复验 71-72/72 ×5（唯一红 = rc_audit committed expected-red）+ Full-Forensics 64/72 维持；open 台账终态 = #134 #172 #177 #178 #187(tofix) #201 #218 #221 #241 #253 #268 #285 #288 #290(partial) #291 #292。报告 `reviews/audit_report_20261116.md` |
| 审计轮（2026-11-25，11-23..11-25 修复批次全量审计 + #323 回归验收 + 台账归一） | **完成（#323 验收通过转 resolved；新立 #324–#331 八张【高3/中4/低-中1】，5 枚 RED 守卫已写入仓库；summary 主表补齐 #300–#323 缺行 24 行 + 本轮 8 行，#307 编号空洞注记；开发方自验收单复核：#301/#303/#304 复验绿成立、#295/#293 批反证开出 #324/#325 两张高危回归）** | 新立：**高3**（#324 JIT float 下标编译路径覆写 index IR 寄存器→循环携带下标局部污染回帧，实测崩溃+静默错值双形态 / #325 full 模式 method-finalize 提取保留同轮已释放伙伴属性槽→drain 必崩 dead-object bust / #326 `--permission --no-eval` 组合静默解除整个能力门 fail-open，实测组合放行）+ 中4（#327 AL_OPTIONS 拒绝白名单宣称的 `--max-*`/`--capability-scan` 自断通道 / #329 deferred-destroy 代际读先于 ASan 探针（腰带自身 fault）/ #330 DA1 应答出锁句柄 use-after-close 复用竞窗 / #331 Windows worker 栈 1MB→wait-chain 下限死码+注释互斥）+ 低-中1（#328 `--help` 无值授权形态吞脚本路径） | 三张高危均为修复批次自身引入回归，开发方守卫盲区同源（常量下标/单对象/单标志形态）；#323 验收证据：守卫 3/3 + coroutine,eventloop 聚焦 179/179×4 零失败；卫生移交（`(void)bound` 违硬规、SPEC_en 缺 AL_OPTIONS、churn fixture 全平台独立收集、观察项 O-1/O-2/O-3）；历史批次两处「未验证即提交」构建断裂实录（80cd08f08 不可编译 13 分钟、5c76fc4fb 断 Linux 一天）；Linux 复验腿部分完成（#323 SKIP 臂 rc=0），#324/#325 x86 腿被宿主 libssl-dev 缺失阻塞顺延（O-4：开发方 11-25 跨平台证据独立复现性缺口）。报告 `reviews/audit_report_20261125.md` |
| 开发批（2026-11-27，新发现高危修复 + 未决单处置） | **修复完成，待审计方验收**：#332/#333 + #324–#331 全部 tofix；守卫转绿，tofix 档案、summary 表行、SPEC_en 同步 | #332/#333 高2；#324/#325/#326 高；#327/#329/#330/#331 中；#328 低-中 | 详见 `reviews/issues/summary.md` 各单行与 tofix 档案。要点：#332/#333 树操作链接根拒绝与 `fs.open` mode 分类；#324 录制器 consumed-ref 中止 + 两后端下界守卫 + x86 共享 stub 压栈顺序；#325 finalize 队列伙伴清槽、队列 mark root、depth-0 base frame、generation 配对；#326 姿态标志跟踪修复 `--permission --no-eval` fail-open；#327 AL_OPTIONS 预算单点绑定、移除 `--capability-scan`；#329 先影子探针后代际读；#331 Windows 真实栈界下限；#330 DA1 句柄副本；#328 帮助文案对齐空值 `=` 契约。验证：release gc 73/73×6、jit 68/68×3、cli 6/6×3；ASan 守卫与 FULL 采样干净。跨平台：Windows x64 实机复跑通过（#324/#325/#326/#327/#328/#330/#331）；Linux 构建主机 x86_64 腿被宿主 libssl-dev 缺失阻塞 |
| 审计轮（2026-12-19，全部问题单修复验收 + 12-10 后实现批次审计 + 新缺陷挖掘） | **验收轮完成（32 张 tofix 转 resolved，4 张验收不通过维持 tofix 各立新单）；新立 #518–#542 共 25 单（致命1/高6/中高5/中5/中低低8），27 张守卫入库全部实测确认为 RED 或绿色回归钉；#344–#431 约 230 项发现逐项对抗复探完成；TSan 靶向 8 守卫×4 零报告 + TSan mem-suite 全 PASS；ASan 聚焦 1751 通过零分配器错误；两份独立审读对 finalize 排空 UAF 的交叉指控经插桩实测推翻（400/400 pre-drop rc=2）** | 新立：致命1（#518 JIT this-store 槽位污染：假 TypeError/SIGSEGV 双形态）+ 高6（#519 异常重放双份副作用 / #520 跨协程重绑重放旧值 / #521 fs.watch 合并窗口丢写·#507 阻塞 / #522 exit handler spawn SIGSEGV / #523 环拒绝误伤·#487 阻塞 / #524 匿名自引用环滞留·#487 阻塞）+ 中高5（#525 孤儿值丢失·#476 阻塞 / #526 循环体函数定义 / #527 stress 取消阀 / #528 http handler 体 NUL / #529 walk 滞留爬坡）+ 中5（#530 弱解包不对称·#501 阻塞 / #531/#532 reload / #533 {1:int} 胶水 / #534 .alc-only 继承回退）+ 低-中8（#535–#542）；报告 `reviews/audit_report_20261219.md` |
| 开发批（2026-11-30，fs.stat 时间戳精度） | **修复完成，待审计方验收**：#343 tofix；守卫转绿，tofix 档案、summary 表行与 SPEC 同步 | 中1（#343） | #343 `fs.stat` 的 `mtime`/`ctime`/`atime` 由整秒改为秒加纳秒的浮点值（POSIX `st_mtim`/`st_ctim`/`st_atim`，Windows Win32 FILETIME）；回归 `tests/fs/test_fs_stat_mtime_fractional.al` 转绿；`--only fs` 三轮各 43 项全绿；`copyFile` preserveMeta 的 mtime 等值守卫保持通过 |
| 开发批（2026-12-22/24，协程/错误报告/平台修复批 + 变基后的三平台复验） | **修复完成，待审计方验收**：#481/#445/#551/#553/#555/#556/#560/#568/#569 tofix；open：#552（ASan 构建模式的 GC 根毒化家族）、#554（Linux 并行连接瞬态，重试护栏已落库）、#561（Windows Forced-Parallel 翻转守卫）、#563（Windows 强并行下读取已释放字符串对象的崩溃）；#241/#458/#263 推进（诊断守卫、验收材料、Windows 计时精度实测成立）；新立 #552–#556、#560–#563 | 高2（#445/#551）+ 中4（#481/#552/#553/#555）+ 低1（#554）；后续 高2（#556/#563）+ 中2（#560/#562）+ 低-中1（#561） | **#445**（`HeapFrame::sliceFinishing` DONE 窗口防重入：M:N 并行下重复出队者 FinishCoro 提前释放 runner 正在写的帧；ASan 复现 30 连跑干净 + Release coroutine/gc 1522/1522）；**#481**（http ctx reclaim-once + 等待标志原子化 + handover 浸泡件）；**#551**（父类调用按定义模块解析：别名表 + `模块\x1f类` 键 + `FindClassInModuleRange` 区间扫描，同名守卫三轮转绿，class+cache 全绿）；**#555**（超参 TypeError 报头携带调用点：切帧前连文件名捕获，error 三轮 96/96×3）；**#263**（Windows TimerResolutionGuard timeBeginPeriod(1)）；**time** Windows pre-1970 civil 回退 + MSVC 前置声明；**#552**（ASan 模式 GC 根毒化家族立案，基线对照定论既有）；**#553**（chunkCb 嵌套阻塞守卫静默放行：根因是 http drain 违反嵌套调用的 pending 契约，回调抛出的错误被后续调用清空；drain 以 void 结果识别失效回调并中止流，错误保留到原生调用边界逐字上抛，取证插桩随修复移除）；**#554**（Linux 并行 connect 瞬态立案 + 有界重试，五连败升级记录已落库）；**#241**（LoadAttr 非对象接收者 `[LOADATTR-DIAG]` 守卫）；**#458**（验收材料汇编）；slab cancel 守卫确定性化（33ms/读者投递节奏实测，park 预算 20 周期，六中断全断言）；resume_free UT 用 OsAsyncContextNew（Linux 分配失配）；fs copytree 错误归属守卫 Windows 臂（FileExistsError）；baselines 记录（`844d48c03`）；**#556**（verification-runtime 批次的跨平台构建断裂：Windows 调用点与七处字符串实参、Linux argp 重复 case）；**#560**（同批次在 Windows 的 cli 守卫按平台改写重定向后通过，两个 fork 驱动的 UT 在 Windows 列入 POSIX-only 跳过）；**#562**（结构化事件内嵌字符串的完整 JSON 转义：VM 与原生模块各保留一份实现，含控制字符的被拒绝路径、shell 命令行与 revoke 资源名原样往返）。验证（终态，2026-12-24）：本批提交已变基到 verification-runtime 批次之上，变基前的提交号对应关系为 a1f39fd91→eebc04960、95bc423c2→0187e96f4、a15ed09e7→d6911c401、26b0f3779→7cbe48ceb、cbf88fac7→9702f4031、4185eecbe→f42f18009、b40a79cea→da2872313。macOS：变基前的树（对应 `f42f18009`）8 类目 597/597 × 3 模式 + stress 304/304 + GC 三轮 91/91；变基后的树 `da2872313` 上 http、exception、cli、safety、time 五类目 145/145 × 3 模式 + stress 72/72。Linux：树 `da2872313` 全量轮七个模式轮全绿（1765、1728、1727、337、94、94、94，SPEC 473/473），此前挂死的两个确定性时钟守卫通过；树 `8b577d2a6` 全量轮七个模式轮全绿（1766、1729、1728、337、94、94、94）。Windows：树 `8b577d2a6` 全量轮 SPEC 473/473 × 3 模式轮，cli 守卫与 chunkCb 守卫全部通过；该轮余留 mem_suite 判负（#510）与 Forced-Parallel 轮的一次崩溃（#563）。Windows 计时粒度实测修复成立（1ms→1.34ms）；#481 浸泡 Linux 2000 对全绿。2026-12-24 第二次变基（上游 strftime 修复与平台复验批次之上，事件单重编号为 #569，重复的平台修复以上游合入为准）后的终态轮：Linux 七个模式轮全绿（1772、1735、1734、344、94、94、94，SPEC 473/473）；Windows 构建 RC=0、SPEC 473/473 × 3 模式轮、三模式轮 1734/1734 全绿、主轮 1766/1767 （唯一失败 mem_suite 归 #510）；shutdown 顺序守卫（夹具二进制追加 + 守卫 CRLF 归一双保险）、事件转义守卫、strftime 多字节守卫在两平台全绿，本轮无强并行崩溃与模式翻转 |
| 审计轮（2026-12-30，全部问题单修复验收 + 台账归一 + 新缺陷挖掘） | **完成（96 张待验收单：80 张验收通过转 resolved，11 张验收不通过维持 tofix，5 张本轮没能完成验收维持 tofix）；新立 #583–#593 共 11 单（高3/中4/低中1/中低1/低2），10 张新守卫入库并确认为 RED；三张高风险新单是 Windows 构建断裂、cycle 模式显式回收不工作、JSON 解析器拒绝合法文档** | 新立：高3（#583 HEAD 在 Windows 上无法构建 / #584 `AL_GC_MODE=cycle` 下显式 `gc.collect("cycle")` 释放 0 个对象 / #593 vendored cJSON 1.7.18 对嵌套对象之后还有键的合法文档解析失败，沙箱策略与 `json.parse` 同时受影响）+ 中4（#585 直接调用指令帧复用不关闭开上值 / #586 类方法体互捕获环未拒绝 / #587 多赋值目标匿名环泄漏 / #591 字符串与下标切片非整数边界静默）+ 低中1（#592 filter 真值表）+ 中低1（#588 eval 代码串 NUL 截断）+ 低2（#589 未捕获失败导入的退出处理器 / #590 clear 不脱离观察器，spec-ambiguous） | 验证：macOS release 守卫四模式矩阵 + ASan 26 守卫 × 三模式零报告 + 内存套件 30/30；Linux 聚焦套件 33 类目 + UT 轮，唯一失败是 #593 引起的沙箱 pty 守卫；Windows 在两处临时改动的构建下直跑 24 项守卫，套件停在 stress 模式的观察器回调用例（#545）。未做：实现提交分簇审读、全量套件完整轮、Linux ASan/TSan。台账：#582 补建修复单，#563 三份原始日志移除，#177 复现资产迁入 `tests/handover/`。报告 `reviews/audit_report_20261230.md` |
| 开发批（2026-12-30/31，审计报告 2026-12-30 的驳回单与未验收单处置 + 三平台套件轮与 ThreadSanitizer 轮新发现） | **修复完成，待审计方验收**：审计报告 2026-12-30 的 11 张验收不通过单与 5 张未验收单全部处置；新立 #594–#610 共 17 单（中6/低中2/低9），守卫与修复单齐备 | 新立：中6（#594 Windows 可执行名称规则 / #599 select 交接值 / #601 流式 http.post 漏分片 / #604 原生模块接口所有权 / #606 协程完成路径所有权窗口 / #609 Code 运行时缓存无同步发布）+ 低中2（#605 unixConnect 停泊结果 / #607 arm64 重做桩分支）+ 低9（#595、#596、#597、#598、#600、#602、#603、#608、#610） | 驳回单的文档与测试基建阻塞项补齐（#293、#442、#534、#403、#549、#487、#573、#574）；#583–#593 当天修复；平台证据补齐：#545（Windows stress 轮 3 次运行 7 秒内结束）、#178（四个 Windows 专属用例）、#512/#575（Windows 强制并行 5 轮 72/72）、#581（提升权限交互任务 `withheld=0 granted=1`）、#494（Linux ASan 判据轮）；#218 根因在单元测试的结果槽位释放顺序。#609：Linux ThreadSanitizer 轮发现 `Code` 的五个惰性缓存以普通读写发布，修复为原子发布，守卫 `tests/class/test_class_shared_cache_parallel_first_use.al` 由 ThreadSanitizer 判负转为通过。#610：`test_co_intrinsic_direct` 第 9 项改为启动读协程之前投喂。验证：三平台 release 全量套件、Linux TSan/ASan 轮、macOS ASan 轮，数字见 `docs/agents/baselines.md` 与各 `tofix_issue_N.md` |

## 阶段报告索引

- **修复批次（2026-10-26，开发方，按风险序处置移交队列）**：#206+#202 同提交 `80dbc6f9`（GcUnrefImpl 幸存者清除投机标记——守卫 lastLive 331462→59、每轮 freedTotal 全非零；CycleRound isSnapshot/inIsland 改哈希集合——111k 岛 mark 2.3s→85ms）；#204 提交 `acbf789f`（FULL 裁定改批量反边闭包：一次 O(heap) 反边遍历 + 内存逐连通分量，删除 64 扫描预算/深度/扇入三上限；仅确证 KeepAlive 缓存、Ambiguous 下轮重裁；首宽限岛扫描 bounded/round；mem_monitor <2s 跳过附轮次普查注记 + GcStatsTrace 按 SPEC 契约单独生效——key_member freed 0→267k/轮、mem_suite 29/29、全量 4 轮 1196+1173+261+43 全绿）；#208 提交 `82bbfc4d`（SnapshotNativeWaitContext 注册表锁一致性快照，重放读者 M1→M0 嵌套 + park.cc 无锁裸读同族面；Linux TSan 判据待实机补录）；#205 提交 `db263091`（REFREC 深帧捕获改 backtrace 展开器 + RA(0) 锚定，Linux release AL_MEM_DEBUG=1 rc=0）；#209 提交 `683b4c97`（pthread_self ×3 → GetTidStr、MnWorkerTrampoline 对称守卫、gc_children optional 三目 C2280（ContainerGuard 补移交式移动构造）、crash_dump Windows 桩补 SafeReadQword（SEH 实现）/InstallEmbeddedForensics——Windows 实机 MSVC configure+build rc=0 + mn_chaos/dedup 冒烟 PASS）。**新立 #211**（M1 Linux 解释执行 22× 崩溃：10M 裸循环 12.5s vs M4 0.56s，gcc 15.2 代码生成首要嫌疑，benchmark 自止 rc=124、watchdog 预算被穿透——M1 时长敏感验证暂不可信）；#210 补充 RELEASE 面 OVERUNREF echo 证据（control/basic 各 1 次，macOS 零）；#207 维持 open。远端验证按规程执行（patch 传输 + 验证后恢复干净；Linux mem_suite 因 #211 中止于 watchdog 交互面，LSan 权威验证待 #211 处置后补跑）

- **修复批次（2026-10-28，开发方，队列：#213 → #214 → #212 → #215 → #216 + D 类三单 + 台账审计）**：
  **#213** 提交（探针读 AnnotateIgnoreReadsBegin/End 作用域注记（tsan_annotate.h；gcc libtsan 无 __tsan_read_ignore，链接失败后改双端导出对）+ `GcHeader::marked` 原子化（13 站点，relaxed，布局不变）；**基线 090146ee TSan 对照 = 整族既有缺陷**（15/10/2 ≈ 审计方 HEAD 轮均值；聚类归并：探针 22/27 设计即有损、CoroUnblock 面 = #208 已修旧基线呈现、marked 静态审计）；HEAD 9 轮全绿 rc=0 零报告）；**#214** 提交（抢占通道改 per-executor 原子标志 asyncPreempt_：SignalAll 全平台置位全注册 exec + sysmon targeted 标志化 + watchdog 门移除（POSIX 保留 SIGURG 作 EINTR 唤醒）；run.ps1 三实战认定——per-UT 超时（TIMEOUT verdict + 外科 stop）、死驱动控制台流重定向、ExitCode cmd 脚本包装（Start-Process 属性跨主机不可靠）；新 UT async_preempt 三探针 POSIX 3/3）；**#212** 提交（alg 重入真根因 = StartGraph 第二次走 HasGraph→RunGraph 重放首轮图（参数节点为标量 Slot 重解释伪张量/已死宿主缓冲）→ 嵌入重入整体丢弃图执行器逐调用重建；check_api.py 增 C-API compile×1+call×3 金丝雀 + @alg/@jit 流）；**#215** 提交（iswritable Windows SKIP；scandir_denied FS 感知跳过 + 预清理 chmod 门控——Windows 主机 fs 384/384 收尾 #210 夹具面）；**#216** 提交（ConstantAggregate 共享树 + BuildConstDefaultTree + ConvertConstAggregate 逐调用新值物化 + 两段生命周期固定（缓存加载嵌套串悬垂 = fprintf 时序翻转的 UAF 实证）+ .alc 往返 + SPEC §6.2.1 + 测试 3 件）。**D 类**：#189 完成语义统一（CoroutineStackExhausted 三出口点 + test_co_root_shell_complete 守卫；state_pins stress flake 经 A/B 定论为既有（AB 树 3/20），谓词按 SPEC 13.2.7 状态空间修正 0/20）；#183 record-vs-keystroke 协议（DrainConsoleRecords 返回推送判定、四分支 produced 许可、忙路径 stdin 臂移除 POSIX 门；Windows 主机 pty 全绿含 liveness 契约）；#176 fs_finalize 面随 GC 批次消失（观察收敛，A/B 待确认）。**Windows 主机批次腿**：UT 段全绿（conpty 预算标记 60s、async_preempt/safepoint_pool Windows SKIP）；**新立 #218**（async_preempt Windows 事件环 DispatchFiringTimers AV，WER dump + /MAP 符号化）、**#222**（safepoint_pool DRAIN-DEAD bust——#214 抢占修复揭示的下一层：pendingDataReleases_ 过早自由，type 复用垃圾）、**#220**（mem_suite FAIL_LEAK 判据面——引文下降样本 + 面孔轮间漂移，#143 判据域嫌疑；#176 同会话 A/B）。**台账审计**：#201 补行 + 附件删除（证据内联化 + 路径中立化）、#216/#201 缺行补录、五单代为 rename _resolved（191/204/205/206/208）、#207 三面完成证据入行、#189b FA SLABDEAD 按 #191 收尾定论。**验证**：本地全量套件多轮（合并树三项失败均属并行任务在途域：其新守卫自红 + os.spawn WIP + resume_free 经正确构建 13 用例全绿排除）+ benchmark 53/53 gc_pause 166ms 带内 + Linux TSan 9 轮 + Windows 实机矩阵。提交线含并行任务交织提交（模块命名空间 UAF 批次），本批范围以各 tofix 单为准。

- **修复批次（2026-11-08，开发方，「解决所有未解决问题单」指令）**：未决单盘点后本机可修面全数处置，逐单提交：`57f32af7` #272 弱容器算子面（下标读写走方法桥 + WeakSet for-in 升级产出，守卫转绿）；`21f1ddc1` #275 提交后空 RHS 硬错误（三形态统一 RejectEmptyAssignRhs，专属下游诊断形态不并入，`x = = 5` 钉同步 + lsp fixture 迁移，守卫转绿）；`671645e5` #274 lsp 助手 Content-Length byteLen 计长 + CJK 守卫迁回 req/notify 通道；`bcb6c90f` #273 wg 故障×计数 spec-ambiguous 选定方案 1（SPEC §14.10 契约 + SPEC 契约测试，否决自动释放）；`0d5a46cd` #277 fs Windows 共享冲突映射新 FileInUseError（OSError 子类，Win32 错误身份 thread_local 保留，双平台守卫，Windows 臂终验待实机）；#240 静机复验不复现（守卫 3/3 + 子进程独立 rc=134 barrier-straggler dump，11-01 观察被中期批次消除，待审计方复核）。平台受限单（#134/#172/#177 实机面/#178/#201/#218/#262/#279）与复现待重建单（#241）、设计项（#253）不在本批范围；#221 ASan 复现采样随批执行（见 summary 2026-11-08 节）。台账：五张 tofix 单据文件写入仓库 + issue 状态行刷新 + summary 批次节；验证聚焦六轮 618×3+175+57+57 全绿。

- **阶段 1（GC/RC）**：完成 2026-08-16。新增 10 个 GC 测试全过（release + ASan 0 错误）；附带发现 2 个 parser 缺陷（Issue 0/1），复现用例已保存到 `tests/operators/test_literal_receiver_method.al`、`test_literal_subscript.al`（当前预期失败，作为修复守卫）。mem_suite 的 VmRSS 监控为 Linux 专属，macOS 无法运行。
- **阶段 1 收尾强化（2026-08-17）**：mem_suite 8 个新增用例（cycle_string_leaves / deep_return_forest / upvalue_cycle / intern_key_escape / exception_rethrow / rc_intrinsic_churn / string_join / flatattrs_growth）全部通过（28/28），exception_churn 扩到 30 万次迭代。对应阶段 1 测试目标「GC 在异常路径触发」「循环引用」「闭包 upvalue」「TempRoots 覆盖」等的强化验证。
  - **Issue #2**（高，异常×协程 slice 边界）：裸 rethrow 循环崩溃定位为 `RunCoroSlice` 在 100 指令 slice 边界 `thrownValue_` 状态丢失 → catch 变量变 Invalid。根因+修复补丁（持久化到 HeapFrame）已附 issue，回归 `tests/exception/test_rethrow_loop.al`。
  - **Issue #3**（高，parser 附带发现）：后缀 `<:`（`expr <:`）触发编译器 SEGV（null value 未防御）。根因+修复补丁已附 issue，回归 `tests/error/test_postfix_cout_reject.al`。
  - **Issue #4**（低，附带发现）：`.len()` 方法调用报误导错误。回归 `tests/error/test_array_method_len_call.al`。
  - **Issue #5**（高，v0.2 并行改动回归）：`str.rFind` 传参错误导致永远返回 -1，连锁破坏 logging 层级 + SPEC find/naming/builtin 共 5 个测试。根因+修复补丁已附 issue。
  - 审计方按指示未改动 ALang 实现（避免与开发者并行 v0.2 Unicode 特性冲突），修复补丁附 issue 单供开发者合入。验证（含临时修复）：完整测试 405/407（仅 Issue 0/1 预期失败），mem_suite 28/28，benchmark 无回归，ASan 0 内存错误。当前（实现已回退）完整测试 399/407：额外失败为守卫测试（Issue 2/3）与 Issue #5 的 5 个症状，均为预期，待开发者合入修复后转正。
- **验收（2026-08-19）**：开发者合入全部修复（`5c9940ca` 字面量后缀统一 / `40a101c2` 后缀 `<:` 防御 / `0f65b621` thrownValue 跨 slice 持久化 / `b0e2e51e`+`1f9a513d` len 属性提示 / `fe98a23` 协程 yield 边界）。报告者回归验收全部转正：主套件 408/409、SPEC 298/298、单元测试 46/46、Cache 全 PASS。mem_suite 24/28 + 4 个 FAIL_LEAK 经 **ASan 验证 0 泄漏错误**，判定为 macOS VmRSS 监控误判（与 CLAUDE.md「VmRSS 监控为 Linux 专属」一致），非真实回归。6 个 issue 全部 **resolved**（见 `summary.md` 验收表）。
- **阶段 2（JIT）进行中（2026-08-19）**：基线 tests/run.sh 408/409 + benchmark 记录。新增 16 个 JIT 测试（P0×10 + P1×6）已保存到 `tests/jit/test_*.al`，本机 macOS arm64（Apple M4）验证：15 个 JIT/解释器一致 PASS，`test_guard_type_fail.al` 暴露 Issue #7（`.expected` 标记 `// EXIT_CODE=1` 为预期失败守卫）。完整回归 424/425（仅 gc/mem_suite 已知 macOS VmRSS 误判）。跨平台 TODO 文档已保存到 `reviews/stage2_jit/cross_platform_todo_linux.md` + `cross_platform_todo_windows.md`（含寄存器池差异 RWX mmap/SELinux/VirtualAlloc+FlushInstructionCache 等风险点，待用户在 Linux/Windows 执行）。
  - **Issue #6**（高，CLI 选项解析）：短选项 `-j=disable` 未剥离前导 `=` → argp 传入 `=disable` → `strcmp` 不匹配 → JIT 实际未禁用。`-r=disable`/`-b=disable` 同模式受影响。根因+修复补丁（剥离前导 `=`）已附 issue。此 bug 曾导致审计方误判 Issue #7 为「解释器 bug」。
  - **Issue #7**（**致命**，JIT 正确性）：`GUARD_CMP` IR 节点未在分支条件翻转时 side-exit → 循环内 `if` body 被永久跳过（`--jit-dump` 定位到 `[5] GUARD_CMP i==M exitId` 节点失效）；翻转点恰为录制迭代（M=1000=kHotThreshold）时无限循环。`test_guard_type_fail.al` / `test_guard_cmp_evict.al` 为守卫。根因定位到 IR 节点级，具体修复行待开发者。
- **阶段 2 跨平台审计（2026-08-20）**：在三平台（macOS arm64 本机 / Linux x86-64 Deepin / Windows x64 Win11）运行 30 个 JIT 测试的 disable-vs-default 对照 + 完整回归 + `--jit-dump`。
  - **Issue #6**：三平台全部复现（macOS 本机已验、Linux argp 路径、Windows GetOptionsWin 路径：`-j=disable` 均未禁用 JIT）。
  - **Issue #7**：macOS arm64 与 Linux x86-64 复现（4 个守卫 `jit=1`）；**Windows x64 未复现**——同测试在 Windows 上 JIT trace 未生成（`--jit-dump` 0 行，走解释器），守卫 assert 全部通过（`test_guard_cmp_flip_int`=7500、`test_guard_int_to_str`=str7501、`test_guard_type_fail`=500、`test_jit_nested_guard`=1501，均 exit=0）。Windows 上 guard 循环不触发 trace 的根因待查（推测与 MSVC Debug 构建下字节码缓存/记录条件有关），但 `test_equiv_int_loop`/`test_jit_while_2000` 等纯算术循环可正常 trace，证明 Windows JIT 本身工作。
  - **Issue #8**（新，高）：`test_inline_threshold_exceed.al`（循环内调用 >15 指令方法，IR_CALL_METHOD_RUNTIME 回退路径）在 **Linux x86-64（ASan 与非 ASan release 均复现）与 Windows x64 上无限循环**（timeout 124）；macOS arm64 正常通过。x86-64 平台特有 JIT 缺陷。
  - **mem_suite FAIL_LEAK 判定**：Linux ASan Debug 下 `gc_upvalue_cycle` / `deep_return_forest` FAIL_LEAK；**非 ASan release 下 28/28 全过** → 判定为 ASan 构建内存特征，非真实泄漏（与 macOS 结论一致）。
  - **回归**：Linux ASan output/bin/al 主套件 431/434（3 失败 = http 瞬态 + inline 挂起 + mem FAIL_LEAK）；Windows 主套件 427/435（8 失败 = 4 守卫 .expected 不符 + inline 挂起 + http 瞬态 + pty 无 tty + mem FAIL_LEAK）。
  - 数据归档：本机 `reviews/stage2_report.md`（核心结论已收录，原始数据未保留）。
- **Issue #6 开发者修复（2026-08-20）**：POSIX/Windows 短选项等号参数已统一，Linux release 与 Windows ASan 验证通过；状态为 resolved（2026-08-21 三平台验收通过）。
- **Issue #7 开发者修复（2026-08-20）**：trace recorder 按录制期实际分支方向生成比较 guard；4 个守卫转为正常成功测试，Linux release 与 Windows ASan 验证通过；状态为 resolved（2026-08-21 三平台验收通过）。
- **Issue #8 开发者修复（2026-08-20）**：修复 x86 div/mod 隐式寄存器破坏、runtime fallback 优化返回识别、raw Slot/global 类型解码及不支持 built-in fallback；新增副作用与跨模块 global object 守卫。Linux release JIT 32/32、主套件 436/436、benchmark 全部输出匹配 C；Windows ASan JIT 32/32、主套件 434/437（仅既有非 JIT 项）。状态为 resolved（2026-08-21 三平台验收通过，含 ARM64 status 修复 116eb75）。
- **Issue #8 审计方验收（2026-08-21）**：**resolved（三平台验收通过）**。开发者提交 `116eb75` 修复 ARM64 `EmitLdrRegRegImm`（64 位 `LDR X16`）改为 `EmitLdrWRegRegImm`（32 位 `LDR W16`，零扩展到 `X16`）。macOS arm64：3 个之前失败测试全部恢复（`test_runtime_method_once`=1500, `test_jit_oop_basic`=1125750, `test_jit_oop_multi_call`=4500），JIT 全套 33/33，主套件 436/437（仅 mem_suite 波动），benchmark 正确性全过。Linux x86-64 33/33，Windows x64 33/33。审计确认：其余 2 处 `EmitLdrRegRegImm(X16,...)` 读取完整 64 位 `Slot` union 做 NaN-tag 比较，非 `int32_t` status，无需修改。详见 `tofix_issue_8_resolved.md`。
- **Issue #6/#7 审计方验收通过（2026-08-21）**：三平台（macOS arm64 / Linux x86-64 / Windows x64）全部通过。Issue #6：`-j=disable`/`-r=disable`/`-b=disable` 与长选项等价。Issue #7：7 个 guard 测试全过（含审计方新增 M=1000 录制期翻转守卫 `test_guard_cmp_flip_at_record.al`）；注释 `currentPc_` → `startPc_` 已修正。状态均更新为 resolved。
- **解析器与运行时递归守卫（2026-09-10，所有者定论）**：① 解析器嵌套深度上限 **`AL_PARSE_DEPTH`**（默认 1000，超限编译报错 `expression or statement nesting too deep (limit N)`，SPEC/.env/全部引用同步）；② ALang 函数递归新增 **VM 帧深上限 `AL_RECURSION_LIMIT`**（默认 10000，`PushFrame` 与两处自递归快路径入栈前检查——快路径复用帧、深度体现在 ReturnStack——抛**可捕获** RuntimeError `maximum recursion depth exceeded (limit N)`；帧栈位于堆上，无限制时失控递归唯一结局是无诊断 OOM abort）；env 严格解析逻辑抽至 `lang/common/env_limits.h`（parser/VM 共用）。看护三层：套件守卫 ×4（ok 5000 层 / limit 200 未捕获 / catch 200 捕获后继续 / `test_nesting_env_override` 钉 `AL_PARSE_DEPTH=50` 生效值）、graceful `.expected` 钉完整消息 `(limit 1000)`、新增 `tests/ut/parser`（999/1000 逐层边界 + 语句块 1200 层 + throw 策略 + ResolveEnvLimit 六形态）。SPEC §24.7「解析器与运行时调优」双行 + §22 新增函数递归深度行。

- **阶段 3 开发方修复（2026-09-10）**：issue #9–#15 全部合入（各 issue 独立提交，守卫随修复转正，状态 open → tofix）：
  - `93777da` **#10 BOM**：`ReadLine` 首行剥 `EF BB BF`（文件/字符串双来源）+ `ReadSourceLine` 联动；守卫 `test_utf8_bom` 转正。
  - `da981c8` **#9 Unicode 标识符**（所有者定论 XID 全表 + Tier-2 caret）：新增 `lang/common/utf8.h`（严格 RFC 3629 解码单一实现，归并 gc.h 的 `ValidSeqLenAt`/`Utf8CharByteLen`）+ ALang 编写的生成器 `gen_unicode_tables.al` 产出 `xid_tables.h`（XID_Start 684 区间/XID_Continue 800 区间，Unicode 16.0）与 `eaw_tables.h`（EAW Wide 122 区间）；`MatchName` 接 XID、关键词边界认 XID_Continue（`ifπ` 整体标识符、`if©` 精确报错）、`unrecognized character` 显示 `\xNN`+(U+XXXX)；`ReportError` caret 按终端显示宽度对齐（打印行列号保持字节制）；新增守卫 4 个 + `tests/ut/unicode`（表边界/解码/宽度 25+ 断言）；SPEC 概述+§28.1 精化为 XID 语义（不规一化、Cf 拒绝）。
  - `9dd1ed4` **#11 解析器深度上限**：RAII DepthGuard 挂 4 个递归收尾点（ParseExpr/ParseUnary（仅实际一元运算计数）/ParseTypeExpr/ParseStmts），默认 1000，`AL_PARSE_DEPTH` 环境变量严格校验可调（非法回退+警告）；MSVC `/STACK:8388608`；SPEC §22 行 + §24.7 新节；两守卫 `.env` 钉限；graceful 守卫转正（50000 层括号干净报错）。
  - `af4edb1` **#13 尾点浮点**（所有者定论严格规则）：`MatchDecimal` 经新 `NumericLitError` 通道报 `invalid float literal`（`5.`/`1.2.3`/`5.toString` 均编译期拒绝）；ut/lexer 两个旧 span 断言按 tofix 流程同步。
  - `f681fc0` **#14 消息质量**：`unexcepted`→`unexpected`、致命路径去 `warning:` 前缀（issue 点名 6 处 + 同类 3 处，非致命恢复路径有意保留）、`1_000` 词法期引导性错误、`.5` 具体消息；`test_dot_leading_float_reject.expected` 按 issue 授权同步 + 新守卫。
  - `8916536` **#12 NUL 字节**：`Constant.strLen` 扩展到 str/fstr 全链路（CompileLiteral/再入站/池稳定/缓存序列化+反序列化/BuildStringPool——往返自检暴露的截断收集一并修复）+ `ConstantString()` 辅助；比较路径全字节化（CompareSlots/COMPARE_OP/RunCoroSlice 热路径 memcmp/fused 比较/list contains-indexOf-sort-min-max）；`GcStrData` memcmp 语义使高字节排序从有符号 strcmp 转为 UTF-8 码位序；`kCacheVersion` **保持 1**（格式双向兼容，按所有者要求不改版本号）；守卫 6 断言转正。
  - `633fb1a` **#15**：SPEC 三处 4096 行上限改为「无显式限制（动态行缓冲）」，实现不动。
  - `39122de` 风格：生成器改 `%""` f-string 插值（AGENTS.md 新增 ALang 字符串构建约定：插值优先、括号密集模板例外）。
- **阶段 3 修复审计方验收通过（2026-09-10）**：#9–#15 全部 **resolved**，`tofix_issue_9..15.md` 已 rename 为 `_resolved`。
  - **功能验证**：5 个 RED 守卫全部转正（test_unicode_identifier / test_utf8_bom / test_deep_nesting_graceful / test_nul_byte_string / test_trailing_dot_float_reject）；5 个 tofix 新守卫全过（keyword_utf8_boundary / disallowed_symbol / invalid_utf8 / unicode_error_caret / numeric_separator_reject）；#12 专项回归 test_chr_nul_byte 通过；#14 抽查 4 项（`.5` 与 `1_000` 新消息无前缀、EOF 拼写修正）全过；#11 环境变量三形态实测（=100 按限报错 / =2000 生效 / 非法回退默认，fresh 缓存下）+ 守卫 `.env` 钉限确认；#15 SPEC §22/概述/§28.1 三处已核实、绊线测试通过。
  - **全量回归**：`bash tests/run.sh` 双轮 752/735/17、SPEC 349/349——17 失败 = 阶段 4 的 11 个 RED 守卫（#16–#23）+ issue #24 的 6 个 macOS stdin 项，与台账精确一致，无意外失败；#12 动过 `.alc` 序列化路径，双轮（缓存创建+加载）均验证。
  - **Benchmark**：`--al-only --c-only` 全部正确性 PASS；对照 2026-09-07 Machine-2 基线全面持平或更好（string/find 4ms、reverse 4ms、concat 4ms 与基线一致——memcmp 化比较路径无代价；arithmetic/heavy 17ms、dict_get_set 973ms、list_append_pop 659ms 均优于受背景负载膨胀的基线表）。
  - **代码审核**：7 份 diff 逐一通过。要点：#9 XID 表生成可复现（dogfooding）+ 关键字边界吃 XID_Continue（`ifπ` 修复了 issue 预警的拆分风险）+ caret Tier-2 但 line:col 保持字节制；#10 剥离严格限定首行行首且 `ReadSourceLine` 联动（caret 不偏移）；#11 四收尾点中 ParseUnary「仅实际消费一元运算时计数」修正了双计（否则上限实质减半）；#12 `ConstantString()` strlen 回退仅用于标识符常量（论证成立）、全部 strcmp 站点转换完毕、kCacheVersion 保持 1 的双向兼容论证成立、≥0x80 排序从有符号变码位序已文档化且无测试钉旧序；#13 带外错误通道设计干净（MatchDecimal 无上下文）；#14 扩展 3 处超出点名清单但有记录、守卫同步在 issue 预授权内。
  - **复核结论**：`AL_PARSE_DEPTH` 对 `.alc` 缓存命中模块不生效 = 编译缓存本质语义（不变式：缓存存在 ⇔ 源在缓存时刻通过当时上限的编译；缓存加载无解析即无递归可守卫），审计方实验确证（fresh+limit=1 报错 / 缓存命中+limit=1 通过）判定自洽非缺陷，与 tofix_11 披露一致。
  - **终态重验（2026-09-10，基线 cfe3b18）**：VM 函数递归上限（`cfe3b18`，所有者定论，非阶段 3 范围）合入后全量重验——fresh 构建下 5 个转正守卫 + 5 个 tofix 新守卫 + 新增 `test_nesting_env_override`（钉 `AL_PARSE_DEPTH=50` 生效值，col 55 精确报错）全过；`AL_PARSE_DEPTH` 三形态 fresh 缓存实测（=2000 生效报 limit 2000 / =100 按限报错 / 非法值警告回退）；`test_keyword_as_identifier` 复验通过；VM 递归守卫 4 项 + ut/parser 全过；双轮 **757/740/17**（+5 = 4 个新守卫 + ut/parser 计入主 Total，run.sh:460；失败台账仍为 11 阶段 4 RED + 6 个 #24 io，精确一致）；benchmark 53 项正确性全 PASS 无回归。阶段 3 验收结论不变。
  - **遗留**：issue #24（macOS stdin EOF 挂起 + readLine 原始字节行错位，上游引入）open 待开发方，不阻塞本验收。
  - **验证**：主套件双轮（cache create + load）均 752/735/17（17 = 阶段 4 的 11 个 RED + issue #24 的 6 个 macOS stdin 问题），SPEC 349/349；benchmark `--al-only --c-only` 与基线逐行对比无回归（最大波动 +9% 在 3ms 级 micro 项，噪声级）。
  - **新立 issue #24**（重编号自 #16，#16–#23 已被阶段 4 占用）：上游 `bf51ca5` 系列引入的 readRaw/readLine stdin 路径问题（macOS kqueue 常规文件 EOF 挂起 ×4 + readLine 原始字节行解码错位），open 待处理。
- **阶段 3（Lexer/Parser）完成（2026-09-09）**：新增 46 个测试（tests/lexer/ 20 纯 token 层 + tests/parser/ 23 解析层 + tests/operators/ 优先级矩阵 2 + SPEC §17.5 1），两目录均已登记 run.sh/run.ps1 类别表。主套件 716/710/6（6 = 5 个本阶段 RED 守卫 + 既有 readraw RED），SPEC 347/347。发现并立单 7 个（#9–#15）：高 1（解析器深度嵌套 SIGSEGV——parser 递归无上限，Windows 1MB 栈下约 1000 层即崩）、中 4（Unicode 标识符缺失【SPEC 已按所有者确认刷新为「支持」，实现待合入】、BOM 源文件被拒、`\x00` 字面量截断+`chr(0)==""` 误判双根因、尾点浮点 `5.` 静默误收）、低 2（错误消息质量、SPEC 4096 行上限与实现不符）。SPEC 同步刷新：概述/§28.1 标识符 Unicode、§17.5 源文件编码（新增）、§16.1.4+§9.3 `\xNN` 补文档。SPEC 歧义 3 条 + 观察项 2 条：`&&`/`||` 返回值语义、§15 表 `|`/`&&`/`||` 同行歧义、词法器 `:` phony-`}` 休眠路径；int 接收者无方法（合规）、冒号继承 fatal 拒绝（合规，前缀归 #14）。详见 `reviews/stage3_report.md`。
- **阶段 4（类型系统与语义专项）完成（2026-09-10，隔离仓 <checkout>，基于 42e140a）**：新增 25 个测试（tests/type_annot/ 23：11 RED 守卫 + 12 正向；SPEC §18.5 同步 2；tests/void/test_void_ordering 补齐 §18.2 排序角）。立单 8 张（#16–#23）：str 混拼【所有者确认按缺陷】、注解校验三口子、set 元素、类型名合法性（含类名注解定论=报错）、bytes 接线【所有者指示仅立单】、大写变体拒绝【string 别名合法定论】、混合通配、dict 参数校验【定论校验，可行性 ~45 行评估附单，spec-first】。原 4 项 spec-ambiguous 全部定论并写入 SPEC（§3.3.5 合法清单/拼写规则、§18.4 参数化校验范围、§18.5 无提升/无重赋值豁免）。主套件 738/721/17（16 RED 守卫 + readraw），SPEC 349/349。详见 `reviews/stage4_report.md`。
- **阶段 4 开发方修复（2026-09-11）**：issue #16–#23 全部合入（7 提交：`037a5959` #16 混合 str 算术 TypeError 四站点、`53ed2afb` #18/#22/#23 参数化校验 set/dict/逐元素、`711a0423` #17 注解约束每条赋值路径、`f81ff641` #19 类型名合法性清单、`599e1f03` #21 大写变体指引错误+vm.h 别名移除、`0906f870` #20 bytes 全链路接线、`a730fa35` SPEC §18.5 同步）。11 个 RED 守卫 + #20 新守卫对全部随修复转正；stdlib/测试生态按 §4.2 新语义迁移 str(x)/f-string（~30 文件）；3 个 JIT guard 测试去掉已失效的注解翻型改形。
- **阶段 4 修复审计方验收通过（2026-09-11）**：#16–#23 全部 **resolved**，tofix 单已 rename `_resolved`。功能验证：13 守卫文件逐个转正 + 21 项正向/负向探针全过（含 #16 四路径、类名注解变量形态补测、后缀注解约束后续赋值实测）。全量回归：主套件双轮 **763/763，0 失败**（含树内 #24 修复转正的 6 个 io 项）、SPEC 349/349、cache 29/29。Benchmark：53 项正确性全匹配 C；同负载交替 A/B（7b2830c8 vs HEAD）确认仅 #16 固有代价（非串加法快路径必要的第 2 次 tag 检查）：char_at +3.1%、binop_int +2%，str+str/type_call/arithmetic 等持平，判定非回归缺陷。代码审核 7 份 diff 通过（四站点分区对称、ResolveTypeAnnotation 收尾、matches() 统一块、GetSlotTypeFromName 调用面核实无隐藏破坏、提交信息自包含）。观察项 5 条记录于 `reviews/issues/summary.md` 阶段 4 节（SPEC §18.5 两处措辞待开发方下次刷新修订、tofix_18 两处笔误、参数名合法性与多参截断两个宽松边角）。
- **遗留收尾验收（2026-09-11，上游 93f3f5f8/c9e8bb7a/78cdcb41 + 627db8b3）**：开发方将 5 条观察项全部落实（SPEC §18.5 两处按实测改写、tofix_18/19 勘误、IncLocal 冗余检查移除、参数名合法性+位置溢出收尾立 **#25**），并补 **#24** tofix 单（stdin 四提交系列 + pull 新增 parity/非协程尾共 6 提交）。验收结果：**#24 resolved**（6 个原挂起/失败测试转正、手动复现 35s→6ms、EOF 三态/keep-terminator/FIFO 探针全过、SPEC §9.2.6/§12.3/§27.5.14 修订一致；全量 769/769 + SPEC 349/349 + bench 53/53 无回归）；**#25 部分修复保持 tofix**——扁平参数名与溢出已修转正，但 `list[list[foo]]`/`list[list[Int]]` 实测仍静默放行（TypeAnnotated 参数仅查一层 base 未递归），待开发方补；**新立 #26**（`< /dev/null` 字符设备四读路径 EOF 挂起，静态核实为既有限缺口非 #24 回归，open）。
- **#25 补修 + #26 验收通过（2026-09-11，a286ee88）**：#25 嵌套缺口补修验收通过——`ValidateTypeExprNames` 任意深度递归校验（三层 `list[list[list[Int]]]` guide、混合容器 `list[list[dict[Int,foo]]]` 拒绝实测）、`paramAnnotations` 结构化嵌套匹配（mismatch 消息递归渲染 `list[list[str, int]]`）、multi-assign 史前内联副本替换（bytes 映射/合法性生效），resolved 并 rename；#26 `StdinReadsSync()`（`S_ISREG || (S_ISCHR && !isatty)`）验收通过——issue 单四探针全转正（rc=0，`>:int` 捕获 EOFError），常规文件重定向不回归，resolved 并 rename。全量 774/774（+5 新守卫核对）、SPEC 349/349、bench 53/53 无回归。**新立 #27**：multi-assign 带注解目标跳过 mismatch 校验（flat/嵌套均静默放行；静态核实史前缺口，a286ee88 前后一致），open。
- **#27 + 语句边界注释缺口验收通过（2026-09-11，cfcef58c + 0ce2dc0d）**：multi-assign 注解校验收尾验收通过——列表字面量 RHS 逐元素复用 `ValidateTypeAnnotation`（双注解来源 + 外层守卫 + 不可推断豁免，caret 指向违规元素实测），超_issue_单范围的已声明变量重赋值路径一并补齐；语句边界注释根修（`ParserCode` 入口 `SkipCommentTokens`）验收通过——注释/shebang 后全部语句种类转正，SPEC §1.1.1 电池扩展。closure 影子排查留档经核与 SPEC §6.5 定论一致（非缺口）。全量 778/778、SPEC 349/349、bench 53/53 无回归。#27 resolved 并 rename，无新增 open 单。
- **阶段 5（作用域/函数/控制流专项）完成（2026-09-13，隔离仓 <checkout>，基于 d47e18054）**：新增 37 用例 + 7 .expected（tests/control_flow/ 17+3、tests/functions/ 12+3、tests/coroutine/ 8+1）。立单 9 张（#51–#59）：高 3（循环内嵌套函数 break 跨 code 破坏 → 运行期 constant pool IndexError；try 体内 break/continue 弹 handler → 循环后 throw 逃逸；全尾 if-return 缺隐式 void return → 调用方栈下溢）、中 2（for i : range(n) 1 参特化活上界+元素即计数器，违反 §5.2.3；故障协程可见性三形态含决策建议）、低 4（NUL 开头串 falsy、pos-after-kw warning 级静默致命、arr[0]() 解析缺口、作用域语义歧义四项打包）。9 RED 守卫钉期望终态。spec-ambiguous 4 项全部契约测试并给决策建议（#59）。开发方审计期间先行合入 d47e18054（外层作用域写入统一 extern 规则），覆盖审计方独立假设一项（随行守卫验证通过）。ASan 闭包/协程 17 用例 0 报告；双轮 820/832 两轮一致（795+37 逐一对应）、SPEC 351/351 ×2、cache 双套件 PASS。详见 `stage5_report.md`。
- **阶段 5 开发方修复完成（2026-09-14，待审计方验收）**：9 张 issue（#51–#59）全部修复置 tofix，逐条见 `issues/tofix_issue_51.md`–`tofix_issue_59.md`。核心实现：循环上下文代码归属/循环入口 try 深度记录、语句结构化隐式 void return、range 1 参特化上界快照+独立计数器、协程故障字段+幂等重抛、字符串真值 ByteLen、pos-after-kw 消息去前缀、suffix 进度续推+调用换行守卫、A1–A4 SPEC 定论（块作用域/容器引用/extern 建全局/for-in 元素复用）+4 项契约测试。验收数据：全量 831/834（三项失败均为既有环境性抖动：http 流媒体、GC 负载敏感、mem_suite macOS VmRSS 误判，单测独立复跑 PASS）、SPEC 357/357。期间连带收尾：late-binding 契约测试随 range 修正同步、logging 容错手工 record、re 大输入夹具改线性构建、UT/SPEC 超时上限放宽（cli 60s、SPEC 1800s）。
- **阶段 5 修复审计方验收通过（2026-09-15，#51–#59 全部 resolved）**：验收前 `git pull --rebase` 与上游 finally/OrderedHashMap 提交同域冲突，14 提交重放——合并原则「消除冗余机制」：#51 最终形态=上游 `enclosingTries_`/`loopTryDepths_` finally 机制 + 本地 `pendingLoopCodeIndices_` 归属校验（职责正交），#52 本地 tryDepth_ 差值实现被上游同语义超集取代，废弃的 `pendingLoopEntryTryDepths_`/`IsReturnLikeInst` 零残留、3 处循环栈 push/pop 对称审计通过。复验：14 守卫 + 25 探针全过（含 finally×break/continue 合并区交互）；单轮全量 **838/838 + SPEC 357/357**（用户裁定免双轮）；benchmark 53 项正确性全匹配（`for_range_n` 1.00x）；ASan macOS 25 项 0 报告、Linux LSan 20/21——`test_waitgroup` 4×32B 退出泄漏静态核实（3329d1f9..HEAD gc.cc/waitGroup 路径零改动）为**既有缺口**，新立 **#60**（open，附 VM 退出终化扫除修复建议），不阻塞本验收。9 张 tofix rename `_resolved`，summary/issue/plan 台账同步。
- **阶段 5.5 GC 收尾专项（2026-09-15，阶段 6 前置）**：#60 勘误为「ReleaseAll 跳过 ClearChildSlots × Object 无析构器」路径缝隙并经审计方例外授权修复（`a82627e4`，`~Object()` delete waitData；Linux LSan 0 泄漏 + 3329d1f9 基线同栈复现对照完成，resolved）；LSan 泄漏验证并入 harness 默认判定（ASan 构建 + Linux 下泄漏即失败，**无豁免**——698 语料审计后全量首跑即暴露 #62，红至修复）；新立 **#61**（socket tcpListen/udpBind 裸 PTR 句柄无 finalize，LSan 探针实证，open）；连带发现 #58 的 size_t/int 触发 **GCC Release -Werror 编不过**（clang/Debug 均不告警），`130dcd2f` 修复并远端复验。验证全量首跑另暴露 **#62**（sys init strdup）与 **#63**（MakeString × 异常路径残余族，open——验证红至修复）。开发方已修复 #61（`96bd9247` socket 容器化+注册表扫除）/ #62（`1b4c5dcb` SysExecutablePath 去 strdup 中转）并经审计方验收 resolved；所有权纪律契约化进 SPEC §21.6（三条消化路径 + 异常豁口 + 「不交给 VM 的值不过 MakeString」）与 AGENTS.md。详录见 `issues/summary.md` 阶段 5.5 节。

- **阶段 6（运算符/内置/容器专项）完成 macOS 本机（2026-09-17，基于 4a11fc50）**：新增 25 测试（tests/operators/ 6、tests/array/ 4、tests/string/ 2、tests/dict/ 3、tests/set/ 1、tests/builtin/ 4、tests/error/ 2、tests/jit/ 3+.jitoff/.jitdump）。立单 10 张（#64–#73）：高 2（**#64** AugAssign 下标目标 `a[0]+=5`/`d["x"]+=2` 全形态静默丢弃——compiler.cc:1541–1779 无 Subscript 分支；**#65** InstStoreSubscript 写路径三缺陷同根——负越界钳 0 读写分叉、无上界自动扩容 DoS、`<invalid>` 槽入用户数据）、中 5（#66 min/max 用枚举 tag 序与 sort() 的 SPEC 规则矛盾、#67 `for k : d` 未实现 vs §10.4 明文、#68 str(float) 用 std::to_string 违背 §18.6 明文 ToString、#69 dict/set 嵌套 list 键未拒绝+身份 hash 搁浅、#70 `not ""` 抛错 vs 条件 falsy 真值分叉）、低 3（#71 切片赋值拒绝走 LOG_E 无源位置诊断+融合指令文案分叉+string 下标写误导文案+字符串 .len() 缺提示、#72 SPEC 奇参 TypeError/ValueError 自相矛盾、#73 id() 语句级 CSE 与指针相等语义自相矛盾）。验证要点：L2 静态分析勘误（`a[-1]=99` 在范围内正确写末位，负**越界**才钳 0）；float 除/模零实测均 ZeroDivisionError（§4.2 合规）；sorted(key=,reverse=)/稳定性/新列表合规；min/max 空表 IndexError、lenient 前缀解析、负数 hex/oct/bin 二补码渲染等 8 项歧义钉定。回归：主套件双轮 **897/906**（9 失败与 9 个 RED 守卫逐一对应，零意外失败）、SPEC 357/357 双轮 PASS；基准未跑（零实现改动）。

- **阶段 6 三平台补验（2026-09-18，origin/master ac8f8adac 强同步后）**：**Linux**（Deepin 8C，全量重建）主套件双轮 **901/910**（9 失败与 9 RED 逐一对应，两轮一致）+ SPEC 双轮 PASS，零意外失败；**Windows**（Win11/VS2022）发现 **#74（高）**——`f935e324` 引入 POSIX `STDOUT_FILENO`/`::write` 致 MSVC 构建断裂（master 阻塞），改在临时分支（cb2aa20d + 测试 cherry-pick）验证：9 RED 守卫两轮精确一致、SPEC 全过、JIT 等价三件套 run1 全过（含 Trace 覆盖检查）；稳定失败另含 5 个 stage 5 时代测试的 `os.popen` POSIX 写法缺口（测试可移植性而非解释器缺陷，修复建议附 stage6_report §5）+ 抖动面（fs/pty/jit/ut/cli 轮次漂移，判定环境性）。阶段 3–5 守卫 Linux 全绿无回归。详见 `stage6_report.md` §5。

- **阶段 6 开发方修复完成（2026-09-18，待审计方验收）**：#64–#72、#74 十项修复合入（每单一提交 `49d2b81f`..`21146039`，9 个 RED 守卫全部转正），#73 归因勘误为 **non-issue**（`-c` 字节码核实无 CSE——`id([1])==id([1])` true 系临时对象引用计数释放后 Slab 同址重用，与 CPython 一致，处置见 `issues/tofix_issue_73.md`）。要点：#64 CompileAugAssign 补 Subscript 分支；#65 写路径负越界 IndexError + 扩容填 0（两模式一致）+ 1M 元素上限；#66 min/max 与 sort 共享 typeRank；#67 `for k : d` 游标直入插入序条目存储（无迭代器对象、live-view；set 维持拒绝；SPEC §5.2.2 扩五形态）；#68 str(float) 统一 ToString；#69 统一键合法性谓词覆盖 dict()/set()/下标写/put/add 全部分发点（含两条指针比较快路径与 BUILTIN_ADD 融合指令——先期单点修复被探针实测漏网）；#70 内联 SlotConditionTruth 真值表驱动 JumpTrue/JumpFalse/UnaryNot 三站点（not x ≡ 条件真值取反，容器一致拒绝）；#71 诊断四项（切片赋值 ReportError 位置诊断、融合文案统一普通路径、string 写目标指认、字符串 .len() 提示）；#72 SPEC 奇参修订为 TypeError；#74 drain 写平台分流（Windows 实机构建 + 套件复跑为验收门槛）。守卫同步在案三处：test_forin_dict_set_reject.al（dict 段转正）、test_slice_assign_diagnostic.expected（行号 5→6）、两个 %f 旧断言。验证：主套件双轮 **909/910**（唯一失败 mem_suite VmRSS 既有误判族，两轮失败集合一致）+ SPEC **371/371** + benchmark 53/53 正确性全匹配无回归。

- **阶段 6 修复审计方验收通过（2026-09-19，#64–#74 全部完成）**：**首轮验收（09-18）阻塞**——审计方 A/B（b7c4dbe4 vs 修复批）实锤 conv_int_str **80→530ms（+555%）**真回归（#68 连 int 快路径一并删除）+ binop_int/char_at 等 +2~8% 系统性微漂移（疑似 always_inline 融合处理器内联 ToString 致分发器布局膨胀），Windows 实机门槛未执行。**开发方补齐**：`21a100d8` 恢复 str() int 快路径（与 ToString 渲染逐字一致）+ 融合诊断文本下沉 noinline `BuildBinopConstTypeMessage`（精确消除布局膨胀根因）+ baselines.md 同提交刷新；Windows 实机验证执行（build RC=0 + 套件 **909/909 全绿**）；连带修复 `00035e88`（LLP64 %llx 拓宽——hex/oct/format 负 int64 截断）、`55c54ba8`（pty.poll() 僵尸进程误报存活 POSIX bug）、`512beb47`（5 项 os.popen 测试可移植化 = 阶段 6 报告 §5 建议落地）、`2ade9a0e`（run.ps1 stderr 匹配对齐）、`6f75ca61`（stdout-park pty 套件 Windows SKIP）、`2ad95e11`（mem_suite 键环测试对齐 #69）。**审计方第二轮验收**：9/9 守卫 + 13 电池 + 探针 + JIT 双模式全过；macOS 全量双轮 **910/910** + SPEC **371/371**；A/B ×2 复验 conv_int_str 79.5→80.5ms、微漂移全部消除（binop_int +1.4%/char_at −0.9%）、无确定性新回归（set_member 单轮离群复跑回族）；#73 复核确认（字节码无 CSE + CPython 同为 True）；Windows 复验守卫全过（906/909，余 3 项为会话级环境失败，standalone/Process 管道/全类别扫描四机制 0 失败，开发方同机全绿）。11 张 tofix rename `_resolved`（#73 non-issue 确认）。**阶段 6 正式完成，进入阶段 7**。详见 `stage6_report.md` §7。

- **阶段 7 修复验收通过（2026-09-27，#75–#90 全部完成）**：开发方 60 提交（`6b8873e1..e63c705d`）全数处置 16 张单。守卫 15/15 转正（typed-catch 容器/类实例、throw 容器字面量+悬尾运算符根修、catch function、.alc 载荷完整性、dump 64 位解码、反射私有保护、and/or 引导、eval/exec 可捕获诊断、json 位置/严格 stringify/int64 文本保真、严格 int/float、uncaught 报告原始形态、open 别名移除+引导）；**#90 TLS 运行时三态实测**（自签证书默认 VerifyError / caBundle 信任 200 / verify=false 豁免）并把永久守卫 `tests/http/test_tls_verify.al` 写入仓库（十年期自签证书 + 自管生命周期服务器 `test_tls_server_child.al`）。主套件双轮 **1012/1012 ×2 全绿**（基线 970/970，抖动族随停车生命周期修复清零）；SPEC 379/379、Cache 套件全 PASS。文件层按 §3.2.1 完成：`tofix_issue_75..90_resolved.md` ×15 + `tofix_issue_89.md` 保持 open（阶段 1 文档化完成，status 形态/ABI 冻结待后续）。协议注记：开发方以 summary 状态列承载 tofix、未另建 tofix 文件，审计方验收时补建并重命名。详见 `reviews/stage7a_report.md`、`reviews/stage7b_report.md`。
- **阶段 7.5 协程专项审计完成（2026-09-28，插入阶段 8 之前）**：协程为底层运行基础，按用户指示插入紧急专项。实现面全量映射（状态机/调度切片/停车协议/事件循环/sysmon/M:N worker/环检测/双模式 I/O 全链路，锚点清单见报告 §1）+ 19 个探针钉实不确定语义 + **11 个守卫测试写入仓库** `tests/coroutine/test_audit_*.al`（~120 断言，确定性设计：atomic 门控/channel 握手/轮询状态，不钉跨协程时序）+ **6 运行时模式矩阵**（默认并行 / AL_CO_MAXPROCS=1 / AL_CO_SCHED_STRESS / AL_JIT=0 / 两种组合）× 多轮全绿 + 全量套件双轮 **1025/1025**。新增 **issue #91–#100**（高 2：#91 主协程阻塞守卫四站点死代码→mutex 争用永久死锁〔SPEC 13.13.1〕、#92 并行互查 .result 永久忙等〔assist 循环 RUNNING 分支缺失，环检测结构性不可达〕；中 4：#93 intMode 盲区、#94 select 空校验、#95 双运行时分歧、#96 单 worker 故障投递位置敏感；低 4：#97–#100）。设计评审对标 Go/Trio/asyncio/Lua：更优 4（双模式 I/O/结构化并发/可捕获取消/生成器分化）、持平 3、更差 3（all-asleep 死锁检测缺失/双运行时分歧/泄漏不可观测）。详见 `reviews/stage75_coro_report.md`。
- **阶段 7.5 修复验收通过（2026-09-29，#91–#100 全部 resolved）**：开发方 37+ 提交全数处置，审计方逐项独立验证（探针复跑 + 修复测试 × 6 模式矩阵 + Windows 实机）。要点：#91 mutex 守卫生效（all-asleep 检测实现后撤回并文档化）；#92 审计期挂死探针转绿；#95 双运行时四形态逐字一致（并行形态定论为权威，内建异常类同步放开用户构造）；#96 平态修复（**残留 #108**：单 worker+stress 组合逃逸，跨平台复现，open 跟踪）；#97–#100 全过。守卫转正：审计测试解除并行-only gate、断言收紧至统一契约；新增 4 平台测试。Windows 实机（用户 build.ps1 构建）24 语料 × 三模式全绿；无信号抢占差异写入 SPEC（§13.3/§24.3.1/§13.11）。附带：套件断点续跑基建（run.sh+run.ps1 逐判定状态文件 + 日志镜像 + 自动恢复，`--fresh` 丢弃，规则入 AGENTS.md）。文件层完成 `tofix_issue_91..100_resolved.md` ×10；开发方自 filed issue #101–#107 随修复批次交付（typed-exception-constructors 已验证）。全量 run.ps1 套件 Windows 侧待通道稳定后续跑。详见 `reviews/stage75_coro_report.md` §9。
- **阶段 7.6（未决收尾专项+批次审计，2026-10-01/02）与阶段 7.7（未决单批次收尾，2026-10-05–09）**：无独立报告文件（过程详录于本表 §5 两行与 `reviews/issues/summary.md` 对应节）；#136 的 tofix 验收档案与 #141 审计推进记录在案。
- **阶段 8（边界/Fuzz 专项+稳定性强化波次，2026-10-03–10）**：开发方修复 #124–#162、#163–#166（致命×3）、#168/#169；**2026-10-10 审计方全量审计验收**（33 resolved / 5 改判 open 待实机 / 3 open / 新立 #170）+ 验证 1130/1114/247 全绿 + benchmark 带内 + win-host 构建修复（`1ff8d2f`）；流程遗留事项补齐（台账缺行/tofix 档案 24 张/状态对齐/附件清理）。详见 `reviews/stage8_report.md`。
- **未决单开发方批次（2026-10-20/21，执行者兼任红蓝，非独立阶段）**：当日套件三门失败全部归因完成并修复——#193 残余面（`a9e72f2e` InstNewObject 弹初始化帧后补 AnchorIP，全 PopFrame 站点唯一缺漏，RunClassInit drain 后重新对齐派发寄存器，热内层循环从初始化指令流断点续跑调用方帧）+ #196（`6c0fa15a` DeferFree 双退役判定 O(n²) 改已退役邮戳，同时消除 trim_count 挂起 / ut_event 收集器 wedge（卡死）误判 / ut/safepoint_pool 超时红）+ #192（`d371327e` 深度上限前停车逃生 + M:N worker 8MB 栈，ASan 三轮含 stress 全绿）+ #196 延伸（`d6682c96` retired-bytes 压力旁路 + 守卫内阈值行程即请求 round——deferred 槽位清单只随 quorum 排空，纯容器/串负载在其间 RSS 随分配率线性棘轮，string_join 峰值 670→290MB）。文档面：#194 两张同号单与 #195 补建 tofix 档案，#191 台账对齐重落状态并新增 mem_suite string_join/bigstring 漏配形态现场排查（`list.append(<堆串>)` 最小形态确证，REFREC 逐 ref 核对待专项），#177 注记 #195 已消除其机制本体。平台受限单（#134/#137/#141/#172/#173/#176/#178/#183）维持 open 待实机/下游会话。

## 6. 关键高风险验证点（跨阶段关注）

- `~` 运算符双义（int 按位非 vs 数组反转）
- `int/int → float`（非 C 截断）
- ClearChildSlots 跳过子 GcUnref 是否真无双重释放
- 闭包 upvalue 追踪（TraceSlot 注释的 dangling ref 修复）
- JIT/解释器语义一致性（`-j` vs `-j=disable`）
- `untraceable_` 永久回退
- NaN-boxing int 48-bit 截断符号翻转
- 循环模块导入（已知失败，已归类；阶段 7 验证报错质量合格）
- finally-with-return（阶段 7 结论：已实现并写入 SPEC §18.1.5 规则 6）

- **修复批次（2026-11-10，开发方，「解决所有未解决问题单」指令，A→B→C 三批）**：
  **A #278 修复**（`c89f01e9` + 台账 `0c031aae`）：真根因=BinaryConstFusionPass 跨基本块
  融合（`LoadConst 3 + BinarySub` 融合处 BinarySub 是三元真分支 Jump 落点，真分支到达时
  栈顶是三元真值而非融合常量 → 错值 + 左操作数残留栈 → 调用实参语境栈错位引发
  type()/invalid intrinsic 漂移症状）。修复=融合 pass 族统一引入 CollectBranchTargets
  分支落点位图（补 TryEnter catchPc 旧扫描漏覆盖），按「仅守卫重入不等价下标」原则：
  BinaryConstFusion 守 i+1（窗口起点豁免保 join-on-const 合法融合）、四指令局部更新窗口
  守 i+1..i+3（起点豁免保循环回边热路径）、TailCall/LoadLocalAttrImm 守 i+1、Return 族
  迁移位图。开发方 forms 守卫已写入仓库；全量六轮 1299/1299 全绿；benchmark 无回归。勘误：单内
  「局部变量对照正确」不准确（同形态同样损坏）。**B #268 现场排查轮**（`eab7fb2`）：单调泄漏
  签名消失（8 轮加倍 churn 零增长）、List/纯串形态干净、延迟释放积压/弃儿新生儿/
  temp roots/pins 逐一排除（abandoned 计数观测面补齐实测 =0），残余有界的整 dict 未回收，
  下一步=ASan 构建 SWEEPLIVE-SCAN 点名持有链，open 维持。**C #253 设计定论**：强引用
  pending 方案证明（所有权即身份，gen 回绕结构性消除）+ 成本模型（净省 ~5-15ns/出生、
  class_instantiate ~2-5%）→ 门控暂缓（待多 worker 竞争证据），实施不得回退 gen 比对。
  台账卫生：#262 行同步 closed 终态（`75624432` 在树内）、#222 文件状态行对齐 resolved。
  验证：全量套件六轮（1299/1299 + 1270 + 1269 + 273 + 60 + 60）全绿 + benchmark 正确性
  全匹配无回归。

## 2026-11-30 全库审计与修复计划（所有者已批准）

- 审计报告 `../audit_report_20261130.md`（基线 `ff4168ad`）：20 领域并行子代理逐行读码 + 最高危结论直读复核，约 230 项发现开票 #344–#417（台账见 issues/summary.md 当日段）。
- 裁决：模块 ABI 保持版本 1（字节一致 vendored 头为布局契约，#350 落地文字修订）；全部发现先开票后按阶段修复；Windows-only 缺陷开票并修（平台条件编译，远端 Windows 实机补验）；SPEC 与实现不一致处以 SPEC 为准。
- 修复排期：P0（#344–#351）→ P1（#352–#389）→ P2（#402–#411，穿插）→ P3（#390–#398）→ P4（#399–#401）→ P5（#412–#417）→ P6 全场景 UT&ST 覆盖矩阵（随修带守卫 + 独立覆盖批次）。每票流程：探针复现 → 修复 → 守卫转绿 → `--only` 焦点回归 → 提交；无法复现的转 resolved 附证据。
- 验证：修复期仅焦点回归；收尾三平台各一次全量 tests 全 PASS（macOS 本机 + 远端 Linux/Windows 经 bundle 同步验证），失败即修。
