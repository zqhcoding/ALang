| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|# ALang 蓝军测试 Issue 汇总表
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|> 每发现问题单更新。状态：open / resolved / non-issue / ask。开发者修复后更新 `tofix_issue_N.md`，蓝军回归验收通过后重命名为 `tofix_issue_N_resolved.md` 并刷新状态。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| # | 分类 | 风险 | 状态 | 标题 | 日期 | 测试用例路径 |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）||---|------|------|------|------|------|--------------|
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 0 | 语法解析bug | 高 | **resolved**（2026-08-19 验收通过） | 字符串字面量接收者无法调用方法/访问属性（SPEC §9.6 示例全失败） | 2026-08-16 | tests/operators/test_literal_receiver_method.al |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 1 | 语法解析bug（静默错误） | 中 | **resolved**（2026-08-19 验收通过） | 字面量后接下标/切片后缀被静默丢弃或报错 | 2026-08-16 | tests/operators/test_literal_subscript.al |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 2 | 虚拟机运行时bug（异常×协程） | 高 | **resolved**（2026-08-19 验收通过） | 裸 rethrow 跨协程 slice 边界丢失异常值（catch 变量变 Invalid） | 2026-08-17 | tests/exception/test_rethrow_loop.al |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 3 | 语法解析健壮性（SEGV） | 高 | **resolved**（2026-08-19 验收通过） | 后缀 `<:`（`expr <:`）触发编译器 SEGV（null value 未防御） | 2026-08-17 | tests/error/test_postfix_cout_reject.al |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 4 | 错误信息质量 | 低 | **resolved**（2026-08-19 验收通过） | `.len()` 方法调用报误导性 "unknown array method 'len'" | 2026-08-17 | tests/error/test_array_method_len_call.al |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 5 | 字符串方法bug（v0.2回归） | 高 | **resolved**（2026-08-19 验收通过） | `str.rFind` 传参错误导致永远返回 -1，连锁破坏 logging 层级 + SPEC find/naming/builtin 5 个测试 | 2026-08-17 | tests/SPEC/9_string/6_methods/4_find/test_str_find.al 等 |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 6 | CLI 选项解析bug | 高 | **resolved**（2026-08-21 验收通过） | 短选项 `-j=disable` 未剥离前导 `=` → JIT 实际未禁用，`-r=disable`/`-b=disable` 同模式受影响 | 2026-08-19 | 见 issue_6_cli_short_option_eq_20260819.md（复现脚本内嵌） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 7 | JIT 正确性bug（guard side-exit） | **致命** | **resolved**（2026-08-21 验收通过） | `GUARD_CMP` 未在分支条件翻转时 side-exit → 循环内 `if` body 被永久跳过；翻转点=录制迭代时无限循环 | 2026-08-19 | tests/jit/test_guard_type_fail.al、tests/jit/test_guard_cmp_evict.al、test_guard_cmp_flip_at_record.al |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 8 | JIT 正确性bug（x86 div/mod、runtime fallback、global typing） | 高 | **resolved**（2026-08-21 三平台验收通过，116eb75 修复 ARM64 status 读取） | x86-64 挂起已修复；ARM64 `CALL_METHOD_RUNTIME` status 64 位读取 bug 已修复（LDR X16 → LDR W16）；三平台 33/33 JIT 全过 | 2026-08-20 | tests/jit/test_inline_threshold_exceed.al、test_runtime_method_once.al、test_runtime_global_method.al |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 9 | 词法/语言特性缺失（SPEC-实现差距） | 中 | **resolved**（2026-09-10 验收通过） | 标识符不支持 Unicode 字母（SPEC 已刷新为「支持」，实现 MatchName ASCII-only 待合入；AGENTS.md 既有 TODO） | 2026-09-09 | tests/lexer/test_unicode_identifier.al（守卫已转正）+ 4 新守卫 + ut/unicode |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 10 | 词法健壮性/跨平台互操作 | 中 | **resolved**（2026-09-10 验收通过） | 带 UTF-8 BOM 的源文件被拒（stdin/fs.readFile 均剥 BOM，唯独源文件不剥；Windows 工具链默认产出 BOM） | 2026-09-09 | tests/lexer/test_utf8_bom.al（守卫已转正） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 11 | 解析器健壮性（崩溃） | 高 | **resolved**（2026-09-10 验收通过） | 解析器递归无深度上限——深度嵌套输入 SIGSEGV（括号 ≥8000，Windows 1MB 栈 ~1000） | 2026-09-09 | tests/parser/test_deep_nesting_graceful.al（守卫已转正）+ test_deep_nesting_ok.al（正向） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 12 | 常量池/VM 比较语义（静默数据损坏） | 中 | **resolved**（2026-09-10 验收通过） | `\x00` 字面量连同后续字节被截断（Intern(const char*) strlen）+ 字符串比较按 string_view(c_str()) 截断（chr(0)=="" 为 true） | 2026-09-09 | tests/lexer/test_nul_byte_string.al（守卫已转正） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 13 | 词法/解析静默误收 | 中 | **resolved**（2026-09-10 验收通过） | 尾点浮点 `5.` 被静默误收（warning + exit 0，x 变 int 5；`.5` 反而被拒——非规范点形式行为矛盾） | 2026-09-09 | tests/lexer/test_trailing_dot_float_reject.al（守卫已转正） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 14 | 错误信息质量 | 低 | **resolved**（2026-09-10 验收通过） | 致命错误带 `warning:` 前缀 ×5、`unexcepted` 拼写 ×2、`1_000` 误导性 NameError、`.5` 消息笼统 | 2026-09-09 | tests/lexer/test_numeric_separator_reject.al（新增）、test_dot_leading_float_reject.expected（已按新消息同步） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 15 | SPEC-实现不一致 | 低 | **resolved**（2026-09-10 验收通过） | SPEC §22「单行最大长度 4096（词法器限制）」与实现不符（getline 动态缓冲无上限） | 2026-09-09 | tests/lexer/test_long_string_line.al（通过，固定事实行为） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 16 | 运算符类型强制（§4.2 违反） | 中 | **tofix**（2026-09-11 红方合入，待验收）| `int/float/bool + str` 静默拼接（含 `+=`），§4.2 明文 error | 2026-09-10 | tests/type_annot/test_str_concat_error.al（RED） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 17 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收） | 注解校验三口子失效：普通重赋值 / 已有变量后缀注解 / fstr 初始化 | 2026-09-10 | tests/type_annot/test_annot_reassign_bypass.al、test_annot_postfix_bypass.al、test_annot_fstr_bypass.al（RED） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| `set[T]` 元素校验缺失（推断器对 Set 不收集元素） | 2026-09-10 | tests/type_annot/test_set_elem_validation.al（RED） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 19 | 编译期类型校验完整性 | 中 | **open（修复方案已附；SPEC 定案清单）** | 注解类型名合法性：未知名/类名静默 no-op，应编译报错 | 2026-09-10 | tests/type_annot/test_unknown_type_name.al、test_class_type_annot.al（RED） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 20 | 类型系统完整性（后补类型接线） | 中/低 | **open（所有者指示：仅立单不落守卫）** | `bytes` 变量注解路径零校验/推断器无 bytes 映射（返回路径已接线） | 2026-09-10 | 无守卫用例（证据与接线清单在 issue 单内） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 21 | 类型名拼写规范 | 低 | **open（修复方案已附；定案 string 别名合法）** | 大写变体两路径行为相反（var 放行/ret 强制），应统一拒绝并指引 | 2026-09-10 | tests/type_annot/test_capitalized_var_annot.al、test_capitalized_ret_annot.al（RED） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 22 | 编译期类型校验深度 | 中 | **tofix**（2026-09-11 红方合入，待验收） | 混合列表通配推断匹配一切注解（`[1,"a"]` 过 `list[int]`） | 2026-09-10 | tests/type_annot/test_mixed_list_wildcard.al（RED） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 23 | 编译期类型校验深度 | 中 | **open（spec-first + 修复方案 ~45 行）** | `dict[K,V]` 参数不校验（定案：校验；SPEC §18.4 已声明目标态） | 2026-09-10 | tests/type_annot/test_dict_param_validation.al（RED） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|## 已验收（resolved）
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|> 报告者已于 2026-08-19 完成回归验收，全部转正。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| # | 说明 | 修复提交 | 验收结果 |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）||---|------|---------|---------|
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 0 | 重构 ParseCallAndAttribute 统一字面量后缀处理（Issue 0/1 同根因） | 5c9940ca | `test_literal_receiver_method.al` PASS（exit=0） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 1 | 同上（字面量下标/切片后缀转正） | 5c9940ca | `test_literal_subscript.al` PASS（exit=0） |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 2 | HeapFrame 持久化 thrownValue 跨协程 slice + GC 四路径清理 | 0f65b621 | `test_rethrow_loop.al` PASS（exit=0，-j 与 -j=disable）；ASan 0 泄漏 |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 3 | ParseStdCinCout 空表达式防御（消除 SEGV） | 40a101c2 | `test_postfix_cout_reject.al` exit=1 + 明确错误，匹配 .expected |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 4 | HandleArrayMethod 增加 len/length 属性提示分支 | b0e2e51e、1f9a513d | `test_array_method_len_call.al` exit=1 + `'len' is a property'` 提示，匹配 .expected |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 5 | 核验 HEAD 已含正确 rfind 实现（5 个受影响测试全部 PASS） | a9862f3d（文档核验） | `test_str_find.al` PASS；naming/builtin/logging 全 PASS |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 6 | POSIX/Windows 短选项等号参数统一剥离前导 `=` | cbd41e16 | 三平台（macOS/Linux/Windows）`-j=disable`/`-r=disable`/`-b=disable` 与长选项等价；jit-dump 确认禁用时无 trace |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 7 | trace recorder 按录制期分支方向生成比较 guard（含 false-path 反转） | 26c7c1c2 | 三平台 7 个 guard 测试全 PASS（含蓝军新增 M=1000 录制期翻转守卫）；注释 `startPc_` 已修正 |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 8 | x86 div/mod 寄存器保护、runtime fallback inlineSkipDepth、global typing、ARM64 status 32-bit LDR | 36d4d79a, 116eb75 | 三平台 33/33 JIT 全过；ARM64 3 个之前失败测试全部恢复（test_runtime_method_once=1500, test_jit_oop_basic=1125750, test_jit_oop_multi_call=4500）；benchmark 正确性全过 |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 9 | Unicode 标识符：XID 全表（Unicode 16.0.0，ALang 生成器 + 二分查找）、严格 RFC 3629 解码、关键字边界吃 XID_Continue（`ifπ` 整体标识符）、Tier-2 caret 宽度（line:col 保持字节偏移） | da981c8（配套 fb1eed5/bf51ca5/369916e UTF-8 语义与 fstr 行列修正） | `test_unicode_identifier.al` 转正；4 个新守卫全过（keyword_utf8_boundary/disallowed_symbol/invalid_utf8/error_caret）；ut/unicode 表边界 25+ 断言全过 |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 10 | 源文件首行 UTF-8 BOM 剥离（文件/字符串双来源；`common.h` 重读源行同步剥离保证 caret 对齐） | 93777da | `test_utf8_bom.al` 转正（BOM+`#!al` 共存）；正文 BOM 行为不变 |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 11 | 解析器递归深度上限 1000（4 收口点 DepthGuard，ParseUnary 双计已修正）+ `AL_PARSE_DEPTH` 严格校验可调 + MSVC `/STACK` 8MB | 9dd1ed4 | `test_deep_nesting_graceful.al` 转正（exit 1 + `nesting too deep (limit 1000)`）；`test_deep_nesting_ok.al` 保持通过；env 三形态实测（100 报错/2000 生效/非法回退，fresh 缓存下）；守卫 `.env` 钉限防污染 |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 12 | 常量携带长度（strLen 扩展 str/fstr，`ConstantString()` 贯通编译/缓存/VM）+ 比较全字节化（CompareSlots/COMPARE_OP/fused/contains/sort 全部脱离 strcmp，语义对齐 SlotEqual） | 8916536 | `test_nul_byte_string.al` 6 断言转正；`test_chr_nul_byte.al` 无回归；.alc 序列化往返在双轮套件验证（kCacheVersion 保持 1，双向兼容）；≥0x80 排序变更有记录且无回归 |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 13 | 尾点浮点词法期拒绝（`NumericLitError` 带外通道；覆盖 `5.`/`1.2.3`/`5.e3`/`5.toString()`） | af4edb1 | `test_trailing_dot_float_reject.al` 转正（exit 1 + `invalid float literal '5.'`）；UT 按 tofix 授权同步；`5.0`/`0.5`/方法链无回归 |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 14 | 消息质量批次：`unexcepted`→`unexpected`、致命路径去 `warning:` 前缀（点名 5 处 + 同类 3 处）、`1_000` 指引错误（NumericSeparator 通道）、`.5` 具体消息 | f681fc0 | 四项抽查全过（无前缀、新消息）；`test_dot_leading_float_reject.expected` 按 issue 预授权同步；`test_numeric_separator_reject.al` 新守卫通过 |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|| 15 | SPEC 三处「4096 单行上限」改为「无显式限制（getline 动态缓冲）」，实现不动，`test_long_string_line.al` 保留为绊线 | 633fb1a | SPEC §22/概述/§28.1 已核实；绊线测试通过 |
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|## 阶段 3 新增（2026-09-09 立单；2026-09-10 红方修复 + 蓝军验收闭环）
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|- 阶段 3（词法/解析专项）新增 issue #9–#15：1 高（解析器深度嵌套 SIGSEGV）、4 中（Unicode 标识符、BOM、NUL 截断、尾点浮点误收）、2 低（消息质量、SPEC 4096 行上限）。全部附守卫用例与修复方案，完整清单见 `../stage3_report.md`。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|- **红方修复完成（2026-09-10）**：#9–#15 全部合入，5 个 RED 守卫全部转正，每单一提交：`93777da` #10 BOM、`da981c8` #9 Unicode/XID+Tier2 caret、`9dd1ed4` #11 深度上限(AL_PARSE_DEPTH)、`af4edb1` #13 尾点浮点、`f681fc0` #14 消息质量、`8916536` #12 NUL 字节（kCacheVersion 保持 1）、`633fb1a` #15 SPEC。各单详见 tofix_issue_9..15_resolved.md。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|- **蓝军验收通过（2026-09-10）**：#9–#15 全部 resolved。验收执行：增量构建 → 5 个 RED 守卫转正 + 5 个 tofix 新守卫 + 2 项专项抽查全过 → 全套件双轮 752/735/17（17 = 阶段 4 的 11 个 RED + issue #24 的 6 个 macOS stdin，与台账精确一致，无意外失败）→ SPEC 349/349 → benchmark `--al-only --c-only` 全部正确性 PASS 且对照 2026-09-07 基线无回归（string/find、reverse、concat 与基线一致，memcmp 化的比较路径无代价）→ 代码审核 7 份 diff 通过（含 #12 缓存双向兼容论证、#11 四收口点与 ParseUnary 双计修正、#13 带外错误通道设计）。`AL_PARSE_DEPTH` 对 `.alc` 缓存命中模块不生效为编译缓存本质语义（缓存存在 ⇔ 源曾通过当时上限的编译；无解析即无递归可守卫），蓝军复核为自洽，非缺陷。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|- **终态重验（2026-09-10，基线 cfe3b18）**：VM 函数递归上限合入后全量重验——阶段 3 守卫全数复过（含 `AL_PARSE_DEPTH` 三形态 fresh 缓存探针与 `test_nesting_env_override` 生效值钉限）；双轮 **757/740/17** 台账精确不变（+5 = 4 新守卫 + ut/parser）；benchmark 无回归；阶段 3 验收结论不变。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|- **解析器与运行时递归守卫（2026-09-10）**：解析器嵌套深度上限 `AL_PARSE_DEPTH`（默认 1000）；新增 VM 帧深上限 `AL_RECURSION_LIMIT`（默认 10000，可捕获 RuntimeError，自递归快路径帧复用层级计入），env 严格解析抽至 `lang/common/env_limits.h` 共用。守卫：递归 ok/limit/catch ×3 + 解析 env override ×1 + graceful 消息钉满 + `tests/ut/parser`（边界/策略/Resolver）。SPEC §22 + §24.7 同步。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|- **新立 issue #24（2026-09-10）**：上游 `bf51ca5`/`fb1eed5`/`369916e` 引入的 readRaw/readLine stdin 路径问题——macOS 上 4 个 readraw 测试 EOF 挂起（kqueue 对常规文件 WatchFd 成功、无 EOF 感知；Linux 同步回退故全绿）+ readLine 含原始字节行码位视图错位（len 4 vs 3）。见 `issue_24_stdin_eof_hang_readline_rawbytes_20260910.md`，open 待红方，不属阶段 3 范围（编号 #24：#16–#23 已被阶段 4 占用）。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|- 配套 SPEC 刷新（2026-09-09 提交）：概述/§28.1 标识符 Unicode 支持声明、§17.5 源文件编码（新增）、§16.1.4+§9.3 `\xNN` 转义补文档。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|- 测试布局：`tests/lexer/`（纯 token 层，20 用例）+ `tests/parser/`（块结构/语句形态/畸形输入/深度嵌套，23 用例）+ 优先级矩阵（operators）+ SPEC §17.5；两目录均已登记进 run.sh/run.ps1 类别表。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|## 阶段 4 新增（2026-09-10，均 open 待红方合入；执行于 ~/repo/alang-tmp 隔离仓）
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|- 阶段 4（类型系统与语义专项）新增 issue #16–#23：中 6（str 拼接、注解三口子、set 元素、类型名合法性、dict 参数、混合通配）、中低 1（bytes 接线，无守卫）、低 1（大写变体）。阶段 4 原歧义项全部定案并写入 SPEC（§3.3.5/§18.4/§18.5），无 spec-ambiguous 遗留，见 `../stage4_report.md`。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|- 新增 `tests/type_annot/`（23 文件：11 RED 守卫 + 12 正向）+ SPEC 同步 2 + void 排序补齐；类别表已登记。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|- 主套件现状：752 项 / 735 过 / 17 失败 = 阶段 4 的 11 个 RED 守卫 + issue #24 的 6 个 macOS stdin 问题（阶段 3 的 5 个 RED 已全部转正）；SPEC 349/349。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|## 验收说明
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|- 完整测试套件（`tests/run.sh --single`）：主套件 408/409、SPEC 298/298、单元测试 46/46。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|- 唯一失败为 mem_suite 的 4 个 FAIL_LEAK（exception_churn / gc_upvalue_cycle / exception_rethrow / deep_return_forest）——经 **ASan 验证 0 泄漏错误**，判定为 macOS VmRSS 监控误判（内存峰值后未释放回 OS），非真实回归；与 CLAUDE.md「VmRSS 监控为 Linux 专属，macOS 不可靠」一致。
| 18 | 编译期类型校验完整性 | 中 | **tofix**（2026-09-11 红方合入，待验收）|- mem_suite 其余 24 项 PASS，Cache 套件全 PASS。
