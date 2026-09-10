# ALang 蓝军测试 Issue 汇总表

> 每发现问题单更新。状态：open / resolved / non-issue / ask。开发者修复后更新 `tofix_issue_N.md`，蓝军回归验收通过后重命名为 `tofix_issue_N_resolved.md` 并刷新状态。

| # | 分类 | 风险 | 状态 | 标题 | 日期 | 测试用例路径 |
|---|------|------|------|------|------|--------------|
| 0 | 语法解析bug | 高 | **resolved**（2026-08-19 验收通过） | 字符串字面量接收者无法调用方法/访问属性（SPEC §9.6 示例全失败） | 2026-08-16 | tests/operators/test_literal_receiver_method.al |
| 1 | 语法解析bug（静默错误） | 中 | **resolved**（2026-08-19 验收通过） | 字面量后接下标/切片后缀被静默丢弃或报错 | 2026-08-16 | tests/operators/test_literal_subscript.al |
| 2 | 虚拟机运行时bug（异常×协程） | 高 | **resolved**（2026-08-19 验收通过） | 裸 rethrow 跨协程 slice 边界丢失异常值（catch 变量变 Invalid） | 2026-08-17 | tests/exception/test_rethrow_loop.al |
| 3 | 语法解析健壮性（SEGV） | 高 | **resolved**（2026-08-19 验收通过） | 后缀 `<:`（`expr <:`）触发编译器 SEGV（null value 未防御） | 2026-08-17 | tests/error/test_postfix_cout_reject.al |
| 4 | 错误信息质量 | 低 | **resolved**（2026-08-19 验收通过） | `.len()` 方法调用报误导性 "unknown array method 'len'" | 2026-08-17 | tests/error/test_array_method_len_call.al |
| 5 | 字符串方法bug（v0.2回归） | 高 | **resolved**（2026-08-19 验收通过） | `str.rFind` 传参错误导致永远返回 -1，连锁破坏 logging 层级 + SPEC find/naming/builtin 5 个测试 | 2026-08-17 | tests/SPEC/9_string/6_methods/4_find/test_str_find.al 等 |
| 6 | CLI 选项解析bug | 高 | **resolved**（2026-08-21 验收通过） | 短选项 `-j=disable` 未剥离前导 `=` → JIT 实际未禁用，`-r=disable`/`-b=disable` 同模式受影响 | 2026-08-19 | 见 issue_6_cli_short_option_eq_20260819.md（复现脚本内嵌） |
| 7 | JIT 正确性bug（guard side-exit） | **致命** | **resolved**（2026-08-21 验收通过） | `GUARD_CMP` 未在分支条件翻转时 side-exit → 循环内 `if` body 被永久跳过；翻转点=录制迭代时无限循环 | 2026-08-19 | tests/jit/test_guard_type_fail.al、tests/jit/test_guard_cmp_evict.al、test_guard_cmp_flip_at_record.al |
| 8 | JIT 正确性bug（x86 div/mod、runtime fallback、global typing） | 高 | **resolved**（2026-08-21 三平台验收通过，6344e9e 修复 ARM64 status 读取） | x86-64 挂起已修复；ARM64 `CALL_METHOD_RUNTIME` status 64 位读取 bug 已修复（LDR X16 → LDR W16）；三平台 33/33 JIT 全过 | 2026-08-20 | tests/jit/test_inline_threshold_exceed.al、test_runtime_method_once.al、test_runtime_global_method.al |
| 9 | 词法/语言特性缺失（SPEC-实现差距） | 中 | **tofix**（2026-09-10 红方合入，待验收） | 标识符不支持 Unicode 字母（SPEC 已刷新为「支持」，实现 MatchName ASCII-only 待合入；AGENTS.md 既有 TODO） | 2026-09-09 | tests/lexer/test_unicode_identifier.al（守卫已转正）+ 4 新守卫 + ut/unicode |
| 10 | 词法健壮性/跨平台互操作 | 中 | **tofix**（2026-09-10 红方合入，待验收） | 带 UTF-8 BOM 的源文件被拒（stdin/fs.readFile 均剥 BOM，唯独源文件不剥；Windows 工具链默认产出 BOM） | 2026-09-09 | tests/lexer/test_utf8_bom.al（守卫已转正） |
| 11 | 解析器健壮性（崩溃） | 高 | **tofix**（2026-09-10 红方合入，待验收） | 解析器递归无深度上限——深度嵌套输入 SIGSEGV（括号 ≥8000，Windows 1MB 栈 ~1000） | 2026-09-09 | tests/parser/test_deep_nesting_graceful.al（守卫已转正）+ test_deep_nesting_ok.al（正向） |
| 12 | 常量池/VM 比较语义（静默数据损坏） | 中 | **tofix**（2026-09-10 红方合入，待验收） | `\x00` 字面量连同后续字节被截断（Intern(const char*) strlen）+ 字符串比较按 string_view(c_str()) 截断（chr(0)=="" 为 true） | 2026-09-09 | tests/lexer/test_nul_byte_string.al（守卫已转正） |
| 13 | 词法/解析静默误收 | 中 | **tofix**（2026-09-10 红方合入，待验收） | 尾点浮点 `5.` 被静默误收（warning + exit 0，x 变 int 5；`.5` 反而被拒——非规范点形式行为矛盾） | 2026-09-09 | tests/lexer/test_trailing_dot_float_reject.al（守卫已转正） |
| 14 | 错误信息质量 | 低 | **tofix**（2026-09-10 红方合入，待验收） | 致命错误带 `warning:` 前缀 ×5、`unexcepted` 拼写 ×2、`1_000` 误导性 NameError、`.5` 消息笼统 | 2026-09-09 | tests/lexer/test_numeric_separator_reject.al（新增）、test_dot_leading_float_reject.expected（已按新消息同步） |
| 15 | SPEC-实现不一致 | 低 | **tofix**（2026-09-10 红方合入，待验收） | SPEC §22「单行最大长度 4096（词法器限制）」与实现不符（getline 动态缓冲无上限） | 2026-09-09 | tests/lexer/test_long_string_line.al（通过，固定事实行为） |
| 16 | 运算符类型强制（§4.2 违反） | 中 | **open（修复方案已附；所有者确认按缺陷）** | `int/float/bool + str` 静默拼接（含 `+=`），§4.2 明文 error | 2026-09-10 | tests/type_annot/test_str_concat_error.al（RED） |
| 17 | 编译期类型校验完整性 | 中 | **open（修复方案已附）** | 注解校验三口子失效：普通重赋值 / 已有变量后缀注解 / fstr 初始化 | 2026-09-10 | tests/type_annot/test_annot_reassign_bypass.al、test_annot_postfix_bypass.al、test_annot_fstr_bypass.al（RED） |
| 18 | 编译期类型校验完整性 | 中 | **open（修复方案已附）** | `set[T]` 元素校验缺失（推断器对 Set 不收集元素） | 2026-09-10 | tests/type_annot/test_set_elem_validation.al（RED） |
| 19 | 编译期类型校验完整性 | 中 | **open（修复方案已附；SPEC 定案清单）** | 注解类型名合法性：未知名/类名静默 no-op，应编译报错 | 2026-09-10 | tests/type_annot/test_unknown_type_name.al、test_class_type_annot.al（RED） |
| 20 | 类型系统完整性（后补类型接线） | 中/低 | **open（所有者指示：仅立单不落守卫）** | `bytes` 变量注解路径零校验/推断器无 bytes 映射（返回路径已接线） | 2026-09-10 | 无守卫用例（证据与接线清单在 issue 单内） |
| 21 | 类型名拼写规范 | 低 | **open（修复方案已附；定案 string 别名合法）** | 大写变体两路径行为相反（var 放行/ret 强制），应统一拒绝并指引 | 2026-09-10 | tests/type_annot/test_capitalized_var_annot.al、test_capitalized_ret_annot.al（RED） |
| 22 | 编译期类型校验深度 | 中 | **open（修复方案已附）** | 混合列表通配推断匹配一切注解（`[1,"a"]` 过 `list[int]`） | 2026-09-10 | tests/type_annot/test_mixed_list_wildcard.al（RED） |
| 23 | 编译期类型校验深度 | 中 | **open（spec-first + 修复方案 ~45 行）** | `dict[K,V]` 参数不校验（定案：校验；SPEC §18.4 已声明目标态） | 2026-09-10 | tests/type_annot/test_dict_param_validation.al（RED） |

## 已验收（resolved）

> 报告者已于 2026-08-19 完成回归验收，全部转正。

| # | 说明 | 修复提交 | 验收结果 |
|---|------|---------|---------|
| 0 | 重构 ParseCallAndAttribute 统一字面量后缀处理（Issue 0/1 同根因） | 61548318 | `test_literal_receiver_method.al` PASS（exit=0） |
| 1 | 同上（字面量下标/切片后缀转正） | 61548318 | `test_literal_subscript.al` PASS（exit=0） |
| 2 | HeapFrame 持久化 thrownValue 跨协程 slice + GC 四路径清理 | 4fbc0b21 | `test_rethrow_loop.al` PASS（exit=0，-j 与 -j=disable）；ASan 0 泄漏 |
| 3 | ParseStdCinCout 空表达式防御（消除 SEGV） | bc94f6aa | `test_postfix_cout_reject.al` exit=1 + 明确错误，匹配 .expected |
| 4 | HandleArrayMethod 增加 len/length 属性提示分支 | e3c6c49b、9638e4fd | `test_array_method_len_call.al` exit=1 + `'len' is a property'` 提示，匹配 .expected |
| 5 | 核验 HEAD 已含正确 rfind 实现（5 个受影响测试全部 PASS） | a3d159e7（文档核验） | `test_str_find.al` PASS；naming/builtin/logging 全 PASS |
| 6 | POSIX/Windows 短选项等号参数统一剥离前导 `=` | ef34caf4 | 三平台（macOS/Linux/Windows）`-j=disable`/`-r=disable`/`-b=disable` 与长选项等价；jit-dump 确认禁用时无 trace |
| 7 | trace recorder 按录制期分支方向生成比较 guard（含 false-path 反转） | 29d4f5b1 | 三平台 7 个 guard 测试全 PASS（含蓝军新增 M=1000 录制期翻转守卫）；注释 `startPc_` 已修正 |
| 8 | x86 div/mod 寄存器保护、runtime fallback inlineSkipDepth、global typing、ARM64 status 32-bit LDR | e3433a21, 6344e9e | 三平台 33/33 JIT 全过；ARM64 3 个之前失败测试全部恢复（test_runtime_method_once=1500, test_jit_oop_basic=1125750, test_jit_oop_multi_call=4500）；benchmark 正确性全过 |

## 阶段 3 新增（2026-09-09，红方修复进行中）

- 阶段 3（词法/解析专项）新增 issue #9–#15：1 高（解析器深度嵌套 SIGSEGV）、4 中（Unicode 标识符、BOM、NUL 截断、尾点浮点误收）、2 低（消息质量、SPEC 4096 行上限）。全部附守卫用例与修复方案，完整清单见 `../stage3_report.md`。
- **红方修复完成（2026-09-10，待蓝军验收）**：#9–#15 全部合入，5 个 RED 守卫全部转正，每单一提交：`71cd0cc` #10 BOM、`edda335` #9 Unicode/XID+Tier2 caret、`b03a0bf` #11 深度上限(AL_PARSE_DEPTH)、`24c5a42` #13 尾点浮点、`7b68a3b` #14 消息质量、`9ef983e` #12 NUL 字节（kCacheVersion 保持 1）、`e02dac3` #15 SPEC、`01b8bdc` 风格。终态：主套件双轮均 752/735/17、SPEC 349/349、benchmark 无回归。各单详见 tofix_issue_9..15.md。
- **新立 issue #24（2026-09-10）**：上游 `0aa4f3d`/`2addb80`/`1a23b5d` 引入的 readRaw/readLine stdin 路径问题——macOS 上 4 个 readraw 测试 EOF 挂起（kqueue 对常规文件 WatchFd 成功、无 EOF 感知；Linux 同步回退故全绿）+ readLine 含原始字节行码位视图错位（len 4 vs 3）。见 `issue_24_stdin_eof_hang_readline_rawbytes_20260910.md`，open 待红方，不属阶段 3 范围（编号 #24：#16–#23 已被阶段 4 占用）。
- 配套 SPEC 刷新（2026-09-09 提交）：概述/§28.1 标识符 Unicode 支持声明、§17.5 源文件编码（新增）、§16.1.4+§9.3 `\xNN` 转义补文档。
- 测试布局：`tests/lexer/`（纯 token 层，20 用例）+ `tests/parser/`（块结构/语句形态/畸形输入/深度嵌套，23 用例）+ 优先级矩阵（operators）+ SPEC §17.5；两目录均已登记进 run.sh/run.ps1 类别表。

## 阶段 4 新增（2026-09-10，均 open 待红方合入；执行于 ~/repo/alang-tmp 隔离仓）

- 阶段 4（类型系统与语义专项）新增 issue #16–#23：中 6（str 拼接、注解三口子、set 元素、类型名合法性、dict 参数、混合通配）、中低 1（bytes 接线，无守卫）、低 1（大写变体）。阶段 4 原歧义项全部定案并写入 SPEC（§3.3.5/§18.4/§18.5），无 spec-ambiguous 遗留，见 `../stage4_report.md`。
- 新增 `tests/type_annot/`（23 文件：11 RED 守卫 + 12 正向）+ SPEC 同步 2 + void 排序补齐；类别表已登记。
- 主套件现状：752 项 / 735 过 / 17 失败 = 阶段 4 的 11 个 RED 守卫 + issue #24 的 6 个 macOS stdin 问题（阶段 3 的 5 个 RED 已全部转正）；SPEC 349/349。

## 验收说明

- 完整测试套件（`tests/run.sh --single`）：主套件 408/409、SPEC 298/298、单元测试 46/46。
- 唯一失败为 mem_suite 的 4 个 FAIL_LEAK（exception_churn / gc_upvalue_cycle / exception_rethrow / deep_return_forest）——经 **ASan 验证 0 泄漏错误**，判定为 macOS VmRSS 监控误判（内存峰值后未释放回 OS），非真实回归；与 CLAUDE.md「VmRSS 监控为 Linux 专属，macOS 不可靠」一致。
- mem_suite 其余 24 项 PASS，Cache 套件全 PASS。
