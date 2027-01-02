# ALang 审计方测试 Issue 汇总表

> 每发现问题单更新。状态：open / resolved / non-issue / ask。开发者修复后更新 `tofix_issue_N.md`，审计方回归验收通过后重命名为 `tofix_issue_N_resolved.md` 并刷新状态。**取号**：`issue_N_*` 与 `tofix_issue_N*`（含 `_resolved`）共享同一序号空间，新编号 = 两族现有最大编号 + 1，须数值提取后取最大——字典序（`ls | sort | tail`）会把小号误判为最大，禁用。命名与流转协议见 `../README.md` §3.2。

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
| 8 | JIT 正确性bug（x86 div/mod、runtime fallback、global typing） | 高 | **resolved**（2026-08-21 三平台验收通过，116eb75 修复 ARM64 status 读取） | x86-64 挂起已修复；ARM64 `CALL_METHOD_RUNTIME` status 64 位读取 bug 已修复（LDR X16 → LDR W16）；三平台 33/33 JIT 全过 | 2026-08-20 | tests/jit/test_inline_threshold_exceed.al、test_runtime_method_once.al、test_runtime_global_method.al |
| 9 | 词法/语言特性缺失（SPEC-实现差距） | 中 | **resolved**（2026-09-10 验收通过） | 标识符不支持 Unicode 字母（SPEC 已刷新为「支持」，实现 MatchName ASCII-only 待合入；AGENTS.md 既有 TODO） | 2026-09-09 | tests/lexer/test_unicode_identifier.al（守卫已转正）+ 4 新守卫 + ut/unicode |
| 10 | 词法健壮性/跨平台互操作 | 中 | **resolved**（2026-09-10 验收通过） | 带 UTF-8 BOM 的源文件被拒（stdin/fs.readFile 均剥 BOM，唯独源文件不剥；Windows 工具链默认产出 BOM） | 2026-09-09 | tests/lexer/test_utf8_bom.al（守卫已转正） |
| 11 | 解析器健壮性（崩溃） | 高 | **resolved**（2026-09-10 验收通过） | 解析器递归无深度上限——深度嵌套输入 SIGSEGV（括号 ≥8000，Windows 1MB 栈 ~1000） | 2026-09-09 | tests/parser/test_deep_nesting_graceful.al（守卫已转正）+ test_deep_nesting_ok.al（正向） |
| 12 | 常量池/VM 比较语义（静默数据损坏） | 中 | **resolved**（2026-09-10 验收通过） | `\x00` 字面量连同后续字节被截断（Intern(const char*) strlen）+ 字符串比较按 string_view(c_str()) 截断（chr(0)=="" 为 true） | 2026-09-09 | tests/lexer/test_nul_byte_string.al（守卫已转正） |
| 13 | 词法/解析静默误收 | 中 | **resolved**（2026-09-10 验收通过） | 尾点浮点 `5.` 被静默误收（warning + exit 0，x 变 int 5；`.5` 反而被拒——非规范点形式行为矛盾） | 2026-09-09 | tests/lexer/test_trailing_dot_float_reject.al（守卫已转正） |
| 14 | 错误信息质量 | 低 | **resolved**（2026-09-10 验收通过） | 致命错误带 `warning:` 前缀 ×5、`unexcepted` 拼写 ×2、`1_000` 误导性 NameError、`.5` 消息笼统 | 2026-09-09 | tests/lexer/test_numeric_separator_reject.al（新增）、test_dot_leading_float_reject.expected（已按新消息同步） |
| 15 | SPEC-实现不一致 | 低 | **resolved**（2026-09-10 验收通过） | SPEC §22「单行最大长度 4096（词法器限制）」与实现不符（getline 动态缓冲无上限） | 2026-09-09 | tests/lexer/test_long_string_line.al（通过，固定事实行为） |
| 16 | 运算符类型强制（§4.2 违反） | 中 | **resolved**（2026-09-11 验收通过） | `int/float/bool + str` 静默拼接（含 `+=`），§4.2 明文 error | 2026-09-10 | tests/type_annot/test_str_concat_error.al（已转正） |
| 17 | 编译期类型校验完整性 | 中 | **resolved**（2026-09-11 验收通过） | 注解校验三口子失效：普通重赋值 / 已有变量后缀注解 / fstr 初始化 | 2026-09-10 | tests/type_annot/test_annot_reassign_bypass.al、test_annot_postfix_bypass.al、test_annot_fstr_bypass.al（已转正） |
| 18 | 编译期类型校验完整性 | 中 | **resolved**（2026-09-11 验收通过） | `set[T]` 元素校验缺失（推断器对 Set 不收集元素） | 2026-09-10 | tests/type_annot/test_set_elem_validation.al（已转正） |
| 19 | 编译期类型校验完整性 | 中 | **resolved**（2026-09-11 验收通过） | 注解类型名合法性：未知名/类名静默 no-op，应编译报错 | 2026-09-10 | tests/type_annot/test_unknown_type_name.al、test_class_type_annot.al（已转正） |
| 20 | 类型系统完整性（后补类型接线） | 中/低 | **resolved**（2026-09-11 验收通过） | `bytes` 变量注解路径零校验/推断器无 bytes 映射（返回路径已接线） | 2026-09-10 | tests/type_annot/test_bytes_annotation.al（修复时补，已转正）+ test_bytes_annotation_ok.al（正向） |
| 21 | 类型名拼写规范 | 低 | **resolved**（2026-09-11 验收通过） | 大写变体两路径行为相反（var 放行/ret 强制），应统一拒绝并指引 | 2026-09-10 | tests/type_annot/test_capitalized_var_annot.al、test_capitalized_ret_annot.al（已转正） |
| 22 | 编译期类型校验深度 | 中 | **resolved**（2026-09-11 验收通过） | 混合列表通配推断匹配一切注解（`[1,"a"]` 过 `list[int]`） | 2026-09-10 | tests/type_annot/test_mixed_list_wildcard.al（已转正） |
| 23 | 编译期类型校验深度 | 中 | **resolved**（2026-09-11 验收通过） | `dict[K,V]` 参数不校验（结论：校验；SPEC §18.4 已声明目标态） | 2026-09-10 | tests/type_annot/test_dict_param_validation.al（已转正） |
| 24 | VM stdin 输入路径 | 高 | **resolved**（2026-09-11 验收通过） | macOS kqueue 对常规文件 stdin 无 EOF 边沿 → 四读路径挂起；readLine 终止符跨平台不一致 | 2026-09-10 | tests/io/test_readraw_*.al、test_readline_invalid_utf8.al（已转正） |
| 25 | 编译期类型校验完整性（#19 延伸） | 低 | **resolved**（2026-09-11 验收通过）（单据合并于 tofix_issue_25_resolved.md，无独立 issue 文件——协议偏差注记 2026-11-16 补录） | 参数化注解参数名不查合法性（`list[foo]` 放行）+ 多参位置形态溢出元素不校验 + 嵌套参数仅查一层 | 2026-09-11 | tests/type_annot/test_param_name_legality.al、test_positional_overflow.al、test_nested_param_legality.al、test_nested_param_case_guide.al、test_nested_param_mismatch.al、test_nested_param_ok.al（已转正） |
| 26 | VM stdin 输入路径（#24 同族） | 中 | **resolved**（2026-09-11 验收通过） | 非常规文件字符设备 stdin（`< /dev/null` 类）四读路径 EOF 挂起——kqueue 接受 char 设备注册但永无 EOF 边沿；静态核实为既有限缺口（修复前后一致），非 #24 回归 | 2026-09-11 | tests/io/test_stdin_devnull_eof.al（自含 os.popen 守卫，已转正）；见 `issue_26_devnull_stdin_eof_hang_20260911.md` 与 `tofix_issue_26.md` |
| 27 | 编译期类型校验完整性（#19/#25 同域延伸） | 低 | **resolved**（2026-09-11 验收通过） | multi-assign 带注解目标完全跳过 mismatch 校验（flat 与嵌套均静默放行），与单变量声明/声明后赋值路径分叉；静态核实为史前缺口（a286ee88 仅替换解析块，store 发射未动，非其引入），不在 #25 声明范围 | 2026-09-11 | tests/type_annot/test_multiassign_annot_mismatch.al、test_multiassign_annot_nested_mismatch.al、test_multiassign_annot_reassign_mismatch.al、test_multiassign_annot_ok.al（已转正）；SPEC §3.2.1 已刷新；见 `issue_27_multiassign_annot_mismatch_20260911.md` 与 `tofix_issue_27.md` |
| 28 | 编译器崩溃（类继承×原生类） | 高 | **resolved**（2026-09-12 修复完成，见文末专项小节） | `class MyErr(Exception) {}` 仅定义即 SEGFAULT（原生基类 classCodeIndex 哨兵被解引用） | 2026-09-11 | 复现命令内嵌于 issue 单（无守卫） |
| 29 | 原生模块崩溃/契约失守（fs.walk） | 高 | **resolved**（2026-09-12 修复完成，见文末专项小节） | fs.walk 根级 EACCES → terminate() abort；子级 EACCES 静默截断遍历（SPEC 承诺 PermissionError/跳过均未兑现） | 2026-09-11 | 复现命令内嵌于 issue 单（无守卫） |
| 30 | 虚拟机运行时 bug（异常×模块帧） | 高 | **resolved**（2026-09-12 修复完成，见文末专项小节） | 模块顶层 catch 中裸 `throw` 重抛丢失当前异常（SystemExit 退出码不传播，降级空 RuntimeError exit 1） | 2026-09-11 | 复现命令内嵌于 issue 单（无守卫） |
| 31 | SPEC 一致性（§4.2 强制表） | 中高 | **resolved**（2026-09-12 修复完成，见文末专项小节） | bool 算术"视为 0/1"实为 TypeError；列表行与特殊行为互斥+list+标量追加未记载；比较表 570 行损坏 | 2026-09-11 | reviews/spec_audit_20260911.md §BC2 |
| 32 | SPEC 一致性（优先级/措辞族） | 中 | **resolved**（2026-09-12 修复完成，见文末专项小节） | &&/\|\| 实为两档；§15"最低"重复；链式比较标题误导（静默 (a<b)<c）；带余除法术语等 | 2026-09-11 | reviews/spec_audit_20260911.md §E |
| 33 | SPEC 一致性（I/O 运算符） | 高 | **resolved**（2026-09-12 修复完成，见文末专项小节） | §4.8.2/§16.7 主示例 `name = >:input` 不可用（赋值目标静默丢弃）；input() 与 >: x 差异未区分 | 2026-09-11 | reviews/spec_audit_20260911.md §BC1 |
| 34 | SPEC 一致性（迭代章） | 中 | **resolved**（2026-09-12 修复完成，见文末专项小节） | range 非惰性；for-in 抛 TypeError 非 RuntimeError；continue 残句；函数作用域 import 遮蔽例外 | 2026-09-11 | reviews/spec_audit_20260911.md §BC3 |
| 35 | SPEC 一致性（默认参数） | 中 | **resolved**（2026-09-12 修复完成，见文末专项小节） | `F(a=1,b)` 实为合法；void 技巧需显式传 void；fstr 默认值实为支持；6.2.2 编号断档 | 2026-09-11 | reviews/spec_audit_20260911.md §BC4 |
| 36 | SPEC 一致性（类章） | 中 | **resolved**（2026-09-12 修复完成，见文末专项小节） | type(e).name 四处两说（§27.7 示例按原文必失败）；原生类命名参数实为支持；私有仅 this 接收者 | 2026-09-11 | reviews/spec_audit_20260911.md §BC12 |
| 37 | SPEC 一致性（容器示例） | 中 | **resolved**（2026-09-12 修复完成，见文末专项小节） | §8.7/§10.5/§11.3 示例函数名大小写 9 处 NameError；reduce 16→25；§11.3.13 集合漏引号 | 2026-09-11 | reviews/spec_audit_20260911.md §D |
| 38 | SPEC 一致性（字符串/切片） | 中 | **resolved**（2026-09-12 修复完成，见文末专项小节） | dict.slice(start,end,step) 不存在（仅键列表）；strict decode 抛 ValueError 非 RuntimeError | 2026-09-11 | reviews/spec_audit_20260911.md §BC5 |
| 39 | SPEC 一致性（模块体系） | 中低 | **resolved**（2026-09-12 修复完成，见文末专项小节） | 路径导入实会回退入口目录（§12.1.13 为假）；§12.2 缺 `;`；shebang 自相矛盾；参数注解仅语法 | 2026-09-11 | reviews/spec_audit_20260911.md §E |
| 40 | SPEC 一致性（socket 模块） | 高 | **resolved**（2026-09-12 修复完成，见文末专项小节） | setSockOpt/getSockOpt 虚构 API 4 处；tcpSend/udpBind 双模式误标；OverflowError 无支撑 | 2026-09-11 | reviews/spec_audit_20260911.md §BC6 |
| 41 | SPEC 一致性（http 模块） | 高 | **resolved**（2026-09-12 修复完成，见文末专项小节） | http.get `headers` 参数不存在；客户端函数"全阻塞"误标；serve"永不恢复"对 handler 模式不成立 | 2026-09-11 | reviews/spec_audit_20260911.md §BC7 |
| 42 | SPEC 一致性（re/math） | 中 | **resolved**（2026-09-12 修复完成，见文末专项小节） | `\w \d \s` 未开 UCP 仅 ASCII（"按码点处理"失实）；math 概括句与自身函数表矛盾 | 2026-09-11 | reviews/spec_audit_20260911.md §E |
| 43 | SPEC 一致性（fs/path） | 高 | **resolved**（2026-09-12 修复完成，见文末专项小节） | readFile BOM/touch mtime 未实现；expandUser 抛 OSError vs "原样返回"；isLink 反述；readLine 4KB；path.sep 始终为 `/`；§12.3.0 ResolvePath 自相矛盾 | 2026-09-11 | reviews/spec_audit_20260911.md §BC8 |
| 44 | SPEC 一致性（time/os/sys/argv） | 中 | **resolved**（2026-09-12 修复完成，见文末专项小节） | pty sleep(100) 旧语义；popen ProcessError 矛盾；getTermSize/chmod/ppid/os.sleep 失实；`--` argv 规则过宽；argv[0] 绝对路径 | 2026-09-11 | reviews/spec_audit_20260911.md §E |
| 45 | SPEC 一致性（环境变量/logging） | 中低 | **resolved**（2026-09-12 修复完成，见文末专项小节） | getEnv 未设置返 void 非 ""；ALANG_DUMP_DIR 未记载；§12.4.1 私有注记否定 §7.10；根日志器默认未更新 | 2026-09-11 | reviews/spec_audit_20260911.md §E |
| 46 | SPEC 一致性（pty/debug） | 中 | **resolved**（2026-09-12 修复完成，见文末专项小节） | Windows 未注册 fileno/readBytes；read 上限 65535 非 65536；§12.3.13/14 编号倒置；占位引用 | 2026-09-11 | reviews/spec_audit_20260911.md §E |
| 47 | SPEC 一致性（协程） | 中 | **resolved**（2026-09-12 修复完成，见文末专项小节） | §13.3 与 §13.7 输入语义两说（实现=WAITING 事件驱动，非 SUSPENDED）；状态表漏 yield 来源 | 2026-09-11 | reviews/spec_audit_20260911.md §BC10 |
| 48 | SPEC 一致性（§18 内置函数） | 中 | **resolved**（2026-09-12 修复完成，见文末专项小节） | assert/input()/print sep-end/dict 奇参 TypeError/open 需 import/eval 不可捕获/any-all 缺失/yield 误称等 | 2026-09-11 | reviews/spec_audit_20260911.md §BC11 |
| 49 | SPEC 一致性（异常目录） | 中 | **resolved**（2026-09-12 修复完成，见文末专项小节） | 除零消息 "should not div 0"；catch RuntimeError 迁移注记误导；strerror/.signal 无实现；§27.7 小写断言必失败 | 2026-09-11 | reviews/spec_audit_20260911.md §E |
| 50 | SPEC 一致性（架构文档） | 高（文档） | **resolved**（2026-09-12 修复完成，见文末专项小节） | §22.3 Slot 标签表 4 值错位+缺 7 行；§21.3 strVal 注释诱导 double-free；§20.1 旧哈希描述；JIT 寄存器 8/10；约 15 处陈旧行号 | 2026-09-11 | reviews/spec_audit_20260911.md §BC9 |
| 51 | 编译器正确性（loop patching × 嵌套函数） | 高 | **resolved**（2026-09-15 审计方验收通过） | 循环体内嵌套/匿名函数中的 break/continue 跨 code object 改写外层指令 offset → 运行期 `IndexError: constant pool index N out of bounds`（报错位置错位、任何调用前即崩）；期望编译期拒绝 | 2026-09-13 | tests/control_flow/test_break_in_nested_func.al、test_break_in_anon_func.al（守卫已转正） |
| 52 | 编译器/VM 正确性（loop jump × try handler） | 高 | **resolved**（2026-09-15 审计方验收通过） | try 体内 break/continue 弹掉该 try 的 handler，循环后同 try 区域内 throw 逃逸 catch（continue 末轮同族）；handler 生命周期应限于循环体内部自开的 try | 2026-09-13 | tests/control_flow/test_break_in_try_body.al、test_continue_in_try_last_iter.al（守卫已转正） |
| 53 | 编译器正确性（隐式 return 判定） | 高 | **resolved**（2026-09-15 审计方验收通过） | 全部 return 路径位于 if 内（无尾部 return）的函数缺隐式 void return → false 路径帧回收不压值，调用方 `RuntimeError: stack is empty`（§5.4.6 违反） | 2026-09-13 | tests/functions/test_implicit_void_return.al（守卫已转正） |
| 54 | 编译器正确性（range 特化 lowering） | 中 | **resolved**（2026-09-15 审计方验收通过） | `for i : range(n)` 1 参特化每轮重估上界（活上界）且元素即计数器（体内赋值截断循环）——违反 §5.2.3 物化语义、与 2 参快照形态分叉 | 2026-09-13 | tests/control_flow/test_range_single_form_semantics.al（守卫已转正） |
| 55 | VM 正确性（条件真值 × NUL 字符串） | 低 | **resolved**（2026-09-15 审计方验收通过） | 真值判断用 strlen，NUL 开头的非空字符串判 falsy（`"\x00"` len=1 → falsy）——违反非空即真；#12 strLen 已贯通，真值为遗漏站点 | 2026-09-13 | tests/control_flow/test_nul_string_truthiness.al（守卫已转正） |
| 56 | VM 正确性（协程异常传播契约）+ spec-ambiguous | 中 | **resolved**（2026-09-15 审计方验收通过） | 故障协程三形态：① `.result` 非幂等（第二次返回原始异常值不重抛）② 无人观察的故障在调度点杀死进程、可捕性竞速 ③ 无故障态标识（done 混同）；§13.6 未定义 (b)(c) | 2026-09-13 | tests/coroutine/test_coro_fault_result_idempotency.al（FAIL）+ test_coro_fault_unobserved_fatal.al（现状钉，PASS）+ 2 SPEC 看护（已保存到仓库） |
| 57 | 错误消息质量（#14 同族）× 解析器 | 低 | **resolved**（2026-09-15 审计方验收通过） | 位置实参跟随关键字实参仅 `warning:` + 静默致命 rc=1（无错误消息）；SPEC §6.3.5 定性编译错误 | 2026-09-13 | tests/functions/test_positional_after_keyword.al（守卫已转正，消息去前缀） |
| 58 | 解析器语法覆盖（后缀调用 × 下标） | 低 | **resolved**（2026-09-15 审计方验收通过） | `arr[0]()` / `d["k"](21)` 解析错误（`can not handle token: ( `），`(arr[0])()` 括号绕行可用——函数一等值链路在解析层断开 | 2026-09-13 | tests/functions/test_subscript_call.al（守卫已转正） |
| 59 | SPEC 歧义（作用域/函数语义四处） | 低 | **resolved**（2026-09-15 审计方验收通过） | A1 块级作用域=函数级模型未声明；A2 容器参数引用语义未声明；A3 extern 未知名字=创建全局未定义；A4 for-in 元素复用既有绑定未声明——均已有契约测试 | 2026-09-13 | tests/control_flow/test_block_scope_visibility.al、test_shadowing_basics.al、tests/functions/test_container_param_semantics.al、test_extern_edges.al（全部 PASS） |
| 60 | VM 资源生命周期（退出路径 × 原生附属数据） | 低 | **resolved**（2026-09-15 审计方例外授权合入析构器修复；LSan 终验 0 泄漏 + 基线对照完成） | `Object` 无显式析构器，裸 `new WaitGroupData` 仅由 UnrefChildSlots/ClearChildSlots 释放；ReleaseAll（~VM）跳过二者 → 存活至退出的 waitGroup 泄漏 4×32B | 2026-09-15 | tests/coroutine/test_waitgroup.al（LSan 守卫） |
| 61 | 原生模块资源生命周期（socket 句柄无 finalize） | 低-中 | **resolved**（2026-09-15 开发方修复 `96bd9247`（历史重写前 `799b03de`）：udpBind 容器化 + tcpListen 命名空间注册表关停扫除，fire-and-forget 语义保留；审计方验收 0 泄漏） | `tcpListen`/`udpBind` 返回裸 PTR `SocketContext`（无 `__finalize`），持有至退出或丢弃未 close 即泄漏 128B/个 + fd | 2026-09-15 | tests/socket/test_hold_listener_exit.al、test_hold_udp_exit.al、test_handle_container_semantics.al |
| 62 | 原生模块资源生命周期（sys init strdup） | 低-中 | **resolved**（2026-09-15 开发方修复 `1b4c5dcb`（历史重写前 `f82351a7`）：SysExecutablePath 返回 std::string，内部值不过 MakeString；纪律写入 SPEC §21.6，审计方验收 0 泄漏） | `LangModuleInit → SysPath → SysExecutable → ApiMakeString`（strdup）返回字符串无所有权接管——每次 `import sys`（含经 stdlib 传递，如 logging）泄漏 39B；行为面无损（release rc=0） | 2026-09-15 | tests/functions/test_keyword_args.al（既有测试即复现，Linux ASan + 验证） |
| 63 | 原生模块资源生命周期（MakeString/MakeBytes 孤儿 × 九类 + harness 缺口） | 低-中 | **resolved**（2026-09-15 开发方五提交修复九类 + harness `ldd` 预载缺口（`1d72f0af`/`feb65c91`/`17486d4f`/`6e17c3e3`/`34d623a4` + `bcc1983b`/`d01d4a76`）；2026-09-16 审计方验收：代码审核 + Linux 权威验证独立复跑泄漏命中 0、843/845（2 项既有抖动独立复跑过）+ SPEC 357/357） | 两层根因：① MakeString/MakeBytes 堆副本未登记调用范围跟踪集合，未转换孤儿槽泄漏（ThrowTypedErrorEx 扩展属性 strdup、fs readBytes 中转等——即 SPEC §21.6 规则 7 异常豁口的实现缺口）；② 模块侧退出/异常竞态九类（pcre2 异常跳 free、http marshal/in-flight worker、fs 异步上下文孤儿、覆盖孤儿 ×2、errorType strdup 字面量） | 2026-09-15 | 泄漏验证即回归面（Linux ASan 默认判定、无豁免）；九类逐栈归因见 `issue_63_makestring_makebytes_orphan_leak_20260915.md` 与 `tofix_issue_63_resolved.md` |
| 64 | 编译器正确性（AugAssign 下标目标） | 高 | **resolved**（2026-09-18 开发方修复 `49d2b81f`；2026-09-19 审计方验收通过，守卫转正） | `a[0] += 5` / `a[i] *= 10` / `d["x"] += 2` / `d[k] += 7` 全部编译运行成功但静默丢弃计算结果、目标不更新——CompileAugAssign 无 Subscript 分支落空返回 | 2026-09-17 | tests/operators/test_augassign_subscript.al（已转正） |
| 65 | VM 容器语义（InstStoreSubscript 写路径） | 高 | **resolved**（2026-09-18 开发方修复 `ee50476e`；2026-09-19 审计方验收通过，守卫转正） | 三缺陷同根：负越界下标写静默钳 0（读路径抛 IndexError，读写分叉）；正下标无上界自动扩容（`b[1000000]=7` 单语句撑百万元素）；扩容填充 `<invalid>` 槽进入用户数据（int 模式填 0，两模式不一致）——修复后负越界抛 IndexError、扩容填 0、加 1M 上限 | 2026-09-17 | tests/array/test_list_store_oob.al（已转正） |
| 66 | VM 容器方法（min/max × sort 排序矛盾） | 中 | **resolved**（2026-09-18 开发方修复 `fc44d17f`；2026-09-19 审计方验收通过，守卫转正） | 混合列表 min()/max() 用 SlotType 枚举 tag 序（bool<int<float<str），与 sort() 的 SPEC 规则 int<float<string<bool 矛盾：`[3,1.5,"b",true,"a",2].min()` → true、max() → "b"——修复为共享 typeRank 比较器 | 2026-09-17 | tests/array/test_list_minmax_typerank.al（已转正） |
| 67 | VM 迭代协议（for-in × dict） | 中 | **resolved**（2026-09-18 开发方修复 `605aee73`；2026-09-19 审计方验收通过，守卫转正 + SPEC §5.2.2 五形态同步） | `for k : d` 直接迭代被拒（TypeError），SPEC §10.4 明文按插入序产出键；`iter(d)` 可用证明协议已存在仅分发未覆盖——修复为游标直入插入序条目存储；set 维持拒绝（§5.2.2 封闭清单）；阶段 5 拒绝契约测试按 tofix 流程同步 | 2026-09-17 | tests/dict/test_dict_for_in_direct.al（已转正）+ tests/control_flow/test_forin_dict_set_reject.al（同步） |
| 68 | 内置函数（str × float 渲染分叉） | 中 | **resolved**（2026-09-18 开发方修复 `c1dba000`；首轮阻塞于 conv_int_str +555% 性能回归，`21a100d8` 恢复 int 快路径后 2026-09-19 审计方验收通过） | str(float) 用 std::to_string（%f 定长 6 位），SPEC §18.6 明文用 ToString：`str(4.0)`="4.000000" 而 print/插值/fstr="4"、`str(1e20)` 定长 26 字符——统一走 ToString；两个 %f 旧断言按授权同步 | 2026-09-17 | tests/builtin/test_str_float_tostring.al（已转正） |
| 69 | VM 容器语义（dict/set 键合法性） | 中 | **resolved**（2026-09-18 开发方修复 `2599f701`；2026-09-19 审计方验收通过，守卫转正，mem_suite 连带同步 `2ad95e11`） | 嵌套 list 键/元素在 dict()/set()/字面量/下标写全部被接受（SPEC §18.6 明文 TypeError）；身份 hash 使内容相等查找 miss、变异键搁浅条目——统一合法性谓词覆盖全部五处分发点（含两条快路径 + BUILTIN_ADD 融合指令），bytes/type 键转正 | 2026-09-17 | tests/dict/test_dict_list_key_reject.al（已转正） |
| 70 | VM 语义一致性（not × 条件真值分叉） | 中低 | **resolved**（2026-09-18 开发方修复 `8fde977a`；2026-09-19 审计方验收通过，守卫转正） | `not ""` 抛 TypeError 而条件上下文空串为 falsy（InstUnaryNot 仅 bool/int/float，InstJumpFalse 另支持 str/bytes）——提取共享真值表驱动 JumpTrue/False/UnaryNot 三站点；SPEC §4.5.3 补真值域声明 | 2026-09-17 | tests/operators/test_not_truthiness.al（已转正） |
| 71 | 诊断质量（编译/VM 消息四项） | 低 | **resolved**（2026-09-18 开发方修复 `45280d1b`；2026-09-19 审计方验收通过，双守卫转正） | (a) 切片赋值拒绝走 LOG_E+exit 无源位置诊断；(b) 融合常量二元指令文案与普通路径分叉（"binary add const with unsupported type"）；(c) 字符串下标写报 "list subscript" 误导；(d) 字符串 `.len()` 缺 #4 式 property 提示——四项全修；切片赋值守卫 .expected 行号 5→6 按流程同步 | 2026-09-17 | tests/error/test_slice_assign_diagnostic.al+.expected（已转正）、tests/error/test_operator_msg_quality.al（已转正） |
| 72 | SPEC 文档同步（dict 奇参错误类型） | 低 | **resolved**（2026-09-18 SPEC 修订 `facde1e6`；2026-09-19 审计方验收通过） | §18.6 内部矛盾：概览表 TypeError（与实现一致）vs 异常清单 ValueError——按实现修订为 TypeError | 2026-09-17 | tests/builtin/test_dict_ctor.al（既有，PASS） |
| 73 | 编译器优化 × 内建语义（id() 语句级 CSE） | 低 | **non-issue 确认**（2026-09-19 审计方复核：字节码无 CSE + CPython 同为 True，归因勘误成立，无实现改动） | 字节码核实两套调用序列全部在场（无 CSE）；`id([1])==id([1])` true 系第一临时对象在第二次构造前已按引用计数释放、Slab 分配器重用同址所致（两 id 采样间对象从未共存），与 CPython 行为一致；命名变量/别名对照全部正常 | 2026-09-17 | tests/builtin/test_builtin_misc_battery.al（GREEN 钉命名变量契约）；归因详见 `tofix_issue_73.md` |
| 74 | 可移植性（Windows 构建断裂） | 高 | **resolved**（2026-09-18 开发方修复 `21146039`；2026-09-19 Windows 实机构建 RC=0 + 开发方套件 909/909 + 审计方复验守卫全过） | `f935e324` 在 CompleteParkedStdoutWrites 无条件使用 POSIX `STDOUT_FILENO`/`::write` → MSVC error C2065，master 在 Windows 无法编译——drain 写平台分流（_write/_fileno），park 路径本就 POSIX 专属、Windows 语义不变 | 2026-09-18 | Windows MSVC 构建即守卫（error C2065）；详见 `issue_74_windows_build_stdout_fileno_20260918.md` 与 `tofix_issue_74.md` |
| 75 | VM 异常类型过滤 | 中 | **resolved**（2026-09-27 审计方验收通过，守卫转正；双轮 1012/1012） | `catch e : list/dict/set/<类名>` 全部 miss（InstTypeCheck 用 GetSlotTypeStr，SlotObject 一律 "object"；与 type().name 解析链分叉）——容器/类实例抛出值的类型过滤不可用 | 2026-09-23 | tests/exception/test_typed_catch_container.al（RED） |
| 76 | 解析器（throw 语句边界） | 低-中 | **resolved**（2026-09-27 审计方验收通过，守卫转正；双轮 1012/1012） | `throw [1,2]` 编译为裸 rethrow（静默重抛在途异常/无在途时报 rethrow no active）；`throw {"k":1}` 误报 invalid type annotation——§18.1.1 任意值缺口 | 2026-09-23 | tests/exception/test_throw_container_literal.al（RED）+ tests/error/test_throw_dict_literal_compile.al（现状钉） |
| 77 | 解析器 / SPEC-实现差距 | 低 | **resolved**（2026-09-27 审计方验收通过，守卫转正；双轮 1012/1012） | `catch e : function` 解析拒绝（§18.1.5 值类型清单明文含 function） | 2026-09-23 | tests/exception/test_catch_function_filter.al（RED） |
| 78 | SPEC 文档同步 | 低 | **resolved**（2026-09-27 审计方验收通过，守卫转正；双轮 1012/1012） | SPEC §18.1.5 规则 6 称「finally 内 return 吞异常未实现」，实现已实现且有测试固定——文档与实现相反；test_exception_types.al:4 注释同过期 | 2026-09-23 | tests/exception/test_finally_edge_cases.al case 5（既有 PASS，即证据） |
| 79 | VM 诊断 / SPEC 一致性 | 低-中 | **resolved**（2026-09-27 审计方验收通过，守卫转正；双轮 1012/1012） | 未捕获报告格式漂移：Exception 根实例带 RuntimeError 前缀 + 位置重复两次；裸值类名统一 laundering 为 RuntimeError；test_throw_error.expected 原始裸值 pin 因子串匹配弱化失效 | 2026-09-23 | tests/error/test_uncaught_exc_instance_format.al（现状钉） |
| 80 | 字节码缓存健壮性 | 中 | **resolved**（2026-09-27 审计方验收通过，守卫转正；双轮 1012/1012） | .alc 载荷无完整性校验（IsValid 只校验源文件）：截断→SIGABRT（no executable code 逃逸 terminate）；位翻转→垃圾字节码执行/误导归因；ReadString/count 无上限（DoS 面） | 2026-09-23 | tests/cache/test_alc_corruption_robustness.al（RED，场景 2） |
| 81 | 诊断输出 | 低 | **resolved**（2026-09-27 审计方验收通过，守卫转正；双轮 1012/1012） | 字节码 dump 以旧 `<<20` 布局解码 Inst_TryEnter（catchPc=24576 应为 6）——cosmetic，缓存往返不受影响 | 2026-09-23 | tests/cache/test_tryenter_dump_decode.al（RED） |
| 82 | VM 访问控制 | **高** | **resolved**（2026-09-27 审计方验收通过，守卫转正；双轮 1012/1012） | 反射四件套绕过私有成员保护：getattr/setattr/hasattr/vars/dir 无 CheckPrivateAccess——setattr 可从外部改写模块/类私有状态（§12.1.10 运行时错误承诺失守） | 2026-09-23 | tests/module/test_reflection_private_bypass.al（RED） |
| 83 | 解析器诊断质量 | 低 | **resolved**（2026-09-27 审计方验收通过，守卫转正；双轮 1012/1012） | `and`/`or` 非运算符（SPEC §15 用 &&/||）但报错无引导（`if a and b {}` → "expected '{': [Identifier: and]"）——`not` 是关键字而 and/or 不是，不对称易踩坑 | 2026-09-23 | tests/parser/test_and_or_guiding_error.al（RED） |
| 84 | 内置函数（eval） | 中 | **resolved**（2026-09-27 审计方验收通过，守卫转正；双轮 1012/1012） | eval() 编译失败静默返回 void（SPEC §18.6 明文「致命编译诊断不可捕获」；静默比两种声明形态都差，exec 同路径受影响） | 2026-09-23 | tests/builtin/test_eval_syntax_error_silent.al（RED） |
| 85 | 内置模块（json）诊断 | 低 | **resolved**（2026-09-27 审计方验收通过，守卫转正；双轮 1012/1012） | 三合一：JSONDecodeError 无位置信息（Python 有 line/column）；`loads("[] extra")` 尾随内容静默容忍；`stringify(module)`→`{}`、`stringify(fn)`→`null` 静默降级（Python 抛 TypeError） | 2026-09-23 | tests/json/test_diag_fidelity.al（RED） |
| 86 | 设计评审（int()） | 低 | **resolved**（2026-09-27 验收：定论 (b) 严格解析，守卫转正） | str→int atoi 族宽松解析 + 隐式八进制：`"12abc"`→12、`"0o17"`→0 静默错值、`"0755"`→493 权限脚枪——Python/Go 严格解析为业界惯例，三选一定论 | 2026-09-23 | tests/builtin/test_str_to_int_lenient_parse.al（现状钉） |
| 87 | 设计评审（json） | 低-中 | **resolved**（2026-09-27 验收：int64 文本级保真，json 守卫转正） | json 整数 `fabs(d)<1e15` 阈值致 int64 保真缺口（9007199254740993→...992 double 舍入；雪花 ID/微秒时间戳 round-trip 失真；Python 任意精度 / Go json.Number，ALang 无无损路径） | 2026-09-23 | 探针记录，随修复写入仓库后为 GREEN |
| 88 | 设计评审（open 归属） | 低 | **resolved**（2026-09-27 验收：open 别名移除+引导性 NameError） | `open` 列于 §18.6 内建表却需先 import fs——内建契约自洽矛盾（Python 真内建 / Go 无别名两头不靠），二选一定论 | 2026-09-23 | 探针记录（未 import 时 RuntimeError） |
| 89 | 设计评审（原生错误通道） | 低-中 | **resolved**（2026-10-01 三阶段全部完成：阶段 1 文档化 + 中期 status 形态 `SetPendingError`（VM 调用边界内抛出，无异常跨界）+ 长期 ABI 稳定窗口成文；throw 通道保留为 C++ 便利层） | LangModuleApi Throw* 以 C++ 异常跨 dlopen 边界（业界全为返回码+pending error）——工具链 ABI 约束未文档化 + 排除纯 C 模块；三阶段修订提案 | 2026-09-23 | tests/native_module/test_api_probe_status_error.al（status 三函数五断言）+ test_api_probe_throw_attrs.al（throw 通道） |
| 90 | 安全默认（http） | **高** | **resolved**（2026-09-27 审计方验收通过，守卫转正；双轮 1012/1012） | HTTPS 证书校验默认关闭且 API 无开启途径：libhv 全后端默认 VERIFY_NONE + ALang 零设置零选项——https 可被 MITM（业界全为默认校验+显式 opt-out）；SPEC 仅记「透明支持（含 TLS）」 | 2026-09-23 | 静态证据链见 issue 单；修复后将自签证书 RED 守卫写入仓库 |

### 阶段 7 修复审计方验收通过（2026-09-27，#75–#90 全部完成）

- **修复响应**：开发方 `6b8873e1..e63c705d` 共 60 提交——15 张单全数处置（含并行运行时停车族/JIT/sysmon 大规模修复与 `17e6b963` MSVC 构建恢复）。
- **功能验收**：15 个守卫/钉全部转正复验（typed-catch 容器+类实例、throw 容器字面量、catch function、.alc 完整性、dump 64 位解码、反射私有保护、and/or 引导、eval/exec 可捕获诊断、json 位置+严格 stringify+int64、严格 int、uncaught 格式、throw dict 字面量）；**#90 TLS 三态运行时实测**（自签证书：默认 VerifyError / caBundle 信任后 200 / verify=false 豁免）并将永久守卫写入仓库 `tests/http/test_tls_verify.al`（十年期自签证书 + 自管生命周期服务器）。
- **回归**：主套件双轮 **1012/1012 ×2 全绿**（阶段 7 前基线 970/970 → 修复后 1012/1012，抖动族随停车修复清零）；SPEC/Cache 套件全 PASS。
- **状态台账**：#75–#85、#90 resolved；#86–#88 定论实现+验收 resolved；**#89 部分 resolved**（阶段 1 工具链约束文档化完成；status 形态与 ABI 冻结中/长期保持 open）。
- **协议注记**：开发方以 summary.md 状态列承载 tofix 状态、未另建 `tofix_issue_N.md` 文件（§3.2.1 文件层缺口，状态权威无歧义，验收不受阻）；守卫/钉的同步（eval 重写、strict-int 重写、uncaught 格式钉、json edge cases）均在 tofix 流程授权内。

### 阶段 7B 审计方审计（2026-09-23，HEAD 1aee98ef）

- **范围**：§18.6 内置函数（~69 intrinsics 七分类）+ 15 内置模块（~296 API）+ logging.al；错误路径/异常类型化探针 40+ 形态 + F2 设计评审（8 维度矩阵 + 逐模块对标，详见 `../stage7b_report.md`）。
- **新增测试**：6 文件（fs 错误族 G / socket+http 错误族 G / builtin 转换路径 G / builtin eval R / builtin 宽松解析钉 / json 诊断 R）。
- **设计评审结论（补强版）**：更优 4（错误模型全类型化、双模式 I/O、调用末扫除、指针身份防御）；持平 9（fs/http/time 偏优、array= numpy 式数值栈勘误）；**更差 4（#90 TLS 校验默认关闭【最重要】/ #89 异常通道 / #86 int 宽松 / #87 json 保真）**。json 命名双套冗余、math 域策略不一致、URL scheme 校验缺口记录于报告观察项。
- **合规面**：fs/socket/http/re/time/os/sys/math 全错误族类型化（40+ 形态零返回码混合）；NaN/Infinity JSON 严格拒绝；monotonic 三精度；min/max/sum/iter/next 错误契约全对齐 §18.6/§27。
- **回归**：全量终轮 **993/980/13 = 9 张 RED 守卫（7A 的 7 + 7B 的 2）+ 4 项既有环境抖动**（park_registry_dedup/stdout_park 族/http 流媒体/gc 负载，均为既有族，7A 已确证纯净树复现），零意外失败；SPEC 与 Cache 套件 PASS。

### 阶段 7A 审计方审计（2026-09-23，HEAD 33c2e82e）

- **范围**：异常/错误处理、字节码缓存、模块系统、用户自定义原生模块 API（含 ASan 所有权验证）、原生类插件轻量。新增 19 个测试文件（4 GREEN + 7 RED + 2 现状钉 + 5 原生 API GREEN + 1 parser RED）+ 新 fixture `tests/native_module/api_probe_mod.cc`。
- **回归**：主套件双轮 **986/975/11**（parser 守卫加入前；两轮失败集仅 1 项互换），终轮（含全部 19 文件）**987/976/11 = 7 张本阶段 RED 守卫 + 4 项既有环境抖动**（park_registry_dedup/stdout_park 族/http 流媒体/gc 负载，state 轮间互换；park_registry_dedup 经 git stash 纯净树复测确证为既有失败，与本阶段改动无关）；SPEC 双轮全 PASS；Cache 三套件 PASS；新增测试 ASan 0 报告。
- **合规面（无缺陷）**：声明序首匹配/MRO 子类匹配/不匹配上抛保型、finally 四路径 + IOC 嵌套序 + break/continue 守卫、rethrow 三态、SystemExit .code 中继（exit/sys.exit 双路径）、panic 绕过 catch + recover 载荷/嵌套消费（§13.6.1）、未捕获退出码 1、错误输出 stdout（§26.1）、缓存 staleness 四态 + disable 开关 + try/catch 往返、编译期私有拒绝、ImportError 可捕获性、原生模块 ABI v3 握手/throw 家族 extAttrs/CallFunction retainer/Retain-Release/嵌套 yield 拒绝/迭代器 destroy（**§21.4 违例形态 ASan 0 UAF/0 泄漏**）、原生类插件编译期继承拒绝（#28 回归在场）+ 垃圾插件优雅 NameError。
- **观察项**（非 issue，记录于 stage7a_report.md）：① `park_registry_dedup` 等并行运行时抖动族纯净树可复现（上游 stdin/park 系列提交域）；② SPEC §20 未记载 `-f` standalone .alc 执行语义；③ `catch e : 自定义类名` 为合法过滤形状（MRO 匹配任意 className），§18.1.5 未明示——建议 SPEC 补一句。

## 已验收（resolved）

> 报告者已于 2026-08-19 完成回归验收，全部转正。

| # | 说明 | 修复提交 | 验收结果 |
|---|------|---------|---------|
| 0 | 重构 ParseCallAndAttribute 统一字面量后缀处理（Issue 0/1 同根因） | 5c9940ca | `test_literal_receiver_method.al` PASS（exit=0） |
| 1 | 同上（字面量下标/切片后缀转正） | 5c9940ca | `test_literal_subscript.al` PASS（exit=0） |
| 2 | HeapFrame 持久化 thrownValue 跨协程 slice + GC 四路径清理 | 0f65b621 | `test_rethrow_loop.al` PASS（exit=0，-j 与 -j=disable）；ASan 0 泄漏 |
| 3 | ParseStdCinCout 空表达式防御（消除 SEGV） | 40a101c2 | `test_postfix_cout_reject.al` exit=1 + 明确错误，匹配 .expected |
| 4 | HandleArrayMethod 增加 len/length 属性提示分支 | b0e2e51e、1f9a513d | `test_array_method_len_call.al` exit=1 + `'len' is a property'` 提示，匹配 .expected |
| 5 | 核验 HEAD 已含正确 rfind 实现（5 个受影响测试全部 PASS） | a9862f3d（文档核验） | `test_str_find.al` PASS；naming/builtin/logging 全 PASS |
| 6 | POSIX/Windows 短选项等号参数统一剥离前导 `=` | cbd41e16 | 三平台（macOS/Linux/Windows）`-j=disable`/`-r=disable`/`-b=disable` 与长选项等价；jit-dump 确认禁用时无 trace |
| 7 | trace recorder 按录制期分支方向生成比较 guard（含 false-path 反转） | 26c7c1c2 | 三平台 7 个 guard 测试全 PASS（含审计方新增 M=1000 录制期翻转守卫）；注释 `startPc_` 已修正 |
| 8 | x86 div/mod 寄存器保护、runtime fallback inlineSkipDepth、global typing、ARM64 status 32-bit LDR | 36d4d79a, 116eb75 | 三平台 33/33 JIT 全过；ARM64 3 个之前失败测试全部恢复（test_runtime_method_once=1500, test_jit_oop_basic=1125750, test_jit_oop_multi_call=4500）；benchmark 正确性全过 |
| 9 | Unicode 标识符：XID 全表（Unicode 16.0.0，ALang 生成器 + 二分查找）、严格 RFC 3629 解码、关键字边界吃 XID_Continue（`ifπ` 整体标识符）、Tier-2 caret 宽度（line:col 保持字节偏移） | da981c8（配套 fb1eed5/bf51ca5/369916e UTF-8 语义与 fstr 行列修正） | `test_unicode_identifier.al` 转正；4 个新守卫全过（keyword_utf8_boundary/disallowed_symbol/invalid_utf8/error_caret）；ut/unicode 表边界 25+ 断言全过 |
| 10 | 源文件首行 UTF-8 BOM 剥离（文件/字符串双来源；`common.h` 重读源行同步剥离保证 caret 对齐） | 93777da | `test_utf8_bom.al` 转正（BOM+`#!al` 共存）；正文 BOM 行为不变 |
| 11 | 解析器递归深度上限 1000（4 收尾点 DepthGuard，ParseUnary 双计已修正）+ `AL_PARSE_DEPTH` 严格校验可调 + MSVC `/STACK` 8MB | 9dd1ed4 | `test_deep_nesting_graceful.al` 转正（exit 1 + `nesting too deep (limit 1000)`）；`test_deep_nesting_ok.al` 保持通过；env 三形态实测（100 报错/2000 生效/非法回退，fresh 缓存下）；守卫 `.env` 钉限防污染 |
| 12 | 常量携带长度（strLen 扩展 str/fstr，`ConstantString()` 贯通编译/缓存/VM）+ 比较全字节化（CompareSlots/COMPARE_OP/fused/contains/sort 全部脱离 strcmp，语义对齐 SlotEqual） | 8916536 | `test_nul_byte_string.al` 6 断言转正；`test_chr_nul_byte.al` 无回归；.alc 序列化往返在双轮套件验证（kCacheVersion 保持 1，双向兼容）；≥0x80 排序变更有记录且无回归 |
| 13 | 尾点浮点词法期拒绝（`NumericLitError` 带外通道；覆盖 `5.`/`1.2.3`/`5.e3`/`5.toString()`） | af4edb1 | `test_trailing_dot_float_reject.al` 转正（exit 1 + `invalid float literal '5.'`）；UT 按 tofix 授权同步；`5.0`/`0.5`/方法链无回归 |
| 14 | 消息质量批次：`unexcepted`→`unexpected`、致命路径去 `warning:` 前缀（点名 5 处 + 同类 3 处）、`1_000` 指引错误（NumericSeparator 通道）、`.5` 具体消息 | f681fc0 | 四项抽查全过（无前缀、新消息）；`test_dot_leading_float_reject.expected` 按 issue 预授权同步；`test_numeric_separator_reject.al` 新守卫通过 |
| 15 | SPEC 三处「4096 单行上限」改为「无显式限制（getline 动态缓冲）」，实现不动，`test_long_string_line.al` 保留为绊线 | 633fb1a | SPEC §22/概述/§28.1 已核实；绊线测试通过 |
| 16 | 混合 str 算术 TypeError：InstBinaryAdd/热路径副本/InstBinaryAddConst/IncLocal 四站点统一「双方皆 str 才拼接」，混合抛指引错误；stdlib+测试生态迁移 str(x)/f-string | 037a5959 | `test_str_concat_error.al` 转正；审计方探针证四路径全覆盖（str+int/bool+str/float+str/`+=`/local+const 融合）且 str+str、list+list、int+float 无回归 |
| 17 | 变量注解约束每条赋值路径：普通重赋值校验存量注解；后缀注解=重注解（值先过新注解再切换）；fstr/str 侧 `+` 推断为 str；ResolveTypeAnnotation 收尾 | 711a0423 | `test_annot_reassign/postfix/fstr_bypass.al` ×3 转正；后缀注解后后续赋值受新注解约束实测确认；3 个 JIT guard 测试改形后复过 |
| 18 | `set[T]` 逐元素推断与校验（镜像 List），空字面量放行 | 53ed2afb | `test_set_elem_validation.al` 转正（`set[str]` 推断形态实测） |
| 19 | 注解类型名合法性清单（int/float/bool/str/string/bytes/list/set/dict/tensor/void），变量 3 站点+返回 2 形态编译期报错 | f81ff641 | `test_unknown_type_name.al`、`test_class_type_annot.al` 转正（含变量形态审计方补测）；GetSlotTypeFromName 调用面仅 InstReturnVal，无隐藏破坏 |
| 20 | bytes 注解/推断全链路接线（变量约束、字面量/Name 推断、matches、消息渲染） | 0906f870 | `test_bytes_annotation.al`（负）+ `test_bytes_annotation_ok.al`（正）转正；`x : bytes = "s"`、`list[bytes]` 元素、返回路径审计方探针全过 |
| 21 | 大写变体统一拒绝并指引（`'Int' is incorrect, use 'int'`）；vm.h 移除大写别名恢复单一事实源 | 599e1f03 | `test_capitalized_var/ret_annot.al` ×2 转正；`String` 变量形态探针过 |
| 22 | 混合列表按逐元素类型校验（不再坍缩通配），通配推断仅配 `[*]` | 53ed2afb | `test_mixed_list_wildcard.al` 转正（`inferred 'list[int, str]'`）；`list[*]` 混合、空列表探针过 |
| 23 | `dict[K,V]` 键/值推断与按位校验，单参仅校验键 | 53ed2afb | `test_dict_param_validation.al` 转正（`inferred 'dict[int, str]'`）；`dict[str]` 键校验+值放行探针过 |
| 24 | stdin EOF 挂起四路径修复：S_ISREG 同步读前置（POSIX）+ 四读路径统一（7725a4a7）、readLine keep-terminator 统一（5ea6a4c5）、.input 夹具 -text + run.ps1 原始字节（901afd21/1d053126）、sync-path parity（c9e8bb7a）、非协程阻塞尾（78cdcb41）；EOF 三态定论（readRaw/readLine/input→void、`>:x`→EOFError、feedInput(void) 关流/`""` 不可见） | 1d053126..78cdcb41 | 原 6 挂起/失败测试全转正（rc=0 无停车，issue 内手动复现命令 35s 超时→6ms）；EOF 三态探针 + `catch e : EOFError` 实测；keep-terminator/BOM/CR/FIFO/queue-file-mix 5 新钉全过；SPEC §9.2.6/§12.3/§27.5.14 修订与实现一致 |

## 阶段 3 新增（2026-09-09 立单；2026-09-10 开发方修复 + 审计方验收完成）

- 阶段 3（词法/解析专项）新增 issue #9–#15：1 高（解析器深度嵌套 SIGSEGV）、4 中（Unicode 标识符、BOM、NUL 截断、尾点浮点误收）、2 低（消息质量、SPEC 4096 行上限）。全部附守卫用例与修复方案，完整清单见 `../stage3_report.md`。
- **开发方修复完成（2026-09-10）**：#9–#15 全部合入，5 个 RED 守卫全部转正，每单一提交：`93777da` #10 BOM、`da981c8` #9 Unicode/XID+Tier2 caret、`9dd1ed4` #11 深度上限(AL_PARSE_DEPTH)、`af4edb1` #13 尾点浮点、`f681fc0` #14 消息质量、`8916536` #12 NUL 字节（kCacheVersion 保持 1）、`633fb1a` #15 SPEC。各单详见 tofix_issue_9..15_resolved.md。
- **审计方验收通过（2026-09-10）**：#9–#15 全部 resolved。验收执行：增量构建 → 5 个 RED 守卫转正 + 5 个 tofix 新守卫 + 2 项专项抽查全过 → 全套件双轮 752/735/17（17 = 阶段 4 的 11 个 RED + issue #24 的 6 个 macOS stdin，与台账精确一致，无意外失败）→ SPEC 349/349 → benchmark `--al-only --c-only` 全部正确性 PASS 且对照 2026-09-07 基线无回归（string/find、reverse、concat 与基线一致，memcmp 化的比较路径无代价）→ 代码审核 7 份 diff 通过（含 #12 缓存双向兼容论证、#11 四收尾点与 ParseUnary 双计修正、#13 带外错误通道设计）。`AL_PARSE_DEPTH` 对 `.alc` 缓存命中模块不生效为编译缓存本质语义（缓存存在 ⇔ 源曾通过当时上限的编译；无解析即无递归可守卫），审计方复核为自洽，非缺陷。
- **终态重验（2026-09-10，基线 cfe3b18）**：VM 函数递归上限合入后全量重验——阶段 3 守卫全数复过（含 `AL_PARSE_DEPTH` 三形态 fresh 缓存探针与 `test_nesting_env_override` 生效值钉限）；双轮 **757/740/17** 台账精确不变（+5 = 4 新守卫 + ut/parser）；benchmark 无回归；阶段 3 验收结论不变。
- **解析器与运行时递归守卫（2026-09-10）**：解析器嵌套深度上限 `AL_PARSE_DEPTH`（默认 1000）；新增 VM 帧深上限 `AL_RECURSION_LIMIT`（默认 10000，可捕获 RuntimeError，自递归快路径帧复用层级计入），env 严格解析抽至 `lang/common/env_limits.h` 共用。守卫：递归 ok/limit/catch ×3 + 解析 env override ×1 + graceful 消息钉满 + `tests/ut/parser`（边界/策略/Resolver）。SPEC §22 + §24.7 同步。
- **新立 issue #24（2026-09-10）**：上游 `bf51ca5`/`fb1eed5`/`369916e` 引入的 readRaw/readLine stdin 路径问题——macOS 上 4 个 readraw 测试 EOF 挂起（kqueue 对常规文件 WatchFd 成功、无 EOF 感知；Linux 同步回退故全绿）+ readLine 含原始字节行码位视图错位（len 4 vs 3）。见 `issue_24_stdin_eof_hang_readline_rawbytes_20260910.md`，open 待开发方，不属阶段 3 范围（编号 #24：#16–#23 已被阶段 4 占用）。
- 配套 SPEC 刷新（2026-09-09 提交）：概述/§28.1 标识符 Unicode 支持声明、§17.5 源文件编码（新增）、§16.1.4+§9.3 `\xNN` 转义补文档。
- 测试布局：`tests/lexer/`（纯 token 层，20 用例）+ `tests/parser/`（块结构/语句形态/畸形输入/深度嵌套，23 用例）+ 优先级矩阵（operators）+ SPEC §17.5；两目录均已登记进 run.sh/run.ps1 类别表。

## 阶段 4 新增（2026-09-10，均 open 待开发方合入；执行于 <checkout> 隔离仓）

- 阶段 4（类型系统与语义专项）新增 issue #16–#23：中 6（str 拼接、注解三口子、set 元素、类型名合法性、dict 参数、混合通配）、中低 1（bytes 接线，无守卫）、低 1（大写变体）。阶段 4 原歧义项全部定论并写入 SPEC（§3.3.5/§18.4/§18.5），无 spec-ambiguous 遗留，见 `../stage4_report.md`。
- 新增 `tests/type_annot/`（23 文件：11 RED 守卫 + 12 正向）+ SPEC 同步 2 + void 排序补齐；类别表已登记。
- 主套件现状：752 项 / 735 过 / 17 失败 = 阶段 4 的 11 个 RED 守卫 + issue #24 的 6 个 macOS stdin 问题（阶段 3 的 5 个 RED 已全部转正）；SPEC 349/349。

- **审计方验收通过（2026-09-11）**：#16–#23 全部 resolved，`tofix_issue_16..23.md` 已 rename 为 `_resolved`。验收执行（HEAD 7725a4a7，含树内 #24 修复 4 提交）：
  - **守卫转正**：11 个 RED 守卫 + #20 新守卫对共 13 文件逐个运行全过，消息与 tofix 单一致（#16 四路径 TypeError 带操作数类型名与 str(x) 指引、#19 supported 清单、#21 guiding form）。#19 类名守卫的变量形态（`c : Circle`）由审计方补测覆盖（单文件首错即停，守卫本体只钉函数形态）。
  - **正向探针**：str+str/list+list/int+float/同型 `+=`、合法重赋值、void/string 别名/tensor 注解、fstr 与 str 侧 `+` 推断、`list[*]` 混合、空 list/dict 字面量、`dict[str]` 单参、bytes 正向（字面量/`.len`/`list[bytes]`/返回路径）、`list[bool,str,int]` 位置形态全部通过；后缀注解后变量确受新注解约束（`x = 1; x : int = 2; x = "s"` 编译报错）。
  - **全量回归**：主套件双轮 **763/763，0 失败**（11 个阶段 4 RED 全部转正；6 个 io stdin 项已随树内 #24 修复转正，套件 759→763 为 #24 修复新增用例）；SPEC 349/349；cache 一致性 29/29。
  - **Benchmark**：`--al-only --c-only` 53 项正确性全匹配 C。同负载交替 A/B（7b2830c8 预修复 vs HEAD，5-9 轮中位数）：除 #16 固有代价外全部持平——混合加法融合路径的非串快路径从 1 次 tag 检查变为必要的 2 次（证明「双方非串」数学下限即 2 次 tag 读取），char_at +3.1%（885→912ms，分布重叠）、binop_int +2%、其余持平或更好；str+str 路径持平（concat 5→4ms）；str+str/type_call/arithmetic/heavy 等无变化。判定为 SPEC §4.2 强制规则下可接受的最小实现代价，非回归缺陷。
  - **代码审核**：7 份 diff 逐一通过。要点：#16 四站点（InstBinaryAdd/RunCoroSlice 热副本/InstBinaryAddConst/IncLocal）分区完整对称、错误消息按操作数实际类型构造；#17 ResolveTypeAnnotation 收尾消除双份映射、口子①先于口子②（已注解变量的重注解需先过旧注解，为「注解约束每条赋值路径」的最严自洽读法）；#18/22/23 matches() 统一块（单参逐元素/多参按位/通配推断仅配 `[*]`/空字面量放行）；#19 合法性清单 5 站点编译期收尾使 GetSlotTypeFromName 的 SlotInvalid 路径不可达（其调用面仅 InstReturnVal，typed catch 不经过，无隐藏破坏）；#21 IsCanonical/Legal 双层+guide 出参，vm.h 大写别名移除恢复单一事实源；#20 bytes 五处接线完整；7 条提交信息自包含无代号。
  - **观察项（非阻塞，记录在案）**：① SPEC §18.5「`[1, "a"]` → `list[*]`（混合类型）」一行未随 #22 的逐元素推断实现更新（实测消息形态为 `list[int, str]`）；② SPEC §18.5 重注解句「值须先满足新注解」未覆盖「已有注解变量先受旧注解校验」的实测语义（`x : int = 1; x : float = 1.5` 实测报 expected 'int'）——两处建议开发方随下次 SPEC 刷新修订；③ tofix_18 文档两处笔误（推断形态写作 `set[str, int]` 实测 `set[str]`；`{}` 在 ALang 为空 dict 字面量，`set[int] = {}` 实测报基础类型不匹配）；④ 参数化注解的参数名（如 `list[foo]` 的 foo）不做合法性检查——非空字面量时经 mismatch 报错、空字面量静默放行，建议后续纳入清单检查；⑤ 多参位置形态下超出 paramTypes 数量的推断元素不校验（min 截断），属宽松边角。

- **issue #24 审计方验收通过（2026-09-11）**：**resolved**，`tofix_issue_24.md` rename `_resolved`（范围含 pull 后新增的 `c9e8bb7a` sync-path parity 与 `78cdcb41` 非协程阻塞尾两提交）。验证：原 6 个挂起/失败 io 测试逐个转正（11 项 .input 测试输出与 .expected 逐字节一致，rc=0 无停车）；issue 单内手动复现命令从 35s 超时（rc=124）变为 6ms（rc=0）；EOF 三态探针全过（feedInput(void) 关流后 readLine/readRaw→void、`>:int`→可捕获 EOFError、feedInput("") 不可见、keep-terminator len=3）；`SyncReadLineKeepTerminator` 设计审读通过（FIFO 先排水/终止符对/pushback/BOM 仅流侧）。全量：主套件双轮 **769/769，0 失败**（763 + 3 io 新钉 + 3 type_annot 新测试精确核对）、SPEC 349/349、bench 53/53 关键行持平。**发现并立 issue #26**：`< /dev/null` 字符设备四读路径仍挂起——静态核实修复前后行为一致，属既有限缺口非本系列回归，open 待开发方（`issue_26_devnull_stdin_eof_hang_20260911.md`）。注：`78cdcb41` 的 Windows 新分支编译/运行验证由开发方声明待远程执行。
- **issue #25 审计方验收（2026-09-11）**：**部分修复，保持 tofix 不 rename**。已修并转正：`list[foo]`/`list[Int]`/`dict[foo, int]` 参数名合法性（含 guide 指引）+ 位置形态溢出拒绝（`test_positional_overflow.al` 消息 `list[int, str, float]`）+ 正向伴随（`dict[str,int]` 三键值列式不受溢出规则、少元素放行、`list[*]`/`set[*]`/`dict[str,*]` 通配参数合法）。**嵌套缺口未修**：`list[list[foo]]`、`list[list[Int]]` 实测仍 exit 0 静默放行——`ResolveTypeAnnotation` 的 TypeAnnotated 参数分支只校验一层 base，未递归校验内层参数，与 tofix_25 现象栏「嵌套形态同漏」的修复声明不符（其验证记录仅覆盖扁平）。待开发方补递归校验 + 嵌套守卫。
- **阶段 4 验收观察项关单核验（2026-09-11，627db8b3）**：5/5 落实——SPEC §18.5 逐元素推断行与重注解「旧注解先校验」句已按实测行为改写；tofix_18 两处笔误勘误到位（`set[str]`、`{}` 是空 dict 无空集字面量）；tofix_19 补参数名缺口溯源；IncLocal 冗余 re-check 移除；`tests/io/test_readraw_feedinput_path.al` 新增 FIFO 断言有 `assert(buf3 == "Q1Q2")` 自钉（.expected 未同步仅外观性，harness 为模式包含式比对）。
- **issue #25 补修 + #26 审计方验收通过（2026-09-11，a286ee88）**：**两项均 resolved**，`tofix_issue_25.md`/`tofix_issue_26.md` rename `_resolved`。#25：递归校验实测覆盖任意深度（`list[list[list[Int]]]` 三层 guide、`list[dict[foo,int]]`/`dict[list[foo],str]`/`list[list[dict[Int,foo]]]` 混合容器全拒绝）；嵌套匹配生效（`list[list[str]] = [["a", 5]]` → `expected 'list[list[str]]' but inferred 'list[list[str, int]]'`，dict 值位嵌套 `dict[str, list[str]] = {"k": [1]}` 同样捕获）；multi-assign 路径：`a : bytes` 映射生效、`a : foo` 拒绝、嵌套参数合法性生效；`list[list[*]]` 通配放行、深嵌套/`list[dict[str,int]]`/`list[set[int]]` 正向全过。#26：四条复现探针全部转正（readRaw/readLine/input → void=true rc=0，`>:int` → 可捕获 EOFError）；常规文件重定向不回归（readLine 仍返回行内容）；守卫 `test_stdin_devnull_eof.al` 自含 os.popen（需 harness 注入 ALANG_BIN，手动跑须 export）。全量：主套件 **774/774，0 失败**（769 + 4 type_annot 新守卫 + 1 devnull 守卫精确核对）、SPEC 349/349、cache 29/29、bench 53/53 关键行持平（char_at 924ms/binop_int 98ms/fibonacci 5ms）。clang-format 全量重排已回滚、手工重放，diff 仅含修复（15 文件 +347/−160，核实一致）。**发现并立 issue #27**：multi-assign 带注解目标完全跳过 mismatch 校验（flat `a : int, b : str = ["x", "y"]` rc=0；嵌套同漏）——静态核实 a286ee88 前后行为一致（史前缺口，store 发射绕过普通赋值校验分支），单变量对照 `a : int` 后 `a = "x"` 能捕获，分叉确凿；open 待开发方（`issue_27_multiassign_annot_mismatch_20260911.md`）。
- **issue #27 + 语句边界注释缺口审计方验收通过（2026-09-11，cfcef58c + 0ce2dc0d）**：**均 resolved**，`tofix_issue_27.md` rename `_resolved`。#27：flat/嵌套/重赋值/第二元素四负向全过且 caret 精确指向违规元素（`1:21`/`2:9` 实测），调用元素豁免、通配/深嵌套正向全过、外层作用域守卫无误报（影子行为与普通赋值一致，SPEC §6.5 定论非缺口）；语句边界：注释/shebang 后裸声明、return、extern（裸名）、if、while、function、class 全转正，修饰符循环（inline/const）内注释跳过实测过；验收探针中两条 rc=1 经对照与 SPEC 定性为**非缺口**（§4.6.4 明文不支持 `++`/`--` 报错即符合、§6.7 extern 仅裸名形态——`extern gg : int`/`while{++i}` 为无效探针语法）。全量：主套件 **778/778，0 失败**（774 + 4 multi-assign 守卫精确核对，comment battery 为既有测试扩展）、SPEC 349/349、cache 29/29、bench 53/53 关键行持平。#26/#25 复验无回归（devnull 探针 rc=0、`list[list[foo]]` 仍拒绝）。

## SPEC 一致性专项完成（2026-09-11 立单 #28–#50；2026-09-12 修复 + 回归完成）

- **实现修复**：#28 类继承原生类编译期 SEGFAULT → 编译期拒绝并指引（91fba75c）；#29 fs.walk 根级 EACCES abort/子级静默截断 → walk 错误契约（66092163）；#30 模块顶层裸 `throw` 重抛丢失 → 保留异常类型/消息/退出码（d746314e）；#43 实现侧 readFile BOM 剥离/touch mtime/open mode 校验（66092163）。

## 阶段 5 新增（2026-09-13 立单 #51–#59；作用域/函数/控制流专项）

- 阶段 5（作用域、函数、控制流专项）新增 issue #51–#59：高 3（循环内嵌套函数 break 跨 code 破坏、try 体内 break 弹 handler、全尾 if-return 缺隐式 void return）、中 2（range 1 参特化活上界、协程故障可见性三形态）、低 4（NUL 真值、pos-after-kw 消息质量、下标后调用解析缺口、作用域语义歧义四项打包）。全部附守卫用例与修复方案建议，完整清单见 `../stage5_report.md`。
- 新增测试：`tests/control_flow/` 17 用例（+3 .expected）、`tests/functions/` 12 用例（+3 .expected）、`tests/coroutine/` 8 用例（+1 .expected）。正向契约测试覆盖：短路求值副作用计数、range 三形式+负步长+step=0、dict/set 直迭代拒绝、真值矩阵、块级可见性、遮蔽/重注解、前向引用可捕 NameError、深层嵌套 break/continue patching、迭代器改绑活视图、kwargs 负向全套、多返回值边界、默认参数负向（既有文档行为契约测试）、晚绑定+闭包 upvalue 帧后存活、返回类型多样性、extern 边角、const/static/inline 静默忽略、协程状态矩阵、yield×try、协程×闭包 upvalue 跨切片、waitGroup 误用、嵌套协程确定性、异常传播消息格式。
- 期间开发方先行合入 `d47e18054`（外层作用域写入统一为 extern 规则），覆盖审计方独立发现的「读后赋值写穿 global」假设——该项转为验证开发方随行守卫 `tests/functions/test_extern_write_semantics.al`（通过，不再立单）。

- **SPEC 文档刷新**（每条均对照运行中解释器验证）：#31–#43 语法/语义/原生模块章整批（531f5134）；#44–#46 time/os/sys/env/pty/debug 契约 + §12.3.13/14 重编号 + dump/sched 环境变量（f1c9086f）；#47 协程状态/输入语义 + §13 看护测试（3ea80fe6；协程模块变量同步另见 9343ce96、617e0e3c）；#48–#49 内置函数/异常目录 + 除零消息统一为 "division by zero"（5f62e082）；#50 §20–§22 架构章（91c50026：Slot 标签表按 vm.h TagValue 整表重写、strVal 所有权改 VM 释放、缓存格式 FNV-1a/varint/依赖列表、Frame 结构体对齐 vm.h、GC/JIT 数字与清单、原生 API 计数 67、陈旧行号改函数名引用）。
- **看护测试**：`tests/SPEC/13_coroutine` 状态断言（yield→suspended、stdin→waiting）、`18_other/6_builtin_functions` assert/any-all/print 契约重写、`27_exceptions` 异常属性契约测试、`tests/fs` walk/BOM/mtime 守卫等随上述提交合入。
- **测试目录对齐**：`tests/SPEC/` 目录树与 SPEC 章节编号一致——清理 §12.3 重编号（57d6574e）与 §2 遗留的空目录壳（`2_basic_syntax`、`12_modules`、`12_module/3_native/` 下 9 个旧编号目录；均无文件，git 无跟踪）。
- **回归**：全量 `bash tests/run.sh` 双轮 **783/783，0 失败**（主套件含 ut；SPEC **351/351**，349→351 为本系列新增看护）。

### 阶段 5 开发方修复（2026-09-14，9 张全部 tofix，待审计方验收）

- **实现修复 9 项（含 SPEC 文档 + 4 项 SPEC 契约测试 + 2 项 SPEC 协程契约测试）**：#51 循环内嵌套函数 break/continue 拒绝（`pendingLoopCodeIndices_` 跟踪代码对象归属，跨函数 break/continue 编译期报错）；#52 try 体内 break/continue 仅弹循环内 handler（`pendingLoopEntryTryDepths_` 循环入口记录，防弹穿循环外 handler 造成逃逸）；#53 全尾 if-return 依语句结构补隐式 void return（3 处：函数/类方法/图），移除 `IsReturnLikeInst`；#54 `CompileForRangeSingle` 重写——上界快照 `__for_iter_<seq>_<elem>`、隐藏计数器 `__for_idx_`、元素每轮由计数器回存，修复「元素即计数器」活上界违反 §5.2.3；#55 `bool()`/`InstJumpTrue/False` 字符串真值 `strlen` → `ByteLen()`（NUL 开头串转正）；#56 `HeapFrame.faulted/faultMessage/faultClassName` 字段 + `.result`/`RunCoroUntilDone` 幂等重抛（`ThrowCoroFault`），SPEC §13.2.1/§13.2.3/§13.6 文档 + 2 契约测试；#57 parser pos-after-kw 致命错误去掉 `warning: ` 前缀；#58 suffix 循环改为进度续推 + `ParseCallArgs` 换行守卫（prev-meaningful-token 行比较）；#59 SPEC A1–A4 定论文档（块作用域模型/容器参数引用/extern 建全局/for-in 元素复用绑定）+ 4 项 SPEC 契约测试。
- **验收数据（2026-09-14，output/bin/al，全量单轮 `bash tests/run.sh` + 独立 SPEC 全量）**：**831/834**（主套件含 ut 全部单项 PASS，含 cli 自解压 e2e；bytecode/cache/一致性套件 PASS），**SPEC 357/357**。3 项失败均为既有环境性抖动，与本次修复无关且单测独立复跑通过：`http/test_http_post_streaming_large`（网络流媒体端口抖动）、`gc/test_gc_bigstring_container_churn`（负载敏感峰值）、`gc/mem_suite` 3 项 FAIL_LEAK（-A ASan 验证 0 泄漏，macOS VmRSS 峰值监控误判，与既有结论一致）。
- **期间连带修复（开发方并行合入上游后的回归收尾）**：#54 契约测试同步 `tests/functions/test_late_binding_pin.al`（range 语义修正后元素终值 3→2）；`stdlib/logging.al` 手工 record（测试/用户代码最小 record）缺 pid/tid/coroid 时 `format()` 容错（`record.get` 带 0 默认）；`tests/re/test_re_split_large.al` 夹具构建改线性 list+join（原 20k 行串拼接 O(n²) 拖垮线性性断言）；`tests/run.sh` 超时上限放宽——cli UT 10s→60s（打包重跑完整 runtime 需 ~16s）、SPEC 整套 600s→1800s（套件增长后 600s 内仅完成 186/326，属超时斩断而非用例失败）。
- 逐条修复记录见 `tofix_issue_51.md` … `tofix_issue_59.md`；issue 单状态均置 **tofix**。

### 阶段 5 修复审计方验收通过（2026-09-15，#51–#59 全部 resolved）

- **rebase 冲突解决**：验收前 `git pull --rebase` 与上游 `14c90117`（try 退出路径运行 finally）、`78433728`（OrderedHashMap）、`925a19ec` 同域冲突，14 个本地提交全部重放。合并原则为**消除冗余机制**：#51 保留本地 code-object 归属校验（`pendingLoopCodeIndices_`，上游空栈检查防不住嵌套函数跨 code 场景）+ 上游 finally 机制（`enclosingTries_`/`loopTryDepths_`）；#52 本地 tryDepth_ 差值实现被上游同语义超集机制取代（其最终提交即上游独立修复）；被取代的 `pendingLoopEntryTryDepths_` 声明与 6 处压弹全数移除，3 处循环入口 push/pop 对称审计通过，`IsReturnLikeInst`/`savedEnclosingTries` 等 merge 残留逐项核实完成。
- **守卫转正（rebase 后重建复验）**：#51 两守卫 rc=1 + `break statement not inside a loop`；#52 两守卫 rc=0；#53 rc=0；#54 rc=0 + `test_late_binding_pin` 同步钉过；#55 rc=0；#56 rc=0 + unobserved-fatal 现状钉 rc=1 + 2 SPEC 看护过；#57 rc=1 无 `warning:` 前缀；#58 rc=0 + `test_expr_statement` 过；#59 四 SPEC 看护 + 原 4 契约测试全过。
- **正交探针（25 项，全部 ALang 写入 /var 私有目录）**：#51 拒绝通道 6 形态（顶层/函数体/匿名/双层嵌套/在环外）+ 循环体 break 计数；#52 内层 try break 无 stale-handler 泄漏（外层 try 固定截胡路径）、嵌套循环×try、外内 try 双捕、continue/break 混合 4 项；#53 类方法落空 void、if/else 双 return、空体/bare return/fused、守卫早退+while 后备+try/catch 双路、尾 return + 一等值返回链 4 文件；#54 求和/空负上界/循环后元素=n-1、break/continue 组合+嵌套 1 参、2/3 参快照对照+`~` 旁路、闭包共享 upvalue、JIT 开/关 3000 次一致；#55 bool() 五态+短路路由+while；#56 三次 .result 幂等重抛 + 正常协程值幂等；#58 九种链式形态 + 换行守卫双形态 + 同行括号多行实参；合并区 finally×break/continue 顺序探针。
- **全量回归（单轮，用户裁定免双轮）**：主套件 **838/838，0 失败**（含 UT/cache/bytecode-dump 套件；831→838 为上游 finally/OrderedHashMap 新增用例），SPEC **357/357**。既有 3 项环境性抖动本轮亦全过。
- **Benchmark**：`--al-only --c-only` 53 项正确性全匹配 C、无 mismatch；`loop/for_range_n` 1.00x（#54 重写零开销），char_at 939ms/binop_int 105ms/fibonacci 6ms 与基线一致，无回归。
- **ASan**：macOS（-A）闭包/协程/extern/守卫 21 项 + 4 探针 0 Sanitizer 报告；Linux（Deepin，LSan 泄漏检测）20/21 干净——`tests/coroutine/test_waitgroup.al` 报 4×32B `WaitGroupData` 退出泄漏，静态核实（`git diff 3329d1f9..HEAD`：gc.cc 零改动、vm.cc waitGroup 路径零改动）为**既有缺口**，非本批修复引入 → 新立 **#60**（open，附修复建议：VM 退出终局 GC/终化扫除）。
- **Linux 环境备忘**：该机 CMake 经交互 PATH（miniconda）解析 OpenSSL，非交互 SSH 需补 `PATH=$HOME/miniconda3/bin:$PATH` 与 sbin（build.sh 库自检依赖 ldconfig）；验收中曾误用自建 OPENSSL_ROOT_DIR 路线，已全部清理（`.asan-openssl`、bundle、污染的 build/ 均删除，干净重建通过）。
- 9 张 tofix 单 rename `_resolved`；issue 单状态行同步 resolved；逐单终态见 `tofix_issue_51_resolved.md` … `tofix_issue_59_resolved.md`。

## 阶段 5.5 GC 收尾专项（2026-09-15，阶段 6 前置；起因：#60 LSan 发现暴露验证盲区）

- **盲区定论（为何历次审计遗漏泄漏类缺陷）**：① 阶段 1 在 macOS 执行无泄漏检测能力（`leaks` 工具受限假阴性、VmRSS 监控 Linux 专属）；② `build.sh:185 LSAN_OPTIONS=exitcode=0` 使 Linux ASan 全量跑的泄漏报告永不判失败（#60 泄漏源测试 2026-06-25 即存在）；③ 阶段 1 测试目标均为运行中 GC 行为，进程退出终化不在清单。
- **#60 根因勘误 + 修复（resolved，审计方例外授权，`a82627e4`（历史重写前 `04394fae`））**：精确根因非「无退出收尾」而是路径缝隙——常规回收走 UnrefChildSlots/ClearChildSlots（有 delete），~VM → ReleaseAll 有意跳过 ClearChildSlots，而 `Object` 无显式析构器，裸 `new WaitGroupData` 落缝。修复：`~Object()` delete waitData（早删路径先置空，无双释）。验证：全量回归 0 失败；Linux LSan 守卫 0 泄漏；3329d1f9 基线工作树同栈复现 4×32B（既有性完成）。
- **管线加固（初版 `e937bfb`，复验后按验收裁决重写为默认验证）**：泄漏暴露不是可选旁路而是默认判定——`tests/run.sh` 启动时探测「ASan 构建 + LSan 可用（Linux）」，满足则所有测试的捕获输出默认做 Sanitizer 报告匹配（命中即失败并打印泄漏栈），release/macOS 一行提示后零行为变化；**验证无豁免**（所有者裁决：白名单机制移除——已知未修泄漏以失败形式留在套件里红到修复为止，不做任何隐藏）；SPEC 调用注入 `LSAN_OPTIONS=exitcode=23`（泄漏可辨识），mem_suite/UT 保持自身分类不受影响。设计复核：698 项语料（含 jit）0 泄漏。
- **新立 #61（open）**：socket `tcpListen`/`udpBind` 返回裸 PTR `SocketContext`（无 `__finalize`），持有至退出实测泄漏 128B/个（守卫 ×2 已写入仓库，验证下红至修复）；对照 `tcpConnect` 容器路径与 fs/array/pty/http 的 finalize 链实测有效。修复建议两案已附（统一容器路径 / 关停后备）。
- **连带发现并修复**：#58 换行守卫的 size_t vs int 触发 GCC `-Werror=sign-compare`，**GCC Release 配置编不过**（clang/Debug 均不告警——跨编译器验证缺口的又一实证），修复（`130dcd2f`，int 对齐）后远端 GCC Release 复验通过，tofix_58_resolved 补记。
- **验证无豁免重写 + 首轮全量暴露（2026-09-15，所有者裁决）**：白名单机制整体移除（已知未修泄漏以失败形式留在套件里红到修复为止，不做隐藏）；assert 路径的验证改为失败时也打印泄漏报告。验证下全量首跑 845+357 中 131+13 红 → 逐站归因见 #62/#63。
- **#61/#62 开发方修复 + 审计方验收通过（2026-09-15，resolved）**：#61 `96bd9247`——udpBind 容器化（`SocketUdpFinalize`）+ tcpListen 命名空间注册表关停扫除（fire-and-forget 语义保留，注册表为 GC root、命名空间 `__finalize` 幂等清扫、无进程静态数据），SPEC §12.3 同步，新增 `test_handle_container_semantics.al` 语义契约测试，两守卫转期望 0 泄漏；#62 `f82351a7`——`SysExecutablePath()` 返回 `std::string`，`SysPath` 内部值不过 MakeString，`SysExecutable` 边界处 owned 包装。两单验证：验证全量下各自族 0 泄漏。
- **所有权纪律契约化**：SPEC §21.6 增补调用作用域追踪（三条消化路径：转换移交 / 调用末扫除后备 / **异常抛出豁口**）+ 纪律段「不交给 VM 的值不过 MakeString」（native 内部值用 std::string）；AGENTS.md 新增 Native Module API Ownership 节指引。
- **新立 #63（open）**：#62 修复后验证残余失败（主套件 46 + SPEC 7）逐站归因——`ThrowTypedError` 异常长跳绕过扫除，fs/json 错误辅助函数与 http 后台任务的 MakeString 消息缓冲区泄漏（10-43B/条）；红至修复。
- **#63 开发方修复——六类泄漏收尾（2026-09-15 修复，2026-09-16 审计方验收通过）**：验证残余失败逐栈归因为六类并全部修复。① `ThrowTypedErrorEx` 字符串扩展属性 strdup（`FromStr` 按值拷贝无释放，fs `.path` 39B/条实测）；② `ApiMakeBytes` 缓冲孤儿（fs readBytes/readFile）——①②同根为 Make* 不登记调用范围跟踪集合，修复：`ApiMakeString`/`ApiMakeBytes` 登记 `s_langSlotOwnedStrings`、转换/参数清理路径补 erase、范围末 `CleanupUnconsumedArgs` 三退出路径统一释放（SPEC §21.6 契约的机械落地，`s_freedLangResources` 防双释、集合语义防重复槽）；③ `DoSubstitute` 抛 `RegexRuntimeError` 跳过 `pcre2_code_free`（ReSub/ReSubN/RegexObj.sub 三站点）→ RAII `Pcre2CodeGuard`；④ http marshal 退出竞态（post 后未消费）→ 未消费 marshal 注册表 + 模块命名空间 `__finalize` 扫除；⑤ fs `FsAsyncContext` 孤儿（`CoroUnblock` 解包后恢复处理器未及执行 / worker 仍飞行两窗口）→ 活上下文注册表 + `FsAsyncShutdownSweep`；⑥ http in-flight worker 退出（errHost strdup 后进 getaddrinfo 期间退出）→ `HttpHvDoAsync` 去 detach + worker 句柄注册表，扫除时先 join（libhv 请求超时上界保证有界）再扫 marshal。既定接受面：fs 阻塞队列 worker（FIFO 可能永久等待，不可 join）与 http join 后才完成的 post，其泄漏保留（同 dlopen 不释放的既定立场）。
- **#63 验证**：macOS 全量 `bash tests/run.sh` 双轮 **845/845 + SPEC 357/357，0 失败**（re/http/fs 分类独立复跑全过）；Windows（WSA 路径）全量构建 + re/http/socket 全分类 0 失败；Linux（Deepin 8C，ASan+LSan）权威验证全量（上游 `baeaafc9` 树 + 全修复，mem_suite RSS 类经上游 `baeaafc9` 跳过 ASan 构建）：**泄漏命中 0**（首轮 16 → 逐类修复递减至 0）；主套件 **843/845**，仅余 2 项既有环境抖动（http_post_streaming_large 网络抖动、gc_bigstring_container_churn 负载敏感，单测独立复跑 PASS）；**SPEC 357/357 PASS**；ut/http_serve 经 harness 预载修复转正。
- **#63 连带修复——harness ASan-UT 预载缺口**：`ut/http_serve` 传递依赖 ASan libhv.so，loader 将 libasan 排在 libstdc++ 后启动即弃（rc=1），每轮 Linux ASan 验证必红；`tests/run.sh` 对每_UT `ldd` 检测、ASan 链接者预载运行时（非 ASan UT 不预载，防误开泄漏判定；Linux 专属——Windows 侧同族缺口已由上游 `f8701a2f` 关闭）。另修 readBytes worker 把静态字面量 strdup 进 `errorType` 的不一致（其余站点皆字面量直赋且 free 不含该字段）。
- **审计结论**：698 项 LSan 语料 0 泄漏 + 静态枚举（Object 四 payload 仅 waitData 裸指针；HeapFrame std::string 隐式析构覆盖；coroNativeContext 有专门清理）——「还有没有其它 GC 遗漏」在可离线运行面内已排除；未覆盖面（http/pty 网络类、native 插件类、ut）由 T3 finalize 链实测对照覆盖。

## 阶段 6 新增（2026-09-17 立单 #64–#73；2026-09-18 补立 #74；运算符/内置函数/容器专项）

- 阶段 6 新增 issue #64–#73：高 2（#64 AugAssign 下标目标静默无操作、#65 InstStoreSubscript 写路径负越界钳 0+无上界扩容+`<invalid>` 填充）、中 5（#66 min/max×sort 排序矛盾、#67 for-in×dict、#68 str(float) 渲染分叉、#69 dict/set 嵌套 list 键未拒绝、#70 not 真值分叉）、低 3（#71 诊断质量四项、#72 SPEC 奇参矛盾、#73 id() 语句级 CSE）。全部附守卫用例与修复方案，完整清单见 `../stage6_report.md`。
- **#74（2026-09-18，高）**：多平台验证中发现 `f935e324` 使 Windows/MSVC 构建断裂（STDOUT_FILENO）——Linux 补验全绿的同时 Windows master 不可编译，验于临时分支（cb2aa20d + 测试 cherry-pick）。
- 测试写入仓库：RED 守卫 9 个（#64–#71 各自守卫 + 消息质量电池）+ 绿色契约测试 13 个（operators 强制矩阵/增强赋值目标/链式比较与逻辑返回值/整数边界、array 方法全集/切片电池、string 方法/下标越界、dict 方法全集、set 运算、builtin 转换/迭代/杂项电池）+ JIT 等价 3 个（位运算/容器/比较逻辑，`.jitoff` 双模式）。
- **多平台验证（2026-09-18）**：Linux（Deepin 8C）双轮 901/910 精确核对 9 RED、SPEC 双轮 PASS；Windows 9 RED 两轮一致、SPEC 全过；另发现 5 个测试 POSIX 写法（os.popen）在 Windows 的可移植性缺口（stage 5 时代测试，附修复建议，记录于 stage6_report §5）。

### 阶段 6 开发方修复（2026-09-18，10 项修复合入 + 1 项归因勘误）

- **#64–#72、#74 全部修复置 tofix**（每单一提交，守卫随修复转正）：
  `49d2b81f` #64 AugAssign 下标目标补 StoreSubscript（compiler.cc）；
  `ee50476e` #65 列表写路径对齐读路径（负越界 IndexError + 扩容填 0 + 1M 上限）；
  `fc44d17f` #66 min/max 与 sort 共享 typeRank 比较器；
  `605aee73` #67 for-in 直迭代 dict（游标直入插入序条目存储；set 维持拒绝；SPEC §5.2.2 扩为五形态 + 阶段 5 拒绝契约测试按流程同步）；
  `c1dba000` #68 str(float) 统一走 ToString（两个 %f 旧断言按 issue 授权同步）；
  `2599f701` #69 dict/set 键合法性统一谓词（五分发点 + 两条指针比较快路径 + BUILTIN_ADD 融合指令全路径覆盖；bytes/type 键转正）；
  `8fde977a` #70 not/! 与条件真值同表（内联 SlotConditionTruth 驱动 JumpTrue/False/UnaryNot 三站点；SPEC §4.5.3 同步）；
  `45280d1b` #71 诊断四项（切片赋值 ReportError 位置诊断 + 融合文案统一 + string 写目标指认 + 字符串 .len() 提示；守卫 .expected 行号 5→6 按流程同步）；
  `facde1e6` #72 SPEC 奇参 ValueError→TypeError（实现不动）；
  `21146039` #74 MSVC 构建断裂修复（parked stdout drain 写平台分流；Windows 实机构建为验收门槛）。
- **#73 non-issue（归因勘误）**：`-c` 字节码核实两套 id 调用序列全部在场，无任何 CSE pass 干预——`id([1])==id([1])` true 系第一临时对象引用计数归零立即释放、Slab 分配器同址重用（两次采样间对象从不共存），与 CPython 语义一致；命名变量/别名对照正常。处置记录见 `tofix_issue_73.md`，待审计方复核。
- **开发方验证（macOS，Apple M4，release）**：主套件**双轮 909/910**（唯一失败 `gc/mem_suite` = 既有 macOS VmRSS 误判族：dict_str_leak / intern_key_escape / cycle_string_leaves 等 6 项斜率递减假阳性，历史 ASan 已验 0 泄漏，与阶段 1–5 结论一致；两轮失败集合完全一致）；SPEC **371/371**；benchmark `--al-only --c-only` **53/53 正确性全匹配**、热点计时在族（cmp_jump 70ms / binop_int 120ms / str_truth 30ms / fibonacci 5ms——JumpTrue/False 共表重构与 store 下标边界检查无可测回归）。
- 9 个阶段 6 RED 守卫全部转正；两处既有契约测试/期望按 tofix 流程同步（`test_forin_dict_set_reject.al` 的 dict 段、`test_slice_assign_diagnostic.expected` 行号、`test_builtin_edge_cases.al` 与 `test_scientific_notation.al` 的 %f 断言）——均已记录于对应 tofix 单。

### 阶段 6 修复审计方验收通过（2026-09-19，#64–#74 全部 resolved / non-issue 确认）

- **首轮验收（2026-09-18）阻塞两项**：conv_int_str 性能回归（80→530ms，#68 删除 str() int 快路径）+ 系统性微漂移（binop_int/char_at 等 +2~8%，疑似 always_inline 融合处理器内联 ToString 致分发器布局膨胀）；#74 Windows 实机门槛待执行。
- **开发方补齐（`21a100d8` + Windows 验证执行）**：恢复 str() int 快路径（与 ToString 渲染逐字一致，性能零损失）+ 融合诊断文本下沉 noinline `BuildBinopConstTypeMessage` 消除布局膨胀；Windows 实机（x64/VS2022）全量构建 RC=0 + 套件 **909/909 全绿**；连带修复 `00035e88`（LLP64 %llx 拓宽：hex/oct/format 负 int64 截断）、`55c54ba8`（pty.poll() 僵尸进程探活 bug，waitid WNOWAIT）、`512beb47`（5 项 os.popen 测试可移植化——即阶段 6 报告 §5 的建议项）、`2ade9a0e`（run.ps1 .expected 合并 stderr 对齐 run.sh）、`6f75ca61`（两个 stdout-park pty 套件 Windows SKIP 约定）、`2ad95e11`（mem_suite 键成员环测试对齐封闭键契约）。
- **审计方第二轮验收（2026-09-19，HEAD 13610ce7）**：9/9 守卫转正复验、13 电池 + 验收探针 + JIT 双模式探针全过；全量双轮 **910/910 全绿** + SPEC **371/371**（开发方 macOS 复验一致）；**A/B 复验（b7c4dbe4 vs 13610ce7 ×2 轮均值）**：conv_int_str 79.5→80.5ms（回归消除）、binop_int +1.4%、char_at −0.9%、dict_get_set −0.1%、list_append_pop −0.5%——首轮微漂移全部消除，无新增确定性回归（set_member 单轮 +9.5% 为离群，复跑 423ms 回族内）；baselines.md Machine-3 表已随 21a100d8 刷新。
- **审计方 Windows 复验（bundle 同步 13610ce7）**：build RC=0，套件 906/909——3 失败（extern_shadow/extern_warning/http_fsread）为会话级环境项（standalone/Process 管道/全类别扫描均复现失败=0，开发方同机 909/909），**9 守卫全过**；详见 `../stage6_report.md` §7.4。
- 11 张 tofix 单 rename `_resolved`（#73 为 non-issue 确认）；issue 状态行与本表同步。

### 阶段 7 修复验收（2026-09-27，#75–#90）

| 75 | typed catch 容器/类实例过滤：ObjectTypeMatchesCatchFilter 镜像 type() 链 + 基类链 | 642a0ded | test_typed_catch_container.al 转正（4 场景）；双轮 1012/1012 |
| 76 | throw 容器字面量按值解析 + 悬尾二元运算符硬语法错误（根修） | 75fe50a5、3bac1d5f | test_throw_container_literal.al 转正；dict 字面量钉改正向 PASS |
| 77 | catch 过滤类型名接受 function 关键字 | 28ea6fe6 | test_catch_function_filter.al 转正（编译+匹配+可调用） |
| 78 | SPEC §18.1.5 规则 6 定论为已实现语义（实现不动） | 4c60939e | test_finally_edge_cases case 5 维持 PASS；SPEC 已刷新 |
| 79 | 未捕获报告保留原始 ExceptionInfo 形态（去 RuntimeError laundering/位置重复） | d1e84ae0、1d790b99 | test_uncaught_exc_instance_format 按新契约匹配（无前缀+位置单次）；test_throw_error 锚点收紧 |
| 80 | .alc 载荷校验和 + fail-fast 反序列化 + 计数上限（kCacheVersion 保持 1） | fbb164ae | test_alc_corruption_robustness.al 全场景转正 |
| 81 | 字节码 dump TryEnter 按 64 位布局解码 | 72572ba7 | test_tryenter_dump_decode.al 转正（catchPc=6） |
| 82 | 反射内建统一过 CheckPrivateAccess（vars/dir 剔除私有名） | 0d1b50d6 | test_reflection_private_bypass.al 转正（四态拒绝） |
| 83 | and/or 引导性错误 'and' is not an operator; use '&&' | 490ec28a | test_and_or_guiding_error 按 .expected 精确命中 |
| 84 | 悬尾运算符硬错误（真根因）+ eval/exec 编译失败抛可捕获 RuntimeError + SPEC §18.6 同步 | 3bac1d5f、4c60939e | test_eval_syntax_error_silent 重写后三段全 PASS |
| 85 | json decode 错误带位置 + 顶层 stringify 严格 | 023bcac1 | test_diag_fidelity.al 转正（三段断言） |
| 86 | int()/float() 双侧严格解析（Owner 定论方案 b） | 3637ac4a、e63c705d | strict 守卫转正；conversion_error_paths 维持 PASS |
| 87 | json 原始数字文本保真（marker 替换 + 位置映射，结构性修复） | ccad1262 | test_json_edge_cases 按新契约同步全过 |
| 88 | open 内建别名移除 + 引导性 NameError 指向 fs.open | e63c705d | 引导性报错实测；套件 open 面全过 |
| 89 | §21.1 模块工具链一致性约束文档化（三阶段提案的阶段 1） | eb6d7b6f、4c60939e | SPEC 行核实；status 形态/ABI 冻结保持 open 跟踪 |
| 90 | 客户端默认 TLS 校验 + verify/caBundle 七动词 + VerifyError + 服务端 TLS | 1a44a7a0 | test_tls_verify.al 运行时三态实测（新增永久守卫）；双轮 1012/1012 |

## 阶段 7.5 新增（2026-09-28 立单 #91–#100；协程全流程专项审计）

- 插入于阶段 8 之前的紧急专项：协程（Coro）是底层运行基础，全面梳理 + 守卫写入仓库 + 缺陷暴露。报告见 `../stage75_coro_report.md`。
- 新增 issue #91–#100：**高 2**（#91 主协程阻塞守卫四站点死代码→争用 mutex 永久死锁，SPEC 13.13.1 违反；#92 并行互查 .result 永久忙等——assist 循环 RUNNING 分支缺失，环检测结构性不可达）、**中 4**（#93 waitAll/waitAny intMode 盲区跳过句柄校验、#94 channelSelect 空/非法 cases 永久停车、#95 单 worker×并行运行时行为分歧〔故障类形态/waitAny 拦截/致死时机〕、#96 单 worker 故障投递位置敏感可致死）、**低 4**（#97 wg.add 负值跌破 0 静默、#98 生成器 type 名+终态重抛类退化、#99 coroutines() 不含停车协程〔规格澄清提案〕、#100 recover() finally 外静默 void〔规格澄清提案〕）。
- 测试写入仓库：`tests/coroutine/test_audit_*.al` 11 个文件 ~120 断言（wait 组合子/channel 边界/select 边界/mutex·atomic/waitGroup/cancel 矩阵/生成器/panic·recover/状态/变体/主协程双模式），6 运行时模式矩阵（默认并行/单 worker/stress/jitoff/两种组合）× 多轮全绿；探针 19 个（/tmp/opencode/probe_*）。
- 正向面结论：句柄契约、cancel 全矩阵（含四类停车剥离）、channel/select/mutex/atomic/coScope/waitGroup 边界、panic 单层语义、生成器全特性、主协程合法双模式 I/O 全部合规；全量套件双轮 1025/1025。

### 阶段 7.5 修复验收（2026-09-29，#91–#100）

| 91 | 主协程争用锁守卫 `self == mainCoro_`（SPEC 13.13.1）；all-asleep 检测实现后撤回（假阳性风险，挂死诊断留给 watchdog） | cdb232d4、f626a95a | probe91 双运行时 ✓；合法双模式不受影响 ✓ |
| 92 | assist 循环 RUNNING 并入停车分支，环检测注册点必达 | 91ac9d8c | 审计期挂死探针现 rc=0，双观察均 RuntimeError ✓ |
| 93 | waitAll/waitAny 校验前 FlushIntElements | 3d9d1c1c | 纯 int 列表 → TypeError ✓ |
| 94 | channelSelect 入口空/项校验 | 85478d26 | 空 cases/int 项/非法 kind → TypeError ✓ |
| 95 | 故障投递统一（并行形态为权威）+ 内建异常类放开用户构造 | 88110ea0、6bc2317e、f10f8cb4 | 双运行时四形态逐字一致 ✓ |
| 96 | observerDriveTarget_ 泵包含 + 嵌套切片 coro 跟踪恢复 | 88110ea0、c4897bb1 | 平态单 worker 可捕获 ✓；**残留 #108**（单 worker+stress 组合；已随其修复完成，2026-09-30 验收） |
| 97 | wg.add 负值跌破 0 拒绝 | 85478d26 | add(-1) → ValueError；跨零唤醒 ✓ |
| 98 | 生成器 type 名 + 终态重抛类保留 | 3edf231f | generator 六类型名 + repeat-next 逐字一致 ✓ |
| 99 | coroutines() 快照合并停车/结果等待者 | f0dd60c8 | 停车可见（len=2）+ 排空 ✓ |
| 100 | recover() finally 外编译期拒绝 | 18f696d9 | 引导性编译错误；SPEC 13.6.1 同步 ✓ |

- 验收记录：`../stage75_coro_report.md` §9（含 Windows 实机三模式全绿、#108 跨平台复现、守卫转正清单）；`tofix_issue_91..100_resolved.md` ×10。
- 开发方修复批次连带交付（自 filed issue #101–#107，均带修复验证）：内建异常类可构造、`coro` 裸匿名函数、wg.wait 超时形态、退出期 result join、单 worker stress 加固、合成 SIGWINCH。
- 验收期基建：套件断点续跑（`f5da2fd0`，run.sh+run.ps1，规则入 AGENTS.md）。
- **Windows 实机全轮验收（2026-09-29，直连通道 ssh <windows-host>）**：并行全轮 1046/1047（唯一失败 gc/mem_suite = RSS 记账噪声——同一二进制不同轮失败项漂移〔exception_churn FAIL↔PASS plateau〕，历史 ASan 零实漏，权威验证为 Linux LSan）；http×6/pty×2 首跑抖动复跑全绿。**单 worker 全轮 1045/1047**：发现两项 Windows 平台缺陷——**#109** 单 worker 让出重派发顺序与 POSIX 分歧（state 观察 ready/done 而非 suspended，test_co_block 确定性红）、**#110** 停车协程在场时主协程 exit(0) 以致命 SystemExit 渲染（退出码 1）。stress 轮：24 测试协程语料全绿（完整全轮待续跑，断点基建就位）。Windows 验收结论：**协程功能面在三模式下正确，两项平台调度/退出缺陷待修（#109/#110），mem_suite RSS 判定为咨询性噪声**。

### #108/#109/#110 开发方修复（2026-09-29 合入；2026-09-30 审计方验收通过）

| 108 | 故障分类标记（observerDriveTarget_/sliceNoObserver_）异常路径泄漏 → `SliceFaultClassifyGuard` RAII 化四个驱动点；MnWorkerTopLevel() 隐性 no-op 恢复移除；新增 AL_CO_TRACE 故障路由/处理器搜索/泵结构诊断 | 59e4a74a | macOS 复现组合 5/5 致死 → 10/10 PASS；三模式 + audit 守卫×11 全绿；Windows 10/10 |
| 109 | 裸 yield 停泊与抢占停泊轮转资格不分 → `HeapFrame::yieldParked`（仅 InstYield 置位）+ main-yield 后单轮 pass 跳过；其余 pass 照常派发（保 waitgroup 推进/废弃帧可回收/抢占公平） | 35aa2918 | Windows test_co_block 3/3 红 → 10/10 绿；state_matrix/waitgroup 转绿；两版中间方案经基线对照否决回退 |
| 110 | #108 同根因：泄漏标记使 main 的 SystemExit 判入泵包含 → deferred fatal（rc=1） | 59e4a74a（随 108 完成） | Windows https SKIP exit(0) rc=1+致命渲染 → rc=0 干净退出，多次复跑稳定 |

- 全量回归（macOS，59e4a74a+35aa2918）：主套件 **1053/1053**、stress 轮 **1039/1039**、SPEC **379/379 ×2**、
  ut 203/203、`tests/gc/mem_suite` 29/29（中途两版方案曾引入 mem_coro_abandon 真实回归，基线对照捕获后回退收敛）。
- Windows 实机（<checkout>，MSVC）：#108 组合 10/10、#110 SKIP exit(0) rc=0、#109 三守卫转绿；
  协程类目裸跑仅余 5 项与 macOS 相同的 harness 依赖项（stdin/.expected/interactive），非回归。

### #111/#112 开发方修复（2026-09-30，审计方验收通过）

| 111 | #109 回归（yieldParked 按轮排除 → main 连续 yield 时永久饿死 → 观察链楔死）改为**所有权规则**：readyQueue_ 持 1 引用，refcount==1（句柄已丢）照常轮转（fire-and-forget / 废弃回收），refcount>=2（句柄持有）冻结至观察驱动；kYieldParkFreezeMs 阀门 + 阻塞泵目标两类释放 | c094e749 | 全量套件 3 连跑（27 调度轮）零楔死全绿；8 victim × 4 模式 × 3 轮 96/96；**验收期新发现回归面 → #114 open**（冻结阀门释放 × 观察者驱动竞窗 → double-run abort，default ~12%，parent 0/30 对照） |
| 112 | 自引用闭包（`name = function(){...uses name...}`）错误绑定模块符号：① CompileAssign 预绑定（全作用域链未绑定才登记局部，类属性/extern/const/先读跳过）② 调用路径 LEGB 修正（scope-chain 提升到模块 global 前）③ 直接读守卫（spec 6.7 先读后写编译错误存活） | ed49509 + affa2c65 | 三变体（NameError/静默错绑/定时器重武装）全修复；语义保持探针全过；test_class_barename_* ×6 + test_anonymous_func 全过；全量套件 3 轮全绿 |
| 113 | GC | 高 | resolved（2026-09-30） | 取消停泊中的协程、所在帧消亡、共享实例闭包三者叠加导致堆损坏，GC 标记阶段段错误 | 2026-09-29 | tests/gc/test_gc_coro_cancel_frame_churn.al |

- 同期 GC 批次（原编号 #108 与 fault-escape 单冲突，**改号 #113**）：堆损坏两排序危害（stats 走查 × SweepPhase 无锁摘链；ReleaseAll 子槽次序）+ slab 线程缓存单向囤积（RSS 随跨线程交接累积）修复（`3dc4f44b`+`59036c70`，判定工件 `3ef57319`）→ **审计方验收通过**（复现协议 8/8 干净，修复前 2/8 SIGSEGV；mem_suite RSS 噪声咨询项一并收敛）。详见 `tofix_issue_113_resolved.md`。
- **验收期新开**：#114（#111 修复回归面，double-run abort）、#115（mn_chaos 单 worker+stress worker 组饥饿，**长期既有**——804e19fb 审计基线即 2/5，四代构建同量级，非批次引入）。#107（stress double-run）行为未变（守卫触发后固定该行为，进程不亡）。
- **状态行完成**：#108/#109/#110（上批）/ #111 / #112 / #113 → resolved；`tofix_issue_108..113_resolved.md` ×6（#113 为补录）。

### #114–#116 修复与复核（2026-10-01）

- **#114（#111 回归面，double-run abort）**：open 待开发方修复；复现驱动已写入仓库
  （`tests/coroutine/scheduler_probes/probe_double_run_hunt.al`，四模式参数，命中即 FAIL）。
- **#115（mn_chaos 单worker+stress 饥饿，长期既有）**：open 随单 worker 专项；复现驱动已写入仓库
  （`tests/coroutine/scheduler_probes/probe_chaos_single_stress.al`，实测 4/5 复现）。
- **#116（FreeAccess 交接复核）**：**resolved——无现行缺陷定论**。"静置冻结"与"交互冻结"均为
  测量伪影（空闲 UI 零重绘；pty 流控积压——修正后探针 `tests/handover/atui_liveness/` 以
  **按键响应**为活性判据，双探针 PASS）；"vm:debug 停增"为日志洪流+轮转错觉；两份
  DrainMarkStack SIGSEGV 属下游旧构建，GC 修复批次已消（同型 8/8 干净）。
- **复核连带真缺陷**：`93189e56` 指纹提交漏改 `SaveStandalone`（bundle/pack 旁路写入）→
  standalone .alc 无指纹 → 子进程加载必失配 → **bundle/自解包全流程损坏**（ut/cli 稳定 FAIL）。
  已修复（SaveStandalone 补写指纹），ut/cli 全过。
- **观测纪律入 AGENTS.md**：转储/日志不入库（证据只进问题单）；活性判据=对输入的响应而非
  输出增长；测量期禁 vm:debug；trace 走文件不走 pty-stderr。

## 验收说明

- 完整测试套件（`tests/run.sh --single`）：主套件 408/409、SPEC 298/298、单元测试 46/46。
- 唯一失败为 mem_suite 的 4 个 FAIL_LEAK（exception_churn / gc_upvalue_cycle / exception_rethrow / deep_return_forest）——经 **ASan 验证 0 泄漏错误**，判定为 macOS VmRSS 监控误判（内存峰值后未释放回 OS），非真实回归；与 CLAUDE.md「VmRSS 监控为 Linux 专属，macOS 不可靠」一致。
- mem_suite 其余 24 项 PASS，Cache 套件全 PASS。

## 未决问题收尾专项（2026-10-01 起）

> 立项：清点 reviews/issues/ 全部 open 单并依次完成。范围：#102/#103/#104/#105（修复已入树待验收）、#107/#114（高·调度器 double-run）、#115（低·单worker+stress 饥饿）、#89（设计·status 形态+ABI 冻结）。执行者兼任红蓝（用户指示）。
> **2026-10-02 收尾完成**：范围内除 #115（维持 open，深挖归单 worker 专项）外全部完成；同日完成开发方批次（2026-10-01/02 六提交）审计方审计——`50045312`/`08c18fa9`/`f0f97dbb`/`bb81041e`/`df2a5115` 通过，`c7d32c3f` 本体通过但新立 **#118**（静态解析分叉三形态 + spawn 缺参既有缺口，3 RED 守卫写入仓库，主套件预期 +3 失败记账）。全量双轮 1059/1059 ×2 + SPEC 379/379 ×2（守卫写入仓库前基线）。

| # | 分类 | 风险 | 状态 | 标题 | 日期 | 测试用例路径 |
|---|------|------|------|------|------|--------------|
| 101 | 异常系统（内建类构造） | 低 | **resolved**（2026-09-29 随 #95 批次修复合入 `f10f8cb4`，审计方验证通过；tofix 补录档案） | 内建异常类放开用户构造（typed catch/MRO/重抛全链验证） | 2026-09-28 | tests/exception/test_typed_exception_constructors.al + tests/coroutine/test_generator_type_and_refire.al 子类段 |
| 102 | 协程创建/解析器 | 低 | **resolved**（2026-10-01 验收通过） | 裸匿名协程调用尾参数被静默丢弃 | 2026-09-28 | tests/coroutine/test_co_anonymous_forms.al（调用尾场景转正） |
| 103 | 协程同步原语 | 中 | **resolved**（2026-10-01 验收通过，守卫补强两场景） | wg.wait(ms) 静默吞参数 → 永久挂死；修复为 wait([timeoutMs]) 超时形态 | 2026-09-28 | tests/coroutine/test_co_wg_wait_timeout.al（3 模式全绿；+并发等待者隔离/复用探测） |
| 104 | 协程运行时（M:N 退出协议） | 高 | **resolved**（2026-10-01 验收通过，守卫补强断言阶段） | 退出期死锁：worker 停在结果等待 cv 上时 MnShutdownWorkers join 永久阻塞 | 2026-09-28 | tests/coroutine/test_co_shutdown_result_wedge.al（3+1 模式全绿） |
| 105 | 协程运行时（单 worker 遗留路径） | 中 | **resolved**（2026-10-01 验收通过；新增缩放守卫补单 worker select 覆盖） | 并行设计的压力复现用例在单 worker 模式崩溃/挂死（select 撕除 SIGSEGV/挂死 + spawn 链挂死） | 2026-09-28 | tests/coroutine/test_co_mn_spawn_chain.al + test_co_channel_select_churn_scaled.al（新守卫 4 模式全绿） |
| 106 | 协程运行时（stress × 原生结果） | — | **non-issue（撤销）**（2026-09-28 定性：进程 CWD 伪影，相对路径断言非解释器缺陷） | stress 调度下 co 原生模块函数结果偶发错误 | 2026-09-28 | 现状钉 tests/coroutine/test_audit_variants.al（CWD 修正后全绿） |
| 107 | 协程运行时（M:N 调度器/所有权） | 高 | **resolved**（2026-10-01 修复：入队握手集中化 EnqueueRunnable；3/3 复现 → 5/5 绿 + 守卫恢复 stress 模式） | stress 调度下 park-registry ping-pong 触发 double-run 守卫 SIGABRT | 2026-09-28 | tests/coroutine/test_co_park_registry_dedup.al（stress SKIP 验证移除，3 模式全绿） |
| 114 | 协程运行时（M:N 调度器/所有权） | 高 | **resolved**（2026-10-01 修复：与 #107 同根因；四模式 × 40 轮探针 0 命中） | yieldParked 冻结阀门释放 × 观察者驱动竞态 → double-run abort（default ~12%） | 2026-09-30 | tests/coroutine/test_co_yieldpark_wedge.al（原 wedge_repro 更名；复现驱动 probe_double_run_hunt 已随 2026-10-05 卫生批次移除，等价验证 = 守卫 ×3 模式轮） |
| 115 | 协程运行时（单 worker 同步 × stress） | 中（反转后降级：测试不变量健全性，非运行时缺陷） | **resolved**（2026-10-02 审计方验收通过：反转论证严格复核成立——单 worker 单线程 ≠ 跨协程指令级顺序，微切片 RMW 丢更新属 Go 式合法语义，原「顺序语义损坏」定性作废；探针独立复跑 3×0/5） | 单 worker+stress 组合：mn_chaos worker 组计数冻结 | 2026-09-30 | tests/coroutine/test_co_mn_chaos.al（单发组合 env 见单据；复现驱动 probe_chaos_single_stress 已随 2026-10-05 卫生批次移除） |
| 116 | 下游报告/结论 | — | resolved（2026-10-01） | FreeAccess 交接案复核：无现行缺陷，"冻结"均为测量伪影，SIGSEGV 属旧构建 GC（已修） | 2026-10-01 | tests/handover/atui_liveness、tests/pty/test_pty_liveness_key_response.al 等 |
| 117 | 协程创建/编译器 | 低 | **resolved**（2026-10-01 修复：模块级函数 de-kwargs + 其余形态引导错误；SPEC §13.1 同步；2026-10-02 审计方审计发现静态解析未覆盖遮蔽/重绑定面 → 新立 #118） | `co` 调用不支持关键字实参（误导性报错） | 2026-10-01 | tests/coroutine/test_co_call_kwargs.al + test_co_call_kwargs_negative.al（3 模式全绿） |
| 118 | 编译器×协程（#117 审计延伸） | 低-中 | **resolved**（2026-10-02 审计方验收通过：四守卫 3 模式全绿 + 假阳性探针 4/4 + 15+1 写入站点穷举核对；两观察项记录于验收节不阻塞。开发方修复：CompileCo kwargs 三道作用域拒绝（遮蔽/闭包捕获/重绑定——moduleFuncRebindNames_ 15 写入站点记录）+ SpawnCoroFromStack 缺参方向默认值填补/missing required argument（方法分支同族）；三枚 RED 守卫转绿 + 新增闭包守卫；SPEC §13.1 同步） | `co` kwargs 静态解析与运行期实际被调者分叉：参数/局部遮蔽同名模块函数时静默错绑（形态 A）、元数不同时误导性运行时错误（形态 B）、模块级重绑定后编译期以旧签名误拒而普通调用同程序通过（形态 C）；关联既有缺口 F-2——co spawn 缺参方向无元数检查（延迟报 uninit） | 2026-10-02 | tests/coroutine/test_co_kwargs_shadow_reject.al、test_co_kwargs_rebind_reject.al、test_co_spawn_missing_arg_reject.al（均已转绿）+ test_co_kwargs_closure_shadow_reject.al（新增，绿） |
| 119 | 测试基建（tests/http 临时目录生命周期） | 低 | **resolved**（2026-10-02 审计方验收通过：scratch 计数 0→0、存量 52 清零、断言语义零改动；try/finally 全路径清理 `4c28433e`） | `test_server_tls.al` scratch 目录仅入口清理、无出口清理——断言失败/中止/超时被杀即泄漏 `.tmp_srv_tls_<pid>/`（含自签名密钥材料），实证 52 个 | 2026-10-02 | tests/http/test_server_tls.al（泄漏源本身；守卫断言零改动） |
| 120 | SPEC 测试基建（dogfooding） | 低 | **resolved**（2026-10-02 审计方验收通过：delay_server.al 并入 SPEC 套件全绿、test_http_timeout 重叠窗口真并发、dogfooding 恢复。开发方迁移：#123 修复后重启——delay_server.al 写入仓库（PyFloatStr 保真 Python str(float) 形态 + lifetimeSec 自终止参数）、run.sh 换启动命令 + 就绪探测、delay_server.py 删除；test_http_timeout 四段全过 + 重叠延迟真并发） | `tests/SPEC/support/delay_server.py` Python mock server 违反 AGENTS.md dogfooding 铁律（ALang http.server 能力已覆盖）；固定端口 19199 无就绪探测 | 2026-10-02 | tests/SPEC/12_module/3_native/3_http/test_http_timeout.al |
| 121 | GC 测试基建（dogfooding） | 低 | **resolved**（2026-10-07 Windows 验证通过：mem_monitor.al 写入仓库（sys.processMemory 采样 + compute_verdict 纯计算逐分支移植）；等价验证对照 Python 参考实现 40/40 判定一致含 5 组 ASan 合成用例 + mem_suite 29/29 全绿；run.sh 内联 import 改 --recompute 委派、run.ps1 换 .al monitor、mem_monitor.py 删除；plot_mem.py 豁免维持；Linux 验证随下次 Linux 全量套件复核） | mem_suite 双 Python harness：mem_monitor.py（/proc+Win32 采样+判定单源）、plot_mem.py（matplotlib）违反 AGENTS.md dogfooding 铁律 | 2026-10-02 | tests/gc/mem_suite/run.sh（消费方；src/*.al 为被测语料） |
| 122 | 编译器（顶层 if×try 补丁簿记） | **高** | **resolved**（2026-10-02 审计方验收通过：守卫 RED→GREEN 实测 + AST 授权收窄/跳转重映射审读通过。开发方修复 `93dda20f`：真根因=`return function Name(){}` 解析拆分的指令流相邻配对启发式误命中守卫体内 void return + 后续函数定义，交换破坏守卫跳转/返回值/Store 三重；改 AST 相邻性配对 + 交换时跳转重映射；守卫转绿 + 206/206 ×2） | 顶层早退守卫（`if cond { ...; return }`）+ 模块后部 try 块 → 守卫假分支跳入 return，模块静默 rc=0 退出、后续语句零执行——rc 判定守卫测试假绿（发现路径：issue_119 的 scratch 清理改造当场触发）；偏移敏感 | 2026-10-02 | tests/control_flow/test_if_return_try_body_execution.al（已转绿） |
| 123 | http.server（每实例 handler 派发） | **中** | **resolved**（2026-10-02 审计方验收通过：守卫实测转绿 + 异步完成所有权形态与 SSE 流对齐。开发方修复 `931db971`：真根因=hv 服务端单工作线程上的逐请求同步阻塞（ctx handler 等 responseReady + setThreadNum(1)），与 M:N 调度器无关；非流式改异步完成（HTTP_STATUS_NEXT + 完成路径写响应/接管 req 所有权）；守卫转绿 + http 40/40 ×3 全绿） | 单实例内重叠慢 handler 串行化：3s+3s 错峰 1s 的第二请求实测 5.03s（=前序剩余+自身，背靠背）；park/自旋/流式三形态均串行，双实例并行完全正常（3.03s）——即时 handler 可在 park 窗口插入，慢 handler 队列阻塞全部后续流量 | 2026-10-02 | tests/http/test_http_server_concurrent_delay.al（已转绿） |
| 124 | 协程运行时（channel 原语/值生命周期） | 高 | **resolved**（2026-10-10 审计方验收通过：双守卫 ×3 模式 27/27 + 全量套件绿） | 会合与 channelSelect 交接路径引用计数下溢（net -1）：传输对象提前释放/槽位复用别名 | 2026-10-03 | tests/coroutine/test_co_channel_rendezvous_object.al、test_co_channel_select_object_handoff.al |
| 125 | 协程运行时（GC 根集完整性） | 高 | **resolved**（2026-10-10 审计方验收通过：双守卫 ×3 模式 + 全量套件绿） | parked 观察者与 assist 驱动目标不被 mark 追踪：sweep 无视 refcount 释放运行中帧 | 2026-10-03 | tests/coroutine/test_co_mn_gc_result_waiters.al、test_co_mn_gc_assist_drive.al |
| 126 | 协程运行时（完成记账一致性） | 高 | **resolved**（2026-10-10 审计方验收通过：双守卫 ×3 模式 + 全量套件绿） | DONE 收尾记账缺口：stdin 注册表不清除、assist 完成不唤醒 waiter、单线程清扫缺 StdoutTeardown | 2026-10-03 | tests/coroutine/test_co_stdin_cancel_parked.al、test_co_stdin_cancel_parked_child.al |
| 127 | 模块 API（park 生命周期/帧安全） | 高 | **resolved**（2026-10-10 审计方验收通过：守卫 ×3 模式 + 全量套件绿） | 晚到完成对已释放帧 CoroUnblock：fs/os/pty/time-pool/http 无 abandon 钩子 + dnsResolve 后台线程无 retain | 2026-10-03 | tests/coroutine/test_co_os_cancel_late_delivery.al |
| 128 | 协程运行时（调度器线程契约） | 高 | **resolved**（2026-10-10 审计方验收通过：三守卫 ×3 模式 + 全量套件绿） | waitAny 在 worker 内执行主线程泵体：裸迭代 readyQueue_ 数据竞争 + 缺 parkTeardown 排除 + 自旋 | 2026-10-03 | tests/coroutine/test_co_waitany_worker_parallel.al、test_co_waitany_park_cancel_teardown.al、test_co_waitany_park_undriven_completion.al |
| 129 | 协程运行时（取消时效/原语健壮性） | 高 | **resolved**（2026-10-10 审计方验收通过：三守卫 ×3 模式 9/9 + 全量套件绿） | cancel 落在 RUNNING→park 同切片窗口即丢失 + mutex 死主不转移 + wg.wait 非 coroutine 上下文 nullptr + sc.wait 持锁驱动 | 2026-10-03 | tests/coroutine/test_co_cancel_park_window_race.al、test_co_mutex_owner_fault_waiters.al、test_co_scope_run_during_wait.al |
| 130 | 协程运行时（故障传播保真） | 中 | **resolved**（2026-10-10 审计方验收通过：守卫 ×3 模式 + 全量套件绿） | ThrowCoroFault 丢弃 value/extAttrs：sys.exit(7) 经 .result 观察 .code 丢失 | 2026-10-03 | tests/coroutine/test_co_fault_result_typed_attrs.al |
| 131 | VM 运行时（GC/Upvalue 所有权/取消路径） | 高 | **resolved**（2026-10-10 审计方验收通过：固定双测试 + 全量套件三轮绿） | 取消停泊协程 + AL_GC_THRESHOLD=1 压力：MarkProcessOne 段错误残余（单 worker 确定性） | 2026-10-04 | tests/gc/test_gc_coro_cancel_frame_churn.al、test_gc_coro_rethrow_queue_ref.al |
| 132 | 模块系统（name/attr 作用域撞名） | 中 | **resolved**（2026-10-10 审计方验收通过：守卫转绿 + 全量套件绿） | 模块 name/attr 作用域撞名 | 2026-10-05 | tests/module/test_module_name_attr_collision_scope.al |
| 133 | 原生模块（pty Windows ConPTY DA1 输入死锁） | 中高 | **resolved**（2026-10-10 审计方验收通过：W2 全量三轮 pty_da1 UT + conpty UT + pty 类目全绿；tofix_issue_133_resolved.md 恢复命名） | ConPTY 会话 DA1 请求后输入死锁 | 2026-10-06 | tofix_issue_133_resolved.md 验证配方（Windows 实机） |
| 146 | 标准库（字符串方法能力缺口） | 低 | **resolved**（2026-10-12：无参 strip/lstrip/rstrip 去首尾/左/右空白（空白集同 trim），带参前后缀剥离不变；SPEC §12.3/§9.6.11 同步；守卫 `tests/string/test_str_strip_trim_forms.al` 双轮绿，实现 `17300502`） | 字符串缺无参空白 trim（strip/rstrip 仅做前后缀剥离） | 2026-10-08 | 守卫已落 `tests/string/test_str_strip_trim_forms.al` |
| 134 | 原生模块（pty Windows ConPTY 输入投递） | 中高 | **open**（2026-10-10 W6 实机复核：driver_repaint.al 单轮 0/46 不复现（repaint 0/16、burst 0/8、resize/early 0）——与"负载/时序相关，无法内树确定性复现"的定性一致，单轮不能确证也不能否证；OS 级 ConPTY 宿主缺陷定性维持，定论待下游 FA harness 会话。原证据：扩展探针四形态实测 repaint 14/48、burst 6/24、resize/early 全零；零 ALang 代码原生对照子进程同形态同丢（2/16 VT ReadFile、3/16 记录直读、3/8 burst），记录模式证明注入按键从未成为子进程控制台输入记录，丢弃点在 conhost 输入管道内部；仓库内无修复面。缓解实证：帧合并单写丢失率 25%→4.3%（~6 倍，z≈4.5）不能归零；探针已蒸馏为套餐守卫 tests/pty/test_pty_conpty_startup_key_delivery.al 与 test_pty_conpty_repaint_key_delivery.al（Windows ConPTY 上守卫保持红态），对照件落位 tests/pty/conpty_drop/） | ConPTY 会话内注入按键在子进程持续重绘期间被吞（下游 e2e 断言后冻结 75s+ 的触发源）；触发条件=重绘输出与注入并发，窗口操作/启动窗口本身不触发；应用侧双向不可观测（写恒成功、无 ACK 通道） | 2026-10-06 | tests/pty/ 两守卫 + tests/pty/conpty_drop/ 对照（复现命令内嵌 issue 单） |
| 135 | VM/GC 分配器（slab 共享 freelist 饥饿） | **高** | **resolved**（2026-10-07 修复：`SlabAllocator::Refill` 整段搬运共享 freelist → 有界批次（kRefillBatch=64）；Windows ASan mem_suite 29/29 全绿 + coro_abandon 探针 b96=11 页恒定；AL_CO_MN=0 对照 330 倍页差实证） | 默认 M:N 运行时下 GC 堆驻留棘轮：Refill 在私有 cache 耗尽时把共享 freelist 整段搬进单线程 cache，屏障清扫（单执行器 free）× 多 worker 分配形态下，其余 worker 永久饥饿 carve 新页——coro_abandon 16s +246MB、coro_lifecycle/string_join/exception_churn 同族小步棘轮；GC live 恒小（收集正确），纯分配器驻留 | 2026-10-07 | tests/gc/mem_suite/run.ps1（ASan verdict-mode 验证）+ [GCPAGES] 探针复现命令内嵌 issue 单 |
| 136 | 协程运行时（GC safepoint 屏障覆盖面） | **高** | **resolved**（2026-10-09 审计方验收通过：tests/ut/safepoint_pool 五探针独立复跑全绿（fresh-exec 返回/并行与单 worker mark 期变异/RunFunctionToCompletion 双模式）；全量套件三轮 1113+1097+246 全绿；benchmark 无回归（baselines.md 2026-10-09 记录）） || pool/宿主线程在派发循环内自由执行不达 safepoint：屏障 mark/sweep 与容器变异并发 UAF（TSan 50 race 实证）、fresh pool exec 无基帧嵌套循环死循环、RunFunctionToCompletion 计数污染屏障提前触发——quorum 成员资格静态而「正在执行 ALang」动态 | 2026-10-05 | tests/ut/safepoint_pool/（needs_lang_obj）+ tests/http/test_http_post_streaming_gc_churn.al |
| 137 | VM 内存安全（未定位野写） | 中 | **resolved（2026-10-25 审计方 Linux x86_64 TSan 会话验收通过：验收前置「复跑最小复现 + safepoint_pool UT」全部达成——`n = 1` ×8 rc=0、500 轮 list/dict churn ×3 rc=0、safepoint_pool UT 五探针（TSan 全量插桩逐对象编译 -flto 链接）全 PASS 0 race；park_registry_dedup/spawn_chain/select_churn/gc_result_waiters 四守卫 TSan 0 race；金丝雀/现场排查三件套维持默认在线。原 macOS arm64 矩阵（2026-10-16）+ 本次 Linux 矩阵 = 双平台完成；布局敏感性实验经评估跳过（写者族已由 #164/ad1d86bc 修复 + 双平台矩阵干净，尾置缓解保留）。tofix_issue_137.md 已 rename _resolved。副产品：mn_chaos 在 Linux TSan 暴露新竞态 → #208（代码晚于本单矩阵，不阻塞本单）** | 仅 TSan 全量插桩复现（macOS arm64）：`n = 1` 最小程序首个 GC 屏障轮 `ReapDeadUpvalues` 读 `allUpvalues_ == 0x52/0x56`；普通/ASan 构建干净 | 2026-10-06 | 复现命令内嵌 issue 单（无守卫，TSan-only）+ 本次 Linux 矩阵记录于 tofix_issue_137_resolved.md |
| 138 | fs（Windows 平台能力缺口） | 中 | **resolved**（2026-10-10 审计方验收通过：W4 attrib +h 对照探针 PASS（hidden=true/system=false、scandir 携带标志、normal 对照 false）。原记录：2026-10-08 修复 `819ff7ff`：fs.stat/scandir 增加 hidden/system 字段（Windows GetFileAttributesExW，POSIX 始终 false），Windows ctime/atime 由 Win32 文件时间填充；win-host 实机 attrib +h 对照验证通过，SPEC §12.3.6 同步；win-host 聚焦回归 coroutine/class/fs/string 三轮 247+247+153 全绿） || Windows 文件属性（hidden/system）未暴露：`fs.stat`/`fs.listDir` 无平台原生隐藏语义字段，下游只能按 unix dot 惯例近似（非 SPEC 违背——§12.3.6 字段表与实现一致，属能力缺口） | 2026-10-07 | 复现命令内嵌 issue 单（attrib +h 对照） |
| 139 | runtime（M:N 调度 × signal × watchdog 覆盖面） | **高** | **resolved**（watchdog 对该形态探测不到的缺陷已修复并实测完成（`614986c1` quiescent blocking pump 检查，30s dump+abort）；死锁本体（waitSignal 无 UI 泵归属）2026-10-08 净化环境重测完成：任何 env 组合均不复现、泵归属链路静态核对成立、载体用例入库 `5452c780`——进程从无声挂死变为可观测 abort，现进一步为不复现） | `signal.waitSignal` 在无 UI 泵的 M:N 进程死锁：事件循环停在无注册唤醒的阻塞泵上，基础 watchdog 30 秒 stale-timer 检查对该形态沉默 | 2026-10-07 | 复现命令内嵌 issue 单（Windows 11 修剪版最小负载） |
| 140 | tests/coroutine（测试设计债） | 中 | **resolved**（2026-10-08 修复 `abccf0c3`：按方向 1 重设计——保留主协程预投喂、删除 feeder 协程（双重投喂在当前 stdin 队列语义下不可满足是根因）；协程上下文 feedInput 覆盖由 test_co_input_prompt_once.al 承载；三模式轮实测全绿） || `test_co_intrinsic_io.al` 双重投喂形态在当前 stdin 队列语义下不可满足，Windows 默认轮固定红点，掩盖新增回归 | 2026-10-08 | tests/coroutine/test_co_intrinsic_io.al |
| 141 | VM 内存安全（slab 堆内陈旧写→延迟野解引用） | **高** | **resolved（2026-11-07 审计方验收：写者类经 #164 闭合 + TSan 四类修复验收；下游 FA Windows 金丝雀复验按平台受限裁定以代码审阅验收）** || FreeAccess（Windows ASan）点击 A 区域一次性崩溃：`Refill` 共享 freelist 行走（gc.h:347）野指针 AV，T13=M:N worker——共享 freelist 第 2 节点 `next` 为野值；slab 页内无隔离区 ASan 不可见；崩溃树含 `12fa2734`（#137 关单实验不覆盖 Windows+FA 路径）；#135 有界 refill 使 freelist 深驻留（f 实测 7478）= 陈旧写落点漂移的暴露放大器；分配器守恒已实证（VERIFY 双级全绿） | 2026-10-08 | 复现命令内嵌 issue 单（pty 自动化 soak 配方；守卫=金丝雀/走查默认在线） |
| 142 | VM/事件循环（停机路径） | 低 | **resolved**（2026-10-08 修复 `19ba79ed`：StopEventLoop 以 stopped.exchange(true) 幂等化——仅 false→true 迁移写停机字节，重复调用方成为 no-op（ResetEventLoopStop 重置后重新武装）；EAGAIN 风暴随重复写消失，err.txt 实测 0 行 ERROR） || `StopEventLoop` write(stopPipe) EAGAIN 风暴：停机阶段多调用方紧循环重复停机写填满 64KB 管道（65536 待消费字节），EAGAIN 仅 LOG_E 无幂等/退避——macOS ASan 实测每轮 5-6 万行 ERROR 刷屏 + 关停 CPU 空转；非内存安全 | 2026-10-08 | 复现命令内嵌 issue 单（mem_exception_churn ASan 下 err.txt 计数） |
| 143 | VM/GC 分配器（驻留低效，有界） | 低-中 | **resolved**（2026-10-08 判据修正 + 数据刷新（分配器实现面维持原样）：HEAD release 实测 slabPages 平台约 157 页（守恒成立）且 mem_suite release 29/29 全绿——单据原 9→35 数据早于 #136 等提交、机制已变；候选可调项（深度自适应批量/carve 溢出限量/高水位下调）ASan 实测均不清除伪影（896→704→640kB）。真根因=判定信号错位：ASan 判定用 ReservedBytes（页棘轮+工作负载瞬态需求形状），泄漏应以 live 下限衡量。修复：ALLOC_TRACE 增发 live 对象数（GcCollector::LiveObjectCount），监控改判相邻尾四分位 live 最小值（post-sweep 下限）增长，实现见 `e0fa885a`——exception_churn/rc_intrinsic_churn 双双转 PASS（下限 27→21 / 515→57），真泄漏探针仍正确 FAIL_LEAK（+48 万对象）） || 有界 refill 后共享 freelist 深驻留：批量 64 相对每轮需求偏小→每轮被打空→空窗超量 carve→页数慢 plateau（守恒实证：页×槽=f+cache+live）；单 worker 同样棘轮（排除跨线程解释）；macOS ASan mem_suite exception_churn/rc_intrinsic_churn FAIL_LEAK 判定伪影（ramp 被拉进窗口），固定 27/29 噪声 | 2026-10-08 | AL_GC_THRESHOLD=5000 AL_GC_STATS=1 AL_SLAB_DEPTH=1 探针（命令内嵌 issue 单） |
| 147 | runtime（观测性：协程 fault 上报 × watchdog dump 覆盖面） | 中高 | **resolved**（2026-10-08 修复 `63f57a9d`：MarkUnobservedFault 标记即打印顶层同格式报错行 + watchdog dump 新增 Unobserved Coroutine Faults 小节（计数/类别/消息/现场，`VM::FormatUnobservedFaults` 互斥保护 sysmon 快照）；先红后绿，watchdog 守卫 5/5 两轮全绿，`--only watchdog,coroutine,gc` 三轮 517 次执行除既有 flakes 外无回归） | 无观察者协程 fault 的上报被延迟到 Run() 正常结束，挂死进 watchdog abort 时 fault 零痕迹：控制台无输出、dump 只含 readyQueue_ 协程（faulted 帧 DONE 不可见），sender-fault 死锁伪装成纯逻辑死锁误导排查 | 2026-10-08 | tests/watchdog/test_watchdog_fault_unobserved_visible.al |
| 148 | 协程运行时（single-worker × waitAll DONE bookkeeping） | 中 | **resolved**（2026-10-10 审计方验收通过：W3 单 worker 轮在 W2 三轮全绿（修复前 win-host 5/5 确定性失败）。原记录：2026-10-08 修复 `50a13899`+`bfdacb33`：单 worker EnqueueRunnable 直推 readyQueue_ 不 kick 事件环——回调上下文的唤醒落在协调者阻塞于 RunEventLoop 的窗口内，READY 协程等到下一个无关事件才被驱动；新增 coordinatorPumping_ 标志圈定阻塞泵窗口，窗口内推送补发 StopEventLoop（并行运行时已有同形 kick）。macOS 三模式回归 153/153 ×3；Windows 单 worker 轮待下次 win-host 会话复核） || 无驱动 waitAll worker 被完成唤醒到 READY 后不再被重驱：AL_CO_MAXPROCS=1 下 `test_co_waitall_worker_park_observer` Case 2 确定性失败（第二个 waitAll worker 停在 ready，5/5），多 worker/stress 轮不受影响；single-worker 回归验证失真，同族 park 路径需排查 | 2026-10-08 | tests/coroutine/test_co_waitall_worker_park_observer.al（单 worker 轮确定性复现） |
| 144 | class/编译器（NewObject 首实参 × 裸调用解析） | 高 | **resolved**（2026-10-08 修复 `b50abafd`：`name(list)` 糖在四处判定点加属性成员守卫（本类 ClassInfo / 导入初始化表），未命中属性的裸调用按位置实参求值，实参表不再静默丢弃；守卫转绿 + 跨模块 mixed-named 回归复验） | 类方法内类实例化调用的首实参为裸收者调用时整个实参表被丢弃（对象以默认值构造），与 SPEC §7.5.7 矛盾，阻塞下游 `this.` 规范清理 | 2026-10-08 | tests/class/test_class_barename_method_call_direct_arg.al |
| 145 | class/语义（for 循环变量 × 属性遮蔽） | 中 | **resolved**（2026-10-08 修复 `8d5d375e`：真局部（for-in 元素/局部/参数）在裸读取与复合赋值存储中压过同名属性，写读对称，循环后保留末次值；守卫转绿） | for 循环变量与类属性重名时写进局部槽、读到属性（写读不对称）；结论：局部遮蔽属性（SPEC §5.2.2 保留语义） | 2026-10-08 | tests/class/test_class_forvar_shadow_attr_read.al |
| 149 | class/编译器（多继承兄弟分支 × 裸调用） | 高 | **resolved**（2026-10-08 修复 `55f15757`：无模块绑定的未知名在方法内回落为隐式 this 动态派发（CallMethodImm/CallMethodKw，moduleTopLevelNames_ 守卫），兄弟分支方法可达；守卫转绿，模块函数优先级保持） | 多继承下裸方法调用不沿兄弟分支解析（NameError），显式 this. 正常——SPEC §7.5.7 等价性破坏 | 2026-10-08 | tests/class/test_class_mi_sibling_bare_call.al |
| 150 | class/编译器（成员读取 × 裸写劫持） | 高 | **resolved**（2026-10-08 修复 `0a8a781d`：成员读取内联的属性名串不再被存量局部判定劫持为 StoreLocal，裸写回落隐式 this 属性存储；守卫转绿） | 方法内出现同名成员读取后裸属性写静默失效（属性保持原值、局部读取也取不到），破坏 §7.5.7 属性隐式写入等价性 | 2026-10-08 | tests/class/test_class_bare_write_member_read_shadow.al |
| 151 | class/编译器（内置撞名 × 裸成员读取） | 高 | **resolved**（2026-10-08 修复 `d508a146`：裸成员读取/接收者解析属性优先（call/assign/裸读三实体路径跳过全局层）+ `builtin.<intrinsic>(...)` 逃逸通道；守卫扩展退路断言转绿，SPEC §7.5.8 同步） | 属性名与内置函数撞名时裸成员读取直接 NameError（属性不可达）；结论：属性优先 + builtin. 前缀作为调用内置的退路 | 2026-10-08 | tests/class/test_class_builtin_name_collision_read.al |
| 152 | 编译器健壮性（二元链编译期递归爆栈） | 高 | **resolved**（2026-10-09 修复 `09c74167`：AL_COMPILE_DEPTH 编译器表达式遍历限深——CallExprHandler 分发点 RAII 深度守卫，默认 1000 可 env 调整；eval/exec 编译失败转可捕获 RuntimeError；SPEC §24.7 同步；守卫转绿） | 左结合二元运算链（16000 项 `1+1+...`）编译期 SIGSEGV；eval 动态构造 20000 项链解释执行中崩溃 | 2026-10-09 | tests/fuzz/test_binop_chain_eval_crash.al（RED） |
| 153 | 解析器健壮性（空类名崩溃） | 高 | **resolved**（2026-10-09 修复 `5f27edba`：ParseClassDef 对 `class` 后空类名带位拒绝（expected class name after 'class'），不再解引用 nullptr；守卫转绿） | `class` 后缺类名直接接 `{` 时 SIGSEGV（rc=139），无任何诊断；对照 `function() {}` 为合法匿名函数 | 2026-10-09 | tests/fuzz/test_class_anon_name_parse_segv.al（RED） |
| 154 | 运行时（watchdog quiescent-pump × BlockingWorkQueue 等待盲区） | 高 | **resolved**（2026-10-09 修复 `f9f3c0c2`：CoroCompletionHub 池在飞完成探测定时器（500ms 自续期，最后任务排干后自然停止）令阻塞泵入口非静默；BlockingWorkQueue Submit/Worker 配对通知统一覆盖 fs/os/pty/time/http；http_hv 补 Initialize；watchdog 语义判别保持（通道死锁仍 abort）；SPEC §24.3.1 同步；守卫转绿） | 协程上下文 `os.system("sleep 60")`/`os.sleep(35)` 超 watchdog 超时 → 父 VM quiescent-pump abort（rc=134）；fs 异步读/os.popen 同形态，操作 <30s 全靠偶然性维系 | 2026-10-09 | tests/watchdog/test_watchdog_pool_wait_kill.al（RED，.env 钉 2s 超时） |
| 155 | 词法/编译器（基数前缀静默零值） | 中-高 | **resolved**（2026-10-09 修复 `bdee56de`：词法层显式拒绝——空基数前缀（0x/0X 后零位数字，RadixPrefixNoDigits）+ 数字-标识符粘连（123abc/0b1010/0o17/1e/1excel/0x1G/0xFF_，DigitIdentifierGlue，含指数失败尾）；合法形态全数不受影响；ut/lexer 同步；SPEC §2.1 同步；守卫转绿） | `x = 0x` 静默赋 0：零位基数前缀回落十进制 + 残字变裸名语句，rc=0 零诊断；`0x1F` 正常=31 说明仅零位形态漏收 | 2026-10-09 | tests/fuzz/test_radix_prefix_silent_zero.al（RED） |
| 156 | 编译器（AugAssign 非法目标静默吞） | 中-高 | **resolved**（2026-10-09 修复 `0ffac0b5`：CompileAugAssign 目标白名单（Name/Attribute/Subscript）链尾补 else 拒绝——invalid augmented-assignment target 带位置编译错误；副作用不再先行；SPEC §4.6.2 同步；守卫转绿） | `1 += 2`/`f() += 1`/`"s" += "t"` 编译运行双成功、计算结果静默丢弃；f 被调用但其返回值与增量一起消失 | 2026-10-09 | tests/fuzz/test_augassign_invalid_target_silent.al（RED） |
| 157 | 词法跨平台（CRLF 源拒收） | 中 | **resolved**（2026-10-09 修复 `2ea94961`：ReadLine 剥除行尾 \r（文件流与 eval 串流路径统一，CRLF 与 LF 行为一致）；孤立 \r 保持拒绝且消息转义形态 '\x0d' 可检索；SPEC §17.5 同步；守卫转正并更名） | CRLF 行尾源文件无法解析（`\r` 未剥除报 `unrecognized character ''`）；Windows 工具链/git autocrlf 检出形态一律拒收，命中面比 BOM（#10 同族）更广 | 2026-10-09 | tests/fuzz/test_crlf_source_eval_parse.al（GREEN） |
| 158 | 内置函数边界（int(str) 溢出环绕） | 低-中 | **resolved**（2026-10-09 修复 `050efd89`：int(str) 溢出统一 ValueError——std::stoll 直读替换 ParseInt64Literal 的 uint64 回退环绕路径（任何进制），strtol ERANGE 语义；源码字面量与类型化输入路径不变；SPEC §18.6 两处同步；守卫转绿） | `int("9223372036854775808")`（INT64_MAX+1）环绕为 INT64_MIN，更长数字串才 ValueError——越界输入一半静默环绕出相反符号脏值 | 2026-10-09 | tests/fuzz/test_int_str_int64_wrap.al（RED） |
| 159 | 内置函数边界（float(str) 下溢误拒） | 低-中 | **resolved**（2026-10-09 修复 `98a2d704`：float(str) 下溢（1e-400）→0.0、次正规数原值（strtod 重解析判 errno），上溢（1e309）保留 ValueError 与 §2.2 字面量幅度校验对齐；SPEC §18.6 同步；守卫转绿） | `float("1e-400")` 报 ValueError——IEEE 下溢（值可表示为 0.0）被当非法输入；跨语言数据交换中对方合法产出的极小值文本无法解析 | 2026-10-09 | tests/fuzz/test_float_str_underflow_reject.al（RED） |
| 160 | 解析/类语义（嵌套类静默丢弃） | 低 | **closed（invalid——误诊，2026-10-09 核查定论 `cb11fa3c`：SPEC §7.5.6 自 2026-05 即支持嵌套类（外层类词法作用域，方法/属性初始化位置实例化），hasattr(A,"B") false 为设计行为（嵌套类不是类属性）；原修复候选 (a) 会破坏既有契约与测试面；守卫改钉 §7.5.6 实际语义转绿） | `class A { class B {} }` 嵌套类定义既不报错也不生效（hasattr(A,"B") false），后续 `A.B` 引用 NameError 远离真实病因 | 2026-10-09 | tests/fuzz/test_nested_class_silent_drop.al（RED） |
| 161 | VM 内存管理（字符串驻留池 × 运行时数据混淆） | 高 | **resolved**（2026-10-09 修复 `052d82d2`：MakeDataString 移除 ≤256B Intern 分支全量 StoreUnique——运行时数据字符串不再进入永不过期驻留池；编译期常量/标识符/InternDeep 保持 Intern；守卫 +47MB→+32KB 转绿；SPEC §22.5 + baselines 勘误同步） | 唯一短运行时字符串（≤256B）经 MakeDataString→Intern 永久驻留为 GC 根：fstr/str/repr/readLine 等每次唯一产出一条不回收，300k 迭代 +47MB 且循环退出后 6 轮 GC 零释放；对照 concat/StoreUnique 与 str(int) 快路径全干净——f-string 是推荐字符串构建方式，长驻宿主按吞吐线性涨 RSS 无上限 | 2026-10-09 | tests/gc/test_gc_ex_payload_string_retention.al（RED，.env 钉阈值；RSS 双腿判据 16MB 分界，对照腿 6 轮实测稳定 +2.5MB） |
| 162 | VM I/O（stdout 协作写 × 反压尾部丢失 × 吞吐塌缩） | 高 | **resolved**（2026-10-09 修复 `df6cdf25`：形态1定论为内核级——macOS pty slave 上 O_NONBLOCK 写成功后立即 exit，tty outq 未转移尾部被内核丢弃（C 实验判别：阻塞写/翻回阻塞/tcdrain 均送达，非阻塞写+立即退出 5/5 丢失，延迟退出仍丢排除时序）；修复=VM::RestoreStdoutAtExit（~VM 与 EmergencyReleaseAll 双挂点：冲刷 parked 余量 + fd1 翻回阻塞）；形态2定性反转=内核粒度而非丢失唤醒（slave outq 上限 1024B，每 park/drain 周期恰推进一块，吞吐=1024×读端节奏）；守卫移入 tests/io 重定标（stall 3×4MB、throttle 2×768KB@25ms、下限 60KB/5s）45/45 断言双轮 PASS，单据附判别实验表） | 64×128KB 突发下 stall×3 尾部 END 11B 整条丢失（载荷逐字节完整、child exit 0）；throttle×2 吞吐塌缩 1.6KB/s 永不完成；下游 FreeAccess TUI 间歇帧损坏与解码崩溃同族 | 2026-10-09 | tests/io/test_stdout_backpressure_pty_reader.al（已转绿） |
| 163 | VM（方法调用分派 × 闭包 upvalue 绑定） | **致命** | **resolved**（2026-10-10 修复 `bebcba6a`：新增 FindMethodClosureWithUpvalues——五条分派路径（CallMethod/Imm/LoadLocalImm/Explicit + 生成器方法）按接收者类布局 O(1) 解析实例 flatAttrs 中的每实例方法闭包并绑定 frame_->upvalues（retainedCallable 锚定）；PushFrame 补 upvalues 复位（帧槽复用不再泄漏陈旧数组）；Load/StoreUpvalue 空数组守卫改可捕获 RuntimeError；连带编译器修复——类方法体编译缺 CompileFunction 的 externDeclaredNames/tryDepth/enclosingTries 三边界，方法内 extern x 泄漏至外层函数致后续读取误编译为模块 LoadGlobal（NameError）） | 函数内定义类 + 方法引用外层函数局部（SPEC §6.7.1「自动 upvalue」），首次方法调用即 SIGSEGV（fault addr 0x0，rc=139，无诊断）；13 行单文件确定性复现，读侧 LoadUpvalue/写侧（extern）StoreUpvalue 双崩；`al -c` 证实方法首指令 LoadUpvalue 0 (x)——编译期生成、运行期无消费路径 | 2026-10-09 | tests/class/test_class_funclocal_method_freevar_call.al（已转绿；生成器方法自由变量复现同步验证） |
| 164 | VM 内存安全（attrs 桶存储 × 开放 upvalue 悬垂） | **致命** | **resolved**（2026-10-10 修复 `84ae3685`：FindLoadedName 增加 fromFrameVars 出参——帧 vars 源保持开放 upvalue 存活别名 + 弹帧闭合不变；非帧源（模块/对象 attrs 桶槽位、names 表项）一律改走 FindOrCreateCellUpvalue 捕获即快照（isClosed cell，不进 openUpvalues_ 链，allUpvalues_ 照常被 GC 追踪），同帧执行期创建的兄弟闭包经 Frame::captureCells（帧级去重索引）共享 cell——get/set 互通成立；PushFrame 复位 captureCells；语义定论=非帧源捕获为实例化时快照（值语义），帧源别名-冻结语义不变；ASan 双向 UAF 消除） | 函数内定义类 + 类属性闭包捕获外层局部 + 定义函数返回后实例化 + 名字恰为模块动态属性 → 捕获落 attrs 槽位；attrs 再增长触发 Rehash 后 release 读 `<invalid>` 静默脏值、写腐蚀已释放内存；四条件组合下游 FreeAccess（模块化+动态属性+高频属性写）全命中 | 2026-10-09 | tests/gc/test_gc_upvalue_module_attrs_dangle.al（已转绿，release+ASan 双构建）+ fixture tests/gc/upvalue_attrmod.al |
| 165 | 协程运行时（M:N assist 泵 × 原生栈耗尽 × abort 现场排查盲区） | **致命** | **resolved**（2026-10-10 修复 `e193a186`：RunCoroUntilDone 免计入口（DONE 早退/自等环检/PoolThreadWaitDone）后深度记账，超限（默认 64，AL_CO_WAIT_CHAIN_DEPTH 可调，与 AL_RECURSION_LIMIT 同款解析器）在压帧前抛可捕获 RuntimeError；停车链守卫保持互补；现场排查加固=lang/common/crash_stack.h 每线程 256KB 备用信号栈（main/M:N worker/池线程各自注册）+ SIGSEGV/SIGBUS/SIGABRT 全部 SA_ONSTACK；A/B 实证：强制真溢出基线 stderr 0 字节 → 修复后 193 行现场排查 + dump + 64 帧回溯） | 链式协程 wait（递归 spawn+wait 每节点）深度 ~91（默认 8MB 栈）即概率性静默 SIGBUS/SIGILL，stderr 全空无 crash dump；5000 层 9 采样 8 崩 1 干净错；单 worker/非 M:N 阈值 ~2000 同样死（.ips 明示 excessive recursion）；用户可达形态：递归并行遍历/分治 | 2026-10-09 | tests/coroutine/test_co_wait_chain_native_stack.al（已转绿，三模式 154×3 全绿） |
| 166 | 解析器（调用实参列表 × 行尾静默终止） | 高 | **resolved**（2026-10-10 修复 `eda11e7f`：ParseCallArgs 两处静默出口改响亮编译错误——实参循环内既非 ,/) 又无关键字续行、以及 `(` 后首 token 不可作实参起始的后备，均报 `unterminated call, expected ')'`（对齐列表字面量 invalid list ending 行为）；合法形态显式验证保持：,行尾续行/注释续行/`(`后换行/关键字无逗号续行/ParseExpr 跨行二元续接/括号新行守卫；守卫假绿放大器实证=path 测试两文件的漏括号笔误被旧解析器静默吞断言多年） | `print("A"`（无注释纯漏括号）静默丢弃零诊断；`x = abs(-5` 把 abs intrinsic 赋给 x；`assert(... // c, "msg")` 断言蒸发；rc=0 全程无警告 | 2026-10-09 | tests/parser/test_unterminated_call_silent_drop.al + .expected（已转绿）；连带修正 tests/path/test_path_parse_format.al、test_path_resolve_relative.al 漏括号（断言恢复生效） |
| 167 | 协程运行时（mutex 死主交接 FIFO 序抖动） | 高 | **resolved（2026-11-07 审计方验收：归因反转结论 + 重写守卫全绿）** | mutex 死主释放 FIFO 交接在并行运行时下概率性越序（[1,2,4,3] 类形态，SPEC 13.13.1 承诺失守）；守卫抖红干扰验证 | 2026-10-10 | tests/coroutine/test_co_mutex_dead_owner_fifo_breadth.al（常驻看护，概率性复现） |
| 168 | gc 现场排查工具（AL_SLAB_TRAP mprotect 陷阱 × 线程 cache） | 高 | **resolved**（2026-10-10 修复 `4229ba83`：根因=保护判据不健全——freedCount 为累计计数被合法再分配循环与过早释放写者双向虚增，页仍有活跃槽位即被 mprotect，陷阱页节点经共享 freelist/refill 拼入线程 cache 后 pop 分发只读内存；修复=保护前存在性核验（全部槽位须在共享 freelist 或 quarantine，位图标记）+ 共享 freelist 剥离 + trap 模式禁用 cache 分发（Refill 不再 splice，线程 cache 恒空）+ trap 模式 Free 站点恒跑 VerifyPtr；trap 关闭路径仅增静态布尔分支（gc_pause 103/class_instantiate 494 基线区间内）） | FA pty soak TRAP=1 boot 即 SIGBUS（cache-pop 弹出陷阱页节点，无辜 GcNew 写只读页）；trap-churn 带 .env 基线 8/8 秒崩；工具不可用阻断 #141 TRAP soak 完成路径 | 2026-10-10 | tests/gc/test_gc_slab_trap_churn.al（.env 驱动已转绿 6/6）+ FA soak TRAP=1 15/15 验收（FA 驱动已随 agent/ 资产清理删除，记录内嵌 #141/#168） |
| 169 | VM 内建（setRawMode 漏清 IEXTEN） | 中 | **resolved**（2026-10-10 修复 `3e0b6ba5`：EnableRaw c_lflag 掩码补 IEXTEN（对齐 cfmakeraw；VREPRINT/VWERASE 随 ICANON 已失效、ISIG 组已清）——^V(VLNEXT)/^O(VDISCARD) 不再被 line discipline 丢弃；Windows 无 VLNEXT 机制不涉及；pty 守卫真 tty 子进程断言 \x16+Z 逐字节交付，基线 RED 复核一致） | POSIX 上所有 raw 模式 TUI 收不到 Ctrl+V（粘贴失效且应用层无法自救），^O 附带触发输出丢弃切换；字节在内核层消失，任何读法都拿不到 | 2026-10-10 | tests/pty/test_pty_rawmode_iexten_vlnext.al（已转绿，POSIX-only） |
| 170 | 可移植性（Windows 构建断裂） | 高 | **resolved**（2026-10-10 修复 `1ff8d2f`：RestoreStdoutAtExit 平台分流 + crash_stack.h/crash_dump.cc Windows 空桩补齐；win-host MSVC build RC=0 + macOS 全量 1130/1114/247 绿；审计方审计 W1 步骤发现，红蓝兼任修复） | 波次三处 POSIX 专属代码（stdout 退出冲刷 fcntl/write、RegisterSignalAltStack 调用点、CrashDumpMemory 引用）未按 #74 先例做 _WIN32 分流/空桩——master 在 Windows 三连断（C2065/C3861/C2039/LNK2019） | 2026-10-10 | win-host build.ps1 RC=0 即守卫；issue_170_windows_build_posix_forensics_20261010.md |
| 172 | VM/GC 内存安全（Windows × 现场排查工具） | 高 | **open**（Windows 面待实机复核：W2 验证直跑捕获，复现命令已中立化；金丝雀按设计工作——真实槽位覆写实证，与 #141 野写追猎同族候选，需甄别 trap 机制自身） | TRAP=1 churn 下 [SLABCANARY] slot 0000023CD77DFFF0 qword 2 被覆写（+24=5afec0debaadf0d2）后 AV 0xC0000005；#168 macOS 面验收不受影响，Windows trap 面不可用 | 2026-10-10 | tests/gc/test_gc_slab_trap_churn.al（TRAP=1，Windows） |
| 173 | tests 可移植性（win-host 验证测试面） | 低-中 | **resolved（2026-11-07 审计方验收：树内三项处置核验 + macOS 守卫直跑绿；Windows 实机复核按平台受限裁定以代码审阅验收）** | (a) `'sleep' is not recognized` → os.system rc=1 断言失败；(b) ConPTY outq 语义与 macOS pty 不同；(c) stress 轮 FAIL 一次、直跑 PASS | 2026-10-10 | tests/watchdog/test_watchdog_pool_wait_kill.al、tests/io/test_stdout_backpressure_pty_reader.al、tests/coroutine/test_co_state_pins.al |
| 176 | fs/内存安全（Windows 专属崩溃） | 中高 | **已修复（2026-10-29：根因 = CycleRound 缺 retired-buffer drain（#228），67cc4b4d 补双路 DrainDeferredFrees 后 Windows 主机 run 3 + rf2 复核 mem_suite fs_finalize 两轮 PASS，0xC0000409 不再复现；待实机终验注记可撤）** | mem_suite [fs_finalize] churn 1980 采样后 fail-fast（0xC0000409），同名 C+ |
| 177 | VM 运行时（事件循环输入后空转） | 高 | **non-issue（2026-12-28 落账：三次带仪表复测未复现——2026-10-12/2026-12-20/2026-12-28，末次含 FreeAccess 实机 A/B 量化数据；残留 ~2% idle 增量不构成本单形态）**（原记录：2026-10-12 复测：当前 HEAD A/B 双臂 user 0.23s/0.34s / 38s real，空转未复现——建档以来的调度/事件环改动或已消除该现象暴露；`AL_EV_DBG=1` kqueue 逐事件现场排查探针落地（filter/data/flags），复测期间仅一次性 timer ~33/s 正常节奏；`q` 5s 退出判据在下游当前构建双臂均失效（断言过时），待下游以当前构建复核） | 鼠标输入事件后 RunEventLoop 近零超时高频空转烧满一核（建档时 4/4 确定性）；伴随输入处理延迟 | 2026-10-10 | tests/handover/mouse_input_spin/repro.al（env-var 化：AL_BIN/AL_APP；现场排查用 AL_EV_DBG=1） |
| 178 | Windows 平台（套件 4 项预存在失败） | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方在当前树上逐项复跑四个用例全部通过，待审计方验收；此前：2026-12-30 审计方本轮未能完成验收）**。原记录：tofix（2026-12-27 开发方实机复核：原四项在当前树 d14c45487 的 Windows 全量轮主轮与 GC 内存套件中全部通过，待审计方验收；以下为历史记录——4 项中 3 项树内处置已落：pty.readBytes Windows 臂补齐（长度感知 + DA1 + 协程分派）、watchdog 子进程平台化、反压守卫 Windows SKIP 门；余 mem_suite fs_finalize 0xC0000409 与 slab trap VirtualProtect 两项待实机定位；全部待 Windows 实机复核） | Windows 全量套件固定 4 项红噪声，遮蔽回归判别 | 2026-10-12 | 复现命令内嵌 issue_178 单（已中立化） |
| 179 | 原生模块（pty 恢复错误路径泄漏） | 低-中 | **resolved**（2026-10-13 红军修复：单内三站点 + 同族扫查新增三站点（os.system、fs.writeFile partial-write、fs.copyFile I/O-error 变体）统一按 `e77e2731` 正面范式收尾（消息拷入 std::string → free → throw）；守卫 `tests/ut/resume_free`（ASan freed-chunk poison 判定，红/绿双验）；**2026-10-13 审计方验收通过**：守卫复跑绿 + 聚焦回归 210/210/210/154 精确复现 + 独立全量扫查无残余豁口；Windows 臂待实机轮复核） | 协程上下文 pty/os/fs 异步读失败每次泄漏 ctx + errorMsg strdup（throw 豁口，`#63` 纪律残余）；触发面窄，非功能缺陷 | 2026-10-13 | tests/ut/resume_free/（确定性故障注入守卫）；单据 issue_179 + tofix_issue_179_resolved.md |
| 182 | VM 事件循环 × 协程 I/O 唤醒（忙碌主循环 stdin 丢失唤醒/fd 饥饿） | 高 | **resolved**（2026-10-13 三笔修复：`04ff3415` 补 POSIX PollStdinOnce（poll+FIONREAD 门控）、`caf5eb06` 非 WAITING 忙碌路径补时间门控 fd 交付守卫、`af6d4322` 守卫收敛 POSIX-only（Windows console spurious 唤醒回归，见 #183）；守卫 `tests/pty/test_pty_stdin_readraw_busy_wake.al` 红 5/5 → 绿 8/8；全量 1143+1121+247 三轮全绿；Windows 全量回基线失败集无新增） | channelSelect park 为 SUSPENDED+轮询 timer，anyWaiting 只数 WAITING → 忙重扫绕过全部 fd 交付路径；且 PollStdinOnce POSIX 臂为空壳 | 2026-10-13 | tests/pty/test_pty_stdin_readraw_busy_wake.al；单据 issue_182 |
| 183 | vm/coroutine（Windows 忙碌主路径 console stdin 交付：record-vs-keystroke 消费协议缺失） | 中-高 | **resolved（2026-11-07 审计方验收：record-vs-keystroke 协议 diff 审读通过 + Windows 主机 pty 全绿在案）** | Windows 忙主循环 + stdin 读者应用输入饥饿（以完全停滞交付规避） | 2026-10-13 | powershell tests\run.ps1 -only pty（Windows 主机批次腿） |
| 171 | VM（InstCallMethodImm 丢弃返回值路径状态损坏） | 高 | **resolved（2026-11-07 审计方验收：共享 retainer 注册表 diff 审读通过；下游 A/B 受 atui 漂移受阻，按平台受限裁定以代码审阅验收）** | 特定方法体形态下兄弟协程事件处理停摆（后期 SLABDBL double free SIGSEGV）；触发依赖宿主协程组合与时序 | 2026-10-10 | 复现形态内嵌 issue_171_instcallmethodimm_discard_ret_corruption_20261010.md（下游移交单） |
| 180 | 编译器（闭包晚赋值父局部捕获） | 中 | **resolved**（2026-10-13 审计方验收通过：三守卫 ×3 模式 9/9 + 七项边界探针全过 + 验证 1141/1119/247 全绿；开发方修复 `3b5f6131` 前向局部预扫描 + `ea87af3d` Code 先构造修正——小单元 NameError 与大单元 void 上值同根） | 闭包读取"闭包创建之后才赋值"的父函数局部：小编译单元 NameError、大编译单元读到 void 全局——SPEC §6.7 读取自动解析违背，行为随编译上下文漂移 | 2026-10-12 | tests/functions/test_closure_late_upvalue_read_live_binding.al、test_closure_upvalue_late_parent_local_binding.al、test_closure_many_functions_compile_order.al |
| 181 | 编译器（PushForwardLocalNames 编译期 SIGSEGV） | 高 | **resolved**（2026-10-13 审计方验收通过：真实下游复现 ut_menubar.al 17 函数 86/86 全绿 rc=0（修复前编译期 SIGSEGV 139）+ 编译序守卫 ×3 模式绿；单据合并于 tofix_issue_181_resolved.md（协议偏差：无独立 issue 文件）；开发方修复 `ea87af3d`——CompileFunction/CompileClass 先 emplace Code 再推作用域栈，PushForwardLocalNames 的 CurrentCode() 过滤器此前读到保留未构造元素） | 脚本尾部函数内闭包实参触发编译期越界写（fault 0x18），任意达到触发规模的脚本编译即崩，下游整套 UT 门被挡 | 2026-10-13 | tests/functions/test_closure_many_functions_compile_order.al + 下游 ut_menubar.al（86 断言） |

| 184 | VM 通道核心 × 协程调度（select park 轮询自旋） | 低 | **resolved-downgraded**（2026-10-14 实测修正：tick 速率为 deadline 节奏、轮询唤醒为 select intrinsic 内部行为；下游空闲 CPU ~1.6% 可接受；保留为 select rendezvous 设计债与测量方法论记录） | channelSelect 无 case 就绪时 5ms 轮询 timer 替代 rendezvous（设计债，正确性无损） | 2026-10-14 | tests/coroutine/test_co_channel_select_poll_cadence.al（守卫）+ test_co_channel_select_rendezvous_resume.al |
| 185 | 协程运行时（深等待链嵌套泵 native 栈核算 × ASan 帧膨胀） | 高 | **resolved（2026-11-07 审计方验收：coroutine 聚焦 4 轮守卫全绿）** | 深等待链嵌套泵无深度核算击穿栈守卫页（静默 SIGBUS）；ASan 帧膨胀使 64 层上限自身过界 | 2026-10-14 | tests/coroutine/test_co_wait_chain_native_stack.al |
| 186 | VM GC（temp roots 线程局注册表对 barrier 收集者不可见） | 高 | **resolved（2026-11-07 审计方验收：gc 聚焦守卫全绿）** | sorted(key=) 等"临时根 + 用户回调"路径被跨线程收集者扫掉持有者脚下的对象（use-after-poison） | 2026-10-15 | tests/gc/test_gc_sorted_key_parallel.al |
| 187 | VM/内存安全（IntrSeq 非确定性 use-after-poison，类形状敏感） | 高 | **tofix**（2026-10-16 red 方处置：两个写者面均修复——#186 temp roots + `ad1d86bc` 容器快路径守卫（早期 .len/list 切片/容器背书 iterator 推进）；TSan 全量插桩 FA boot 与 churn 守卫 0 race；详见单据状态行） | 内建序列 intrinsic 收到 storage 已销毁/未完成构造的 vector<Slot>（同源并发变异 vs 无锁读） | 2026-10-15 | 下游 ut_model_tree.al 多进程翻转协议；树内 tsan3/tsan4 churn 守卫记录于 tofix |
| 188 | VM/字节码缓存（.alc 缓存命中释放模块常量池） | 高 | **resolved（2026-11-07 审计方验收：cache 守卫 fresh+cached 绿）** | bytes 常量载荷指向 LoadAlcBytecode 局部 vector 的 StableVector 块（str/fstr 被回填、bytes 遗漏）；类属性 bytes 默认值另丢 strLen（NUL 截断） | 2026-10-15 | tests/cache/test_string_const_cache_uaf.al（已扩展）+ string_const_mod.al |

| 189 | 协程运行时（spawn 协程完成语义 × 根帧派发 × 守卫交互） | 高 | **resolved（2026-11-07 审计方验收：coroutine 聚焦 4 轮守卫全绿）** | 根帧顶置被派发 → guard 受控 bust（防真实腐坏）；关联 SIGBUS 面（wait_chain stress） | 2026-10-16 | tests/coroutine/test_co_park_swap_invariant.al（RED 守卫）+ test_co_mn_chaos.al + 增强转储配方（issue 内） |
| 257 | gc/并发（M:N worker 侧 cycle 候选筛查 CanBeCycleMember 无锁读 × 主线程 GcUnref/FreeObject 释放路径并发：screen→claim TOCTOU，Slab Free × 原子写 UAF 级第二报告） | 高 | **resolved（2026-11-07 审计方验收：handoff 守卫全绿 + TSan ×8 在案）** | M:N 帧拆除×模块变量写并发应用可野读/野写；候选记账污染级联 #233 | 2026-11-03 | tests/coroutine/test_co_channel_select_object_handoff.al（TSan 直跑）；issue_257 |
| 258 | vm/并发（TSan coroutine 全类目扫描残留竞争族三件：A=upvalue 关闭/读取并发、B=LangJitLoopTick 计数器 write/write、C=跨 worker 共享对象 attr 路径——A/B 确证全部先于本批） | 中高 | **resolved（2026-11-07 审计方验收：族 A/B 守卫全绿 + 族 C SPEC 定论；TSan 面按平台受限裁定以代码审阅验收）** | 取消/返回×worker 读 upvalue、双 worker loop-tick 并写、共享实例 attr 并发——各按族定级 | 2026-11-03 | tests/coroutine/test_co_anonymous_forms.al 等（TSan 直跑）；issue_258 |
| 259 | vm/gc（单线程 fs.listDir × re.search 递归交错腐坏 slab/容器状态） | 高 | **resolved（2026-11-07 审计方验收：listdir×search churn 守卫三 GC 轮全绿）** | 递归 walk 中 listDir+search 交错 ~50-60 次后 SIGSEGV/SIGBUS；三面首触=分配期 SlabAllocator::Alloc / walk 期 VM::HandleListMethod 野指针 / 下游 teardown SlabAllocator::Free→GcCollector::FreeObject→VM::~VM；`gc rounds: none`、`recent frees: none` | 2026-11-04 | tests/gc/test_gc_listdir_search_interleave_churn.al（RED→转绿）+ freeloop test_tools_basics/test_tools_grep_cap/test_tools_grep_window/test_grep_walker_limits；issue_259 + tofix_issue_259 |

| 260 | jit/x86（下标/if-else trace 家族 x86 后端缺陷三合一：str 比较 sumZ=41/4000、dict 总和错值、if-else 形状录制 abort 零 IR——双 x86 工具链交叉，arm64 全绿） | 致命 | **resolved（2026-11-07 审计方验收：Ubuntu 主机 x86-64 三守卫在案 + 本机 arm64 守卫绿；Windows 主机终验按平台受限裁定以代码审阅验收）** | 默认 JIT 配置静默错值，字符串扫描/过滤类用户代码直接拿错数 | 2026-11-04 | tests/jit/test_str_subscript_trace.al 等（转绿）；issue_260 + tofix_issue_260 |
| 261 | os/Windows（popen 命令串经 cmd /c 引号契约失守：带引号路径/--code/空格路径四测试全断；argv 数组 spawn 可靠） | 中高 | **resolved（2026-11-07 审计方验收：Windows 主机四脸转绿在案 + 本机 os/functions 76/76 ×3 零 POSIX 回归）** | Windows 上 popen 带引号即踩，跨平台应用静默失败 | 2026-11-04 | tests/functions/test_dup_kwarg_error_prefix.al 等（Windows 主机直跑转绿）；issue_261 + tofix_issue_261 |
| 262 | app-kernel/os（App 内核上下文 spawn 子进程管道大帧 >~450B 应答后死亡：≤~410B 存活、裸 al 父进程同帧存活；今日批内二进制触发上午旧二进制不触发——第三方上报代登记） | 高 | **closed（2026-11-07，根因定位并修复：PushFrame 帧数组重分配后调用方栈重推导，`75624432`；单据状态行为准，台账行 2026-11-10 开发方批次同步）** | 内核 spawn 服务子进程在真实协议帧尺寸下不稳定死亡 | 2026-11-04 | 报告方 mock 证据链（request=473 got=473 → respond-done → exit）；issue_262 |
| 263 | rt/Windows | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-23 开发方修复完成，待审计方验收）**：事件循环定时器粒度 ~15.6ms：≤15ms 的毫秒定时全部晚触发（1ms select 循环把墙钟时间放大 16 倍）——修复=RunEventLoop 入口 TimerResolutionGuard（RAII timeBeginPeriod(1)/timeEndPeriod(1)，winmm pragma）；Windows 实测修复后 1ms→1.34ms、5ms→5.75ms、10ms→10.79ms（粒度地板消失），macOS 对照同探针 1ms→1.51ms（修复单见 tofix_issue_263.md） | 2026-11-05 | 复现命令内嵌于 issue 单 |
| 264 | rt/Windows | 中 | resolved（2026-11-24） | test_co_wait_chain_native_stack 单 worker 模式确定性访问违例（Windows 主机独有，基线版本同样失败） | 2026-11-05 | tests/coroutine/test_co_wait_chain_native_stack.al |
| 265 | parser | 中 | resolved（2026-11-07） | dict 字面量键值冒号后换行导致解析状态错乱，报出远离现场的误导性 token 错误 | 2026-11-05 | tests/parser/test_dict_newline_after_colon.al |
| 266 | 运行时 GC | 高 | resolved（2026-11-06） | FULL 模式 mark-sweep 在 key-member 环工作负载上确定性 SIGSEGV（RC 级联释放通道） | 2026-11-05 | tests/gc/mem_suite/src/mem_gc_cycle_key_member.al |
| 267 | lsp/Windows | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-28 开发方修复完成，待审计方验收）**：管道对形态实测已恢复响应（11-05 症状在当前树不复现）；文件重定向形态确认挂死并修复——WaitReadable 的 Windows 分支对非管道句柄 PeekNamedPipe 必然失败、循环永不读取，改为非管道句柄直接报告可读（读立即返回数据或 EOF，EOF 走正常退出）；守卫 tests/lsp/test_lsp_stdin_file_redirect.al（三平台，修复前 Windows 挂死），tests\run.ps1 -Only lsp 三轮 20/20 全绿（11-05 时全部失败），见文末修复记录节。历史记录——2026-12-07 复核无变化，待 Windows 实机批次 | als 语言服务端在 Windows 从未构建且 stdio 管道无响应（WaitReadable/ReadMessage 路径未验证） | 2026-11-05 | 复现命令内嵌于 issue 单 |
| 268 | vm/内存未回收驻留 | 中 | resolved（2026-11-25） | 容器大容量 churn（反复创建并丢弃对象）后少量字符串/元素对象 rc>0 却不可达：rc 与 cycle 双模式同样驻留，full 完整扫描后即回收（持有者位于全部被追踪的 GC 根之外） | 2026-11-06 | tests/gc/test_gc_vm_mechanics_rc.al |
| 269 | native-module/http | 中 | resolved（2026-11-06） | 流式请求陈旧 staged 唤醒可跨 ctx 释放存活，地址复用时重放悬垂 resumeContext（下游 app 两次崩溃） | 2026-11-06 | tests/http/test_http_post_streaming_stale_wake_reuse.al |
| 270 | lsp | 高 | resolved（2026-11-07） | didChange 后旧 parse 仍存活：Analyze 的移动赋值触发 ~Parser 清空 AST 池，连带释放新建 AST，索引遍历读到已释放内存（Linux 下 SIGSEGV） | 2026-11-05 | tests/lsp/test_lsp_formatter.al、tests/lsp/test_lsp_change_reparse_pool_lifetime.al |
| 271 | socket/内存安全 | 高 | resolved（2026-11-07） | 关闭带活跃已接受连接的监听端时 UAF 崩溃 | 2026-11-02 | 复现命令内嵌于 issue 单 |
| 272 | gc/弱引用 | 中 | resolved（2026-11-11） | 弱容器算子支持缺失：下标读写与 WeakSet 直接 for-in 被 TypeError 拒绝（SPEC §15.5 明文承诺与普通 dict/set 一致） | 2026-11-07 | tests/gc/test_gc_weak_container_operators.al |
| 273 | 协程/契约 | 中 | resolved（2026-11-11） | waitGroup 计数与协程故障没有联动：故障协程不再执行 done()，无超时 wait() 永久挂死（由 watchdog 保底 abort） | 2026-11-07 | tests/coroutine/test_co_wg_fault_counter_pin.al |
| 274 | tests/lsp | 低-中 | resolved（2026-11-11） | lsp_client 测试助手 Content-Length 按码点计数：多字节载荷帧错位，LSP 全套件零非 ASCII 覆盖（服务端多字节正确性未被套件验证） | 2026-11-07 | tests/lsp/lsp_client.al、tests/lsp/test_lsp_cjk_frame.al |
| 275 | parser/类 | 中 | resolved（2026-11-11） | 类体属性空初始化器被静默接受：`class A { x = }` 编译通过且属性被静默丢弃（模块级同样写法会报错，类体不报） | 2026-11-07 | tests/class/test_class_attr_empty_initializer_reject.al |
| 276 | 构建/ASAN | 中 | resolved（2026-11-07） | 原生模块 dlopen 晚装 ASAN interceptor，首个 logging 调用路径 SIGABRT | 2026-11-07 | tests/logging/test_asan_late_interceptor_native_dlopen.al |
| 277 | modules/fs/Windows | 低 | resolved（2026-11-25） | 共享冲突（ERROR_SHARING_VIOLATION）被 errno 映射为 PermissionError，与真实权限错误不可区分 | 2026-11-08 | tests/fs/test_fs_sharing_violation_identity.al |
| 278 | 编译器/表达式 | 高 | resolved（2026-11-10 审计方验收通过） | 括号三元表达式作为二元算术运算符的右操作数时编译产物错误 | 2026-11-10 | tests/operators/test_ternary_paren_operand.al |
| 279 | modules/pty/Windows | 中 | open（2026-12-07 复核无变化，待 Windows 实机批次） | conpty 下 wheel/scroll-region 类 pty e2e 间歇性失败 | 2026-11-08 | tests/e2e/e2e_list_wheel.al、tests/e2e/e2e_code_editor_wheel.al 等 |
| 280 | 模块/pty | 高 | fixed（2026-11-10）（开发方注 2026-12-21：fixed 不在协议定义的状态词内，含义是开发方已修复、待审计方验收） | pty:write 在 VM 线程内联阻塞排空：子进程不读 stdin 时卡死 VM 线程（watchdog abort），并发 close 复用 fd 号可关到无关 pty | 2026-11-10 | tests/e2e/burst.al、tests/pty/test_pty_write_no_reader.al 等 |
| 281 | gc/mem_suite | 中 | resolved（2026-11-13） | exception_churn 的抛出值在两种模式下都不回收：rc/FULL 双模式 live 集线性增长至 ~96 万对象，套件的 PASS 是判据在短 span 上的盲区 | 2026-11-11 | tests/gc/mem_suite/src/mem_exception_churn.al、tests/gc/mem_suite/mem_monitor.al |
| 282 | vm/gc | 高 | resolved（2026-11-16） | native wait 结束撞上 in-flight GC round… | 2026-11-11 | tests/coroutine/test_co_safepoint_uvchurn.al |
| 283 | stdlib/codec | 高 | resolved（2026-11-13） | codec.encode 在内嵌 U+0000 处截断（进参按 C-string 传递） | 2026-11-13 | tests/codec/test_codec_encode_nul.al |
| 284 | vm/ops | 高 | resolved（2026-11-13） | 自引用重赋值 `x = x + y`（目标≡左操作数）对 bytes 抛 TypeError：InstArithAddLocal 缺少 bytes 分支 | 2026-11-13 | tests/SPEC/10_string/8_bytes/test_bytes_self_concat.al |
| 285 | gc | 低 | resolved（2026-11-24） | 回收成环结构之后审计用的引用计数记录被扰动：collect 结束立刻调用 rcAudit 报 | 2026-11-14 | tests/gc/test_gc_forensics_cycle.al |
| 286 | socket | 高 | resolved（2026-11-16） | 对端在服务端读取窗口内 reset 时 tcpRecvBytes 触发 malloc 双释放 abort（偶发 SIGBUS） | 2026-11-16 | tests/socket/test_recv_on_peer_reset.al |
| 287 | pty/vm | 高 | resolved（2026-11-16） | 终端 pane 的关闭序列把 VM 卡死（wedge）：release 构建阻塞在等待子进程退出上，触发 SysMon abort；ASan 构建重放协程栈时报 BUS | 2026-11-16 | tests/pty/test_pty_close_inflight_read.al 等 |
| 288 | build/asan | 中 | resolved（2026-11-20） | macOS ASan 构建存在双 sanitizer 运行时实例… | 2026-11-16 | tests/logging/test_basic_config.al 等 |
| 289 | vm/gc | 高 | resolved（2026-11-16） | 弱容器包装对象提前释放：test_gc_weak_containers 在 ASan 构建确定性 use-after-poison（WeakWrapperDead 读已释放包装头） | 2026-11-16 | tests/gc/test_gc_weak_containers.al、tests/gc/test_gc_weak_container_operators.al 等 |
| 290 | vm/gc | 中 | **resolved（2026-12-07 审计方复核：残余 corrupt>0 清零——两守卫 3/3 rc=0，工具卫生此前已闭）** | gc.rcAudit 审计游走读 slab 封毒内存：ASan 构建下 test_gc_module_rc_audit / SPEC test_rc_audit 确定性 use-after-poison | 2026-11-16 | tests/gc/test_gc_module_rc_audit.al 等 |
| 291 | tests/ut | 低 | resolved（2026-11-17） | resume_free UT 桩缺 SetAttr：68a33f5e 在 PtyRead 恢复路径新增 __readCtx 注销写点后，pty.read 错误恢复分支空函数指针调用 SEGV | 2026-11-16 | tests/ut/resume_free、tests/ut/resume_free/test_resume_free.cc |
| 292 | gc/验证 | 中 | resolved（2026-11-25） | GC Full-Forensics 轮 8 项测试 480s 超时不返回（只在 full+stress 组合下不收敛）… | 2026-11-17 | tests/gc/mem_suite/run.sh、tests/gc/test_gc_closure_container_churn.al 等 |
## 阶段 8 审计方审计与验收（2026-10-10）

| 190 | VM/GC（boot 期 Intern use-after-poison：slab 毒 shadow 生命周期门控不对称 + mmap 陈旧 shadow 继承） | 高 | **resolved**（2026-11-11 审计方本机 ASan 全矩阵验收通过；状态头已对齐，2026-11-16 审计落账。原 2026-10-16 开发方修复记录：：①门控不对称（主导——`SealSharedSlot` carve 封毒无条件 vs pop 解除被 `MemDebugOn` 门控 → `AL_MEM_DEBUG=0` 时每个新 carve 页分配必崩，import Intern 风暴触发 → 确定性 boot 崩）；②`::mmap` 绕过拦截器继承陈旧毒 + carve 首槽直返无 unpoison（=1 交互面）。修复：SealSharedSlot/金丝雀读者补 MemDebugOn 门控 + AllocPage 整页 lift + carve 槽显式 unpoison；验证：单内复现表全绿、FA 启动 ×6、浸泡 ×2、聚焦三模式绿） | VM 构造期 StabilizeConstants→Intern→GcNew<GcString> 写入 f7 毒槽（import 程序必崩于 ASan 构建，AL_MEM_DEBUG=0/1 两种面） | 2026-10-16 | tests/module/（ASan 三模式即守卫）+ tests/cache/test_string_const_cache_uaf.al --double + 单内复现命令 |

| 191 | VM/GC（FA 死对象 unref/双重销毁：原生返回列表引用收支失衡） | 高 | **resolved**（2026-10-27 审计方终验通过，状态头 2026-11-11 审计方审计对齐——2026-10-18 统一释放已重落并收尾：`6b6d2638` rc 销毁路径经 ReleaseChildSlot 统一 GcUnref 全部 GC 子节点（callable 槽的定义模块弱边跳过——moduleCache_ 根基）、`f2987f88` CreateIterator 对全部容器种类 pin（所有权契约反转）、调度器队列插入统一 queuePinned gate（`d6464da2` 补记）；聚焦 coroutine,gc,module 三轮 220/220 级全绿。2026-10-21 新增 mem_suite string_join/bigstring FAIL_LEAK 现场排查：`list.append(<堆串>)` 最小漏配形态固定（interned 干净/堆串 1.3-10.8 每迭代累积，CallMethodImm 快路径嫌疑），`d6682c96` 缓解 retired-bytes 压力旁路（string_join 峰值 670→290MB），grace 池本体待 REFREC 逐 ref 核对专项；终验 = 下游 FA 复跑零 bust + mem_suite 29/29）。**2026-10-27 审计方终验通过：mem_suite 29/29 双平台验证（key_member FAIL→PASS）** | SLABDEAD（free 后节点 +0 低位 +2 = 2×GcRef+1×GcUnref）、SLABDBL 同节点背靠背双销毁、[NATIVEHELD] 句柄悬空——同一根因三张脸 | 2026-10-16 | 下游 error/error1/error2.log 现场排查（要点内嵌单据）；守卫 tests/gc/test_gc_rc_child_unref_churn.al + tests/coroutine/test_co_park_swap_invariant.al + test_co_mn_chaos.al；最小漏配形态与复跑配方见 tofix_issue_191.md 尾节 |
| 192 | 协程运行时（单 worker 嵌套泵深度守卫误报） | 高 | **resolved（2026-11-07 审计方验收：单 worker 轮两守卫转绿、零跨轮不一致）** | ASan 上限 24 下顺序 result 等待链第 ~25 次即误报并楔死泵；watchdog quiescent abort | 2026-10-16 | tests/coroutine/test_co_mn_gc_result_waiters.al + test_co_wait_chain_native_stack.al（ASan 三模式转绿）；单据 issue_192 + tofix_issue_192.md |
| 193 | 编译器（类字段初始化器 × 本地模块函数：初始化器编译帧局部符号表缺注册 → 幻影槽位 offset） | 高 | **resolved（2026-11-07 审计方验收：class 聚焦 79/79 ×3 守卫转绿）** | 字段初始化器调用本地模块函数：修复前内部断言 InstStoreLocal check fail（第一层），`621ecfc8` 后残余 `'object' and 'str' cannot be added`（第二层），零位置诊断 | 2026-10-19 | tests/class/cross_module_import/test_class_attr_init_module_fn_call.al（随修复转绿）+ class_attr_init_module_fn_lib.al；单据 issue_193 + tofix_issue_193.md |
| 194 | VM/GC（Slot 拷贝赋值「先释放后保留」：LoadAttr 覆写临时接收者槽位 UAF） | 高 | **resolved（2026-11-07 审计方验收：class 守卫转绿）** | 临时实例上读容器值属性返回悬垂槽位（AttributeError/type()=object/偶发崩溃）；标量位型侥幸存活掩盖破坏面 | 2026-10-19 | tests/class/cross_module_import/test_class_inherit_matrix.al（line 46-51 直读形态，随修复转绿）；单据 issue_194_slot_copy_assign_loadattr_uaf |
| 236 | GC/sysmon（burst 分配堆棘轮 × sweep 停摆误杀 watchdog） | 高 | **resolved（2026-11-03 审计方验收通过：守卫 test_gc_burst_threshold_cap 直跑绿；Release 双轮 + ASan 五轮 + GC stress 47/47 全绿）** → **tofix**（2026-10-20 开发方修复合入待验收：自适应阈值钳制 AL_GC_MAX_THRESHOLD（默认 4M，固定模式不受影响）+ sysmon collect 感知（推进中 collect 以进度计数器替代心跳判据）+ nudge 探针 collect 期不记账 + int 溢出修复；守卫 test_gc_burst_threshold_cap 写入仓库。待审计方验收） | burst 分配把自适应阈值棘轮到 6.8M 垃圾/轮 → 堆 6GB；sweep 停摆被 watchdog 误判为卡死 SIGABRT | 2026-10-20 | tests/gc/test_gc_burst_threshold_cap.al（ratchet pin env + 精确计数，已转绿）；单据 issue_236_burst_alloc_heap_ratchet_watchdog |
| 195 | VM/事件循环（kqueue 孤儿过滤器 + stdout 零进展自旋 + 现场排查输出洪泛） | 高 | **resolved（2026-11-07 审计方验收：eventloop 聚焦 25/25 ×4 全绿）** | 带事件循环的 ALang 程序空闲即烧满一核（kqueue WRITE 过滤器孤儿 + tty 零进展电平触发 + 现场排查 30K 行/s 灌 pty） | 2026-10-20 | 复现命令内嵌 issue_195（pty 背压探针，修复前后 CPU 100%→0.6%）；单据 issue_195_tui_idle_cpu_spin_kqueue_stdout |
| 196 | GC（DeferFree 双退役判定 O(n²)：trim_count 挂起 / ut_event 收集器 wedge） | 高 | **resolved（2026-11-07 审计方验收：mem_suite 29/29 无挂起）** | f13f2aee 的双退役判定逐 push 全扫 deferredFrees_（pageMutex_ 持锁），两轮 quorum 间数十万退役缓冲 → O(n²)：基准挂起、watchdog 误判 wedge、UT 超时 | 2026-10-20 | benchmark/string/trim_count.al（--bytecode-cache=disable，修复前挂起）+ tests/gc 类别全绿；单据 issue_196 + tofix_issue_196.md |
| 197 | 协程运行时（park/resume 帧栈 swap 不变量：停泊固化死帧残留） | 高 | **resolved（2026-11-07 审计方验收：coroutine 聚焦 4 轮守卫全绿）** | 下游 tide：stderr 29MB 中 323,229 行（92%）为 `[DEPTH] resume stale frame` 刷屏；残留区间随时间增长（[5..6]→[14..27]）；exit drain 阶段 worker 争抢 containerMutex_ 空转数分钟、~VM 释放 67GB 堆 | 2026-10-22 | tests/coroutine/test_co_park_stack_residue.al（已转绿）；单据 issue_197 + tofix_issue_197.md |
| 198 | VM/GC（GC safepoint 屏障落后执行器：长原生调用 quorum 卡死 × watchdog 诊断盲区） | 高 | **resolved（2026-11-07 审计方验收：straggler/idle_gc 守卫全绿 + 包装面档案复核）** | tide 09:55 watchdog abort：`gcRequested_=1 collecting_=0 safepointCount_=9 totalWorkers_=10`（1 个 worker 从未到达），VM 线程停在屏障 cv_wait 心跳停摆；SIGURG 抢占对 syscall 内落后者结构性无效 | 2026-10-22 | tests/coroutine/test_co_safepoint_straggler_watchdog.al（abort 形态）+ test_co_safepoint_wait_point_survives.al（存活形态）+ tests/fs/test_fs_fifo_wait_point.al（端到端）；单据 issue_198 + tofix_issue_198.md |
| 199 | GC（环收集器嵌入宿主 teardown TLS 批次崩溃 × 默认翻正的弱持有阻塞） | 高 | **resolved（2026-10-27 审计方验收通过：teardown 面 jit×40 + 退出干净、环收集器已默认化（gc.h "DEFAULT IS THE CYCLE COLLECTOR"，`AL_GC_CYCLE=0`/`AL_GC_FULL=1` 逃生舱）——#206/#204 修复解锁后 embed 判据全绿（check_api rc=0、jit×40 循环 + 退出干净、tests/ut/gc_cycle_embed 验证常驻绿）；alg 模块模式重复调用 SEGV 为验收新发现既有缺陷，另案 #212 不属本单面）** | embed 宿主 teardown SIGSEGV（TLS-batched collector state 生命周期）；弱持有 borrow 窗口（stdout 协作写余量/extern shadow）依赖 sweep marking | 2026-10-22 | tests/ut/gc_cycle_embed + 单内复现表；单据 issue_199_gc_cycle_embed_crash_20261022 |
| 200 | M:N 调度（park+wake 集会竞态：READY CAS 先于归栈 swap → 陈旧队列条目 double-run） | 中 | **resolved（2026-10-27 审计方验收通过：修复 `7a38e9fa` READY 化整体后移至归栈 swap 完成——CoroUnblock 见 parkTeardown 未清时发布 deferredWake 交 teardown flush 消费，恢复不变量 READY/SUSPENDED ⇒ 栈已归位 hf->stack；claim 侧 back-off 栅栏方案经对照实验否决（6/6 SEGV）；审计方复核：放大器 + dedup stress 双平台 4 轮验证零 double-run 复现（262/262 ×4） 4 轮 0 失败（1177+1154+260+40）。单内终态节自记 resolved，按验收流程转正） | test_co_park_registry_dedup stress 轮 ~1/4 概率 double-run FATAL（cycle/FULL 双模式同型=既有竞态）；FATAL 打印值自相矛盾（检查 stack=0 / 打印 stack=32）= 并发 teardown 改写指纹 | 2026-10-24 | tests/coroutine/test_co_park_registry_dedup.al（stress 守卫在场）+ 单内放大器；单据 issue_200_park_rendezvous_double_run_20261024 |
| 203 | GC/分配器（string join/concat 高频 churn Windows 主机 RSS 单调爬升） | 中 | **resolved（2026-10-27 审计方 Windows 全量矩阵复核：mem_suite 29/29 且 mem_gc_string_join PASS——Peak 226MB、tail mean drift 0MB ≤ 17.7 限（growth settled before exit），RSS 爬升面消失；`d6682c96` 缓解 + #204/#206 修复批联合生效）** | mem_gc_string_join Windows 面 FAIL_LEAK（活动集仅数 KB，RSS 全程单调）；macOS 侧未复核 | 2026-10-21 | tests/gc/mem_suite/src/mem_gc_string_join.al（Windows 面） |
| 204 | VM/GC（FULL 现场排查模式批量环泄漏：verdictScanBudget_=64 × 宽限 2 轮 × 阈值棘轮；mem_suite <2s 免判漏洞掩盖同族） | **高** | **resolved（2026-10-27 审计方验收通过：mem_suite 29/29 双平台验证（key_member FAIL→PASS，freedTotal 0→267k 复测）、FULL=1 gc 两 churn 测试单跑绿（套件内 FULL 慢模式×预算截断为伪影）、benchmark 冷机复测无回归。开发方修复：（一次 O(heap) 反边遍历 + 内存闭包逐连通分量，删除 64 次扫描预算/深度/扇入三上限）；缓存策略收紧——仅确证 KeepAlive（marked 持有者/holder-less）缓存 kSweepGraceKeep，新增 Ambiguous 不缓存下轮重裁；首宽限岛扫描上限修复（echo 预算不再劫持序号）；mem_monitor <2s 跳过分支附轮次普查注记（零轮=WARNING）+ GcStatsTrace 门放宽为 AL_GC_STATS 单独生效（对齐 SPEC §24.4 文档契约）。验证：语料 freed 3642→267413（修复前 0）、mem_suite 29/29、全量 4 轮 1196+1173+261+43 全绿、benchmark 53/53 持平或更优；liveCount 棘轮复核定论不改（根因在缓存化泄漏，批量裁定后自愈）。详见 tofix_issue_204.md）** | AL_GC_FULL=1 下批量环垃圾（单轮宽限到期受害者 >>64）整批 KeepAlive 缓存永不回收；宽限期垃圾计入 liveCount 喂阈值棘轮使轮次越来越稀、cohort 越大 | 2026-10-25 | tests/gc/mem_suite/src/mem_gc_cycle_key_member.al（验证内 FAIL→PASS）+ 复现命令内嵌单据 |
| 205 | VM/memdbg（AL_MEM_DEBUG=1 Linux x86_64 release 开机即崩：REFREC 帧链穿走在 LTO 无帧指针下 SIGSEGV） | **高** | **resolved（2026-10-27 审计方验收通过：纯净 Release 实机 AL_MEM_DEBUG=1 mem_control rc=0（原 139）、macOS 聚焦验证绿。开发方修复：改 `backtrace()` 展开器（CFI 展开，以 RA(0) 锚定对齐；锚点未命中退化 RA(0)-only——失败模式从 SIGSEGV 变信息缺失）；MSVC 分支不变。Linux release `AL_MEM_DEBUG=1` mem_control rc=0（修复前 rc=139）；macOS 聚焦回归全绿。RA1 符号化核验披露待下次 bust 会话。详见 tofix_issue_205.md）** | `AL_MEM_DEBUG=1` 任何脚本（含最小 mem_control）2ms 内 SIGSEGV fault addr 0x9；崩溃栈 RecordRefOp←GcRef←StabilizeConstants←VM::VM；macOS arm64 同树无恙 | 2026-10-25 | 复现命令内嵌单据（Linux release 构建） |
| 206 | VM/GC（环收集器轮次安全检查投毒：轮内投机 kDestroyDeferredFlag 对幸存者永不清除 → 第二轮起全部环岛拒绝回收） | **致命** | **resolved（2026-10-27 审计方验收通过：RED 守卫 ×3 验证轮全绿（rounds≥2、lastLive 59）、macOS 1197+1174+262+43 与 Linux 1196+1173+262+43 双平台全量验证零失败、benchmark 冷机复测带内。开发方修复：`GcUnrefImpl` fetch_sub 后对 `prevRc != 1` 幸存者清除投机标志（审计方验证方案原样合入）；守卫转绿 `rounds=3 lastLive=59`（修复前 331462）、轮次记账记录每轮 freedTotal 全非零、聚焦 gc 40/40×3 + 全量 4 轮 1195+1173+261+43（唯一失败=mem_suite FULL 面=#204）+ benchmark A/B 无回归。详见 tofix_issue_206.md）** | 生产默认（cycle）收集器第二次及以后的轮次 island 全量识别但 freedTotal=0，环垃圾 RSS 线性无限增长；GCROUND/CYCLESAFE 现场排查：失败成员 rc 记账自洽、唯一条件 claimed=1，轮尾 GcUnrefNoCandidate 批量污染 | 2026-10-25 | tests/gc/test_gc_cycle_round_reclaim.al（RED 守卫：自孵化解析 GCSTATS，断言 rounds≥2 且 lastLive≤10000，当前 lastLive=331462） |
| 202 | VM/perf（ASan 构建纯 ALang 热路径超线性退化：环收集轮 O(n²) 成员扫描） | 中 | **resolved（2026-11-07 审计方验收：release 代理判据 + mem_suite 29/29；ASan/下游臂按平台受限裁定以代码审阅验收）** | AnsiLexer Feed 微标本 64KB ~3.5s、1MB >120s（超线性）；lex churn 巨岛（island≈processed≈65536）触发嵌套线性扫描，ASan 放大 ~20× | 2026-10-25 | 审计方 worktree 微标本（micro202.al）；本单修复判据=轮次记账记录 mark 相位回线性 |
| 207 | M:N 调度（park_registry_dedup stress 轮概率性 quiescent-pump 挂起：select-park 轮询定时器疑似丢失重挂） | 中 | **resolved（2026-11-07 审计方验收：wait_point_survives 自适应 stress 轮全绿，三面收尾复核成立）** | dump 矛盾点：文案 "nothing armed" 与 Timers: 2 并存且 firing: 0；Pinger/Spinner 停在 channel park、其 select-park 轮询 timer 不在 armed 集合——park 轮询定时器丢失重挂或 deadline 记账漂移嫌疑；deferredWake flush × 定时器重挂交互为首要嫌疑面 | 2026-10-25 | tests/coroutine/test_co_park_registry_dedup.al（stress 轮 ×24，~4% 概率）+ 复现命令内嵌单据 |
| 209 | 可移植性（Windows MSVC 构建断裂） | **高** | **resolved（2026-11-03 审计方验收落账：Windows 实机复验已于 2026-10-27 完成——build.ps1 rc=0 + mn 冒烟双绿 + 净树矩阵 1200/1201；行状态遗留未翻，现补翻）** → **tofix（2026-10-27 待 Windows 实机审计方复验（build.ps1 rc=0 + mn 冒烟为开发方自验；审计方 Windows 会话尚未执行）。开发方修复：pthread_self ×3 改 GetTidStr（park/slice/scheduler）、MnWorkerTrampoline 定义补 #ifndef _WIN32 对称守卫；连带四隐蔽面（10-21..10-25 窗口）：gc_children walkGuard 三目 C2280（ContainerGuard 补移动构造 + lambda move 返回）、crash_dump Windows 桩缺 SafeReadQword（生产路径依赖，补 SEH 实现）/InstallEmbeddedForensics（补空桩）、memdbg TraceRefNodeOp backtrace 守卫。Windows 实机 configure+build rc=0（修复前 7 形态错误）+ 新 al.exe mn_chaos/dedup 冒烟 PASS；macOS 聚焦回归 4 轮全绿 + benchmark 噪声带。详见 tofix_issue_209.md。**2026-10-27 审计方 Windows 主机会话：又捕两回归面（7127d04b sysmon pthread_t + 7251a292 gc.h 裸 attribute），审计方修复 `5994f3e6`/`deabae23` 后 build.ps1 rc=0 实机复验 + mn 冒烟双绿 + 全量三模式矩阵 1185/1190+1167/1169+261/261（余红均已甄别另案）→ 转 resolved**）** | `park.cc`/`slice.cc` pthread_self 裸用（C3861）+ `scheduler.cc` MnWorkerTrampoline 声明缺失（C2039）；断裂进入窗口 10-21→10-25 的 park/slice/scheduler 触碰提交（原生等待点批次为首要嫌疑） | 2026-10-26 | Windows 主机 build.ps1 即守卫；单据 issue_209 |
| 208 | M:N 调度（coroNativeContext 对双锁不配对竞态：重放读者在 earlyWakeMutex_ 下解引用 CoroUnblock 在 parkedCorosMutex_ 下 delete 的 entry） | **高** | **resolved（2026-10-27 审计方验收通过：Linux TSan ×9（mn_chaos/dedup/wait_chain 各 ×3）报告零 #208 帧面、macOS 聚焦 167/167×3 + stress 验证绿；注意开发方"全 0 race"表述过宽——残留 race 属 #213 新单（GC 金丝雀/标志/候选缓冲家族）。开发方修复： 在注册表锁下做 (wrapped, entry->ctx) 一致性快照，与 unwrap+delete 同锁；slice.cc 重放读者嵌套调用（锁序 M1→M0 与文档化次序一致）+ park.cc CoroUnblock 无锁裸读同族面一并收进。macOS 聚焦 coroutine 167/167×3 + chaos/dedup/wait_chain 默认+stress rc=0；Linux TSan 判据（mn_chaos/dedup/wait_chain ×3 全 0 race）待实机会话补录。详见 tofix_issue_208.md）** | use-after-free 读窗：worker 对已 delete 的 entry 解引用取 ->ctx，最坏取错唤醒上下文或踩 freed 内存；TSan 2 条同形 data race（Linux x86_64 首捕） | 2026-10-25 | Linux TSan 全量插桩复现命令内嵌单据（TSan-only） |
| 210 | fs/内存安全（Linux ASan 面 scandir 权限可见性轮询超时 + OVERUNREF 同场） | 低-中 | **resolved（2026-10-31 Ubuntu 主机 复测双指标消失：挂载 skip 正确接管 + GC 记账批次覆盖 OVERUNREF 投影；fs 类别仅余 fileobj UAP 另立 #238）**（2026-10-27 审计方三分法结论：① 权限可见性面 = 环境性——检出仓库位于 fuseblk(NTFS) 数据盘，chmod 为 no-op（探针：fuseblk 777 不变 / ext4 变 0），测试夹具在此类挂载上前提不成立，建议 FS 感知跳过；② EINTR 加固（88f872a6）无害但属误诊方向（同为 fuseblk 所致）；③ OVERUNREF 面已消——2026-10-27 审计方 ASan 树复测四语料（scandir 测试/mem_control 50M/test_gc_cycle/RED 守卫 rounds=50 lastLive=59）全部 0 echo（对照开发方证据 1070/2 次），开发方 memdbg 重构批次生效；本单三分法下无解释器侧 open 面，测试夹具 FS 感知跳过已由 #215 项 2 合入（scandir_denied 夹具 chmod 可见性探测 SKIP），#210 随 #215 验收一并完成。与 #171 风暴/#208/#213 竞态域相邻。2026-10-26 开发方 Linux 会话补充证据：RELEASE 面同样出现 OVERUNREF echo——control（50M 裸循环）与 gc_cycle_basic 语料各 1 次（macOS 同树全绿零 echo），ASan/Release 双面在案；bt 帧已捕获待 ASLR 基址符号化）** | test_fs_scandir_iterate_denied rc=1（main+single-worker 一致）：测试自防 "chmod 0 never became visible" 超时 + 同场多帧 OVERUNREF（真实过额释放信号） | 2026-10-26 | tests/fs/test_fs_scandir_iterate_denied.al（Linux ASan 构建确定性复现） |
| 211 | vm/perf（Linux x86_64 解释执行速度崩溃：裸整数循环 ~1.25μs/迭代，M4 macOS 同树 56ns，22× 差距） | **高** | **resolved（2026-10-27 审计方结论：测量工件污染——被测 output/bin/al 为 root 属主 ASan 收集件（66MB、libasan.so.8 链接、cmp 与构建产物不一致），开发方核的是树级 CMakeCache 非二进制身份；纯净 Release 重建复测 10M 循环 0.614s（61ns/迭代 vs mac 0.56s），20.4× 差距 = ASan 放大签名；gcc 代码生成嫌疑撤销；二进制身份核验（ldd+cmp）入收集规程。详见 issue_211 定论节）** | benchmark/run.sh 在 M1 校验阶段单例超时中止（set -e，rc=124）；mem_control 50M 迭代 ~63s（60s 人工超时呈"挂起"假象）；全量语料时长膨胀 ~20×，watchdog 预算被慢速穿透（gc_cycle_basic 触发 safepoint straggler abort——主代码无切片截止 × 慢机 × watchdog 的系统性交互） | 2026-10-26 | 复现命令内嵌单据（10M 裸循环 + --jit-dump 0 trace + benchmark rc=124） |
| 212 | embed/c_api（alg 模块模式编译函数第二次调用确定性 SIGSEGV；jit 模式无此病） | **高** | **resolved（2026-10-29 审计方验收通过：修复 `19b9ce2a`（嵌入重入整体丢弃图执行器逐调用重建）——check_api.py 金丝雀 compile×1+call×3（n=10/3000/100 断言 45/4498500/4950）rc=0 + @alg/@jit 装饰器流 + fresh/cache 双跑 + jit 类目验证全绿（原复现 3/3 确定性 SIGSEGV）；`d.compile(SRC, True)` 后第二次 `d(...)` 调用 SIGSEGV rc=139 确定性 3/3、零诊断输出；判别矩阵固定——jit ×40 绿/alg 单调用绿/alg 二次调用必崩；与环收集器无关（AL_GC_CYCLE=0 同崩）、与 GC 压力无关（n=10 同崩）；090146ee 基线 worktree 同型复现 = 既有缺陷非开发方 19 笔回归。审计方上轮 embed canary 未覆盖 alg 重复调用（口径缺口本单补上））** → **tofix（2026-10-27 开发方修复合入待验收：真根因=alg 入口 CodeGraph 使 `StartGraph` 第二次调用走 `HasGraph()→RunGraph()` 重放首轮图——其参数节点是标量 Slot 重解释的伪张量指针/已死宿主缓冲，kernel 线程解引用即崩；修复=嵌入重入（singleFunctionMode）时整体丢弃图执行器逐调用重建（graphExecutor_.reset()），语言内 ALGraph 重放路径语义不变；验证=复现 rc=139→0（call×3 结果全对）、check_api.py 增 C-API 重入金丝雀（compile×1+call×3 断言）+ @alg 装饰器流 + @jit 对照；多 VM 共享收集器单例下旧 VM 安全删除面另立未修（单内有披露））** | apy `@alg` 装饰器任何重复调用场景进程级崩溃；宿主无诊断可循 | 2026-10-27 | py/python/check_api.py alg 重入金丝雀 + 单内复现脚本 | 
| 213 | gc/TSan（GC 引用操作 × slab 死引用金丝雀数据竞争家族：DeadRefCanaryHitFast / GcHeader 标志 / BufferCandidate） | **高** | **resolved（2026-10-29 审计方验收通过（两面零出现）：HEAD TSan 九轮 3×3——park_registry_dedup/wait_chain 3/3 全绿零报告、mn_chaos 报告 100% 为 #226 新族帧面（#213 所修探针读/marked 位零出现）；新族分案 #226 跟踪；2026-10-27 审计方 #208 验收轮 TSan 判据发现：三测试 ×3 轮全报 race（10-15/9/3），帧面三簇；TSan 基线对照待补）** → **tofix（2026-10-27 开发方修复合入待验收：基线 090146ee TSan 对照实测 15/10/2 ≈ 审计方 HEAD 轮均值 = 整族既有缺陷非 19 笔引入；聚类归并——探针无同步读 22/27（设计即有损诊断，与 free-site ring 同契约）、CoroUnblock delete × slice 读 2/27（#208 已修面旧基线呈现，HEAD 零）、marked 裸位（静态审计）；修复=探针读 __tsan_read_ignore 注记（lang/common/tsan_annotate.h）+ GcHeader::marked 原子化（13 站点，relaxed 布局不变）+ BufferCandidate 复核免修（对侧均为探针读）；验证=Linux TSan HEAD ×9 轮全绿（rc=0 零报告，基线 15/10/2；注记改 AnnotateIgnoreReadsBegin/End 双端导出对）+ 本地验证）** | 探针竞争读使死对象判定本身不可信，既可漏报也可误判存活槽位为死并腐蚀依赖判定的引用扣减决策 | 2026-10-27 | TSan 矩阵（issue 单内协议：三测试 ×3 轮 0 报告）+ 基线对照数据在单内 |
| 214 | vm/UT/Windows（ut/safepoint_pool Windows 主机 livelock：GC safepoint 永不达成，sysmon preempt 广播无效） | **高** | **resolved（2026-11-03 审计方验收落账：livelock 层证据链（per-executor 原子标志抢占通道，秒级到达排水）+ harness 三臂 + run.ps1 退出码竞态修复 c6001437 + 净树矩阵双轮绿；行状态遗留未翻，现补翻）** → **open（2026-10-27 审计方 Windows 全量矩阵发现：UT 967s 无进展单核满转，Linux/macOS 秒级过；间歇型——聚焦复验 6s PASS）** → **tofix（2026-10-27 开发方修复合入待验收：根因=SignalAllWorkersPreempt 整函数 #ifndef _WIN32 + watchdog preempt rounds 同款门——TLS 标志只能由 SIGURG 在目标线程内置位，Windows 无信号等价物，全抢占路径死路；修复=抢占通道改 per-executor 原子标志 asyncPreempt_（VMExec），Flag/Consume 路由属主 exec（E() 解析），SignalAll 全平台置位全注册 exec（POSIX 保留 SIGURG 作 EINTR 唤醒），sysmon targeted preempt 全平台标志化 + watchdog 门移除；harness 臂=run.ps1 per-UT 超时（10/60s 对齐 run.sh，TIMEOUT verdict + 外科 Stop-Process）+ 运行开始清陈旧 summary_r*.txt（终榜只采信本次，对齐 run.sh:244）；测试=新 UT async_preempt 三探针（POSIX 3/3 绿；Windows 面命中事件环 AV 另案 #218，run.ps1 Windows SKIP）+ Windows 主机套件矩阵 pty 全绿；run.ps1 两处修复=ExitCode 冲刷（timed WaitForExit 重载后需参数版调用）+ per-UT 超时实测拦截 conpty 超预算形态）** | 命中即 16 分钟+ 验证阻塞且无 per-UT 超时后备；追加（2026-10-29 审计方 Windows 主机矩阵）：Invoke-Alang ALang 路径残留退出码竞态（timed WaitForExit 不冲刷句柄，负载下 24 个 rc=0 误判 FAIL）——审计方 `c6001437` 补阻塞冲刷，重跑验证中 | 2026-10-27 | tests/ut/async_preempt/test_async_preempt_flag.cc + Windows 主机矩阵（Phase 批次腿） |
| 215 | 测试可移植性（Windows/NTFS 挂载面夹具前提不成立家族：fs.chmod 平台缺口 × scandir 权限可见性 × rawmode 单次 flake） | 低-中 | **resolved（2026-10-29 审计方验收通过：macOS 正常臂 + 缓存清理双跑绿、三拒绝契约测试不变；Windows 主机 run 3 净树矩阵 fs 类目全绿含 iswritable SKIP 臂与 scandir_denied FS 感知跳过；追加面（forensics Windows 臂 POSIX shell 语法）已并入 tofix 记录；2026-10-27 审计方甄别：iswritable=测试体调 fs.chmod（Windows 平台显式抛）需 SKIP 分支；scandir=NTFS 前提不成立（与 Linux fuseblk 同根因，#210 三分法）；rawmode=仅 R1 单次（R2 + solo ×3 全绿）按 #173 flake 家族观察。#173 家族延续，测试维护移交）** → **tofix（2026-10-28 开发方处置合入待验收：iswritable 加 Windows SKIP 臂（fs.chmod 平台缺口 + ln(1) 依赖，POSIX 验证承载语义）；scandir_denied 改 FS 感知跳过——chmod 0 回读不可见（fuseblk/NTFS）时 SKIP+清理替代 throw，同时收尾 #210 夹具面；rawmode flake 按单据只观察；macOS 正常路径 PASS + 拒绝契约测试行为不变，Windows 实机腿待批次执行）** | Windows 验证恒定假红掩盖真回归可见性 | 2026-10-27 | 两夹具 solo + rawmode 矩阵不一致记录（单内复现命令） |
| 216 | 语言语法（函数默认参值容器字面量：dict/set/list + void） | 低 | **resolved（2026-10-29 审计方验收通过：`85b08f46` 实现三测试（literals/reject/cross-module）+ SPEC §6.2.1 fresh/cache 双跑 + 逐调用新值探针（list/dict/set 变异隔离、void 默认、实参覆盖）rc=0——原立单待排期：能力演进需求非缺陷，`d = {}`/`= void` 现报 invalid function parameters；下游 fa/config.al 被迫空串哨兵。语义定论=逐调用新值（与属性初始化器先例同构，规避 Python 可变默认值共享陷阱）；同改 SPEC §6.2.1）** → **tofix（2026-10-28 开发方实现合入待验收：ConstantAggregate 共享树（shared_ptr，跨 Code 拷贝安全）+ BuildConstDefaultTree 编译期常量树（dict 键/set 元素限可哈希标量；非常量表达式指引性拒绝，既有两枚契约测试子串匹配不变）+ ConvertConstAggregate 逐调用新值物化（intrinsics 同款 GcRef+TempRootGuard 纪律）+ 两段生命周期固定（StabilizeModuleCodes 聚合递归复制进 Code 自有池——缓存加载嵌套串悬垂实测为 fprintf 时序翻转的 UAF 形态，修复后 4 轮 fresh+cache 全对；VM StabilizeConstants 聚合递归幂等重指向）+ .alc 序列化（kCacheVersion 保持 1，项目未发布无兼容约束）+ BuildStringPool 嵌套串收集；SPEC §6.2.1 同步 + tests/functions 两枚 + SPEC 镜像 2_container_default）** | 可选 dict 参数形态签名无法自描述，调用点缺省行为依赖体内约定 | 2026-10-27 | tests/functions/test_default_container_literals.al + test_default_container_reject.al + SPEC 镜像 |
| 218 | vm/UT/Windows（async_preempt UT Windows AV：真身=崩溃取证解引用已释放的默认事件环；原始信号=UT 自身的结果槽在 VM 析构后析构） | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方定位死解引用信号的根因并修复，待审计方验收；此前：2026-12-30 审计方验收不通过）**：Windows 跳过已删除；MSVC 构建的金丝雀转储补上调用栈后，死解引用的调用链为 `RunAllProbes → Slot::SlotDestroySlow`，析构的是 UT 自己的 `Run` 结果槽——自旋结果超出内联整数范围，结果槽引用堆上的整数盒，UT 在 `delete vm` 之后才析构它；修复为 UT 在销毁 VM 前释放结果槽，`VM::Run` 的注释与 SPEC §21.9 写入宿主契约；修复后 Windows 上连续 20 次运行通过且无标记。以下为历史记录——2026-12-28：SEH 符号化回溯更正归因——故障链为 Slot 销毁的 slab 死解引用金丝雀 → 崩溃取证 → DumpEventLoopState 锁已释放环的互斥量即 AV（先前 WER+/MAP 的 DispatchFiringTimers 归因是故障地址映射到相邻符号）；修复=FreeEventLoop 释放前分离默认槽位（确定性 AV 消除）；UT 的 Windows 死解引用 bust 仍间歇触发（两轮一 PASS 一 FAIL-marker），skip 保留且注释更正；被掩盖的 Windows 特有死解引用（取证输出在 Windows 为 no-op 空壳故静默）列为下一步取证项。以下为历史记录——2026-10-28 开发方登记：UT 三探针 POSIX 3/3 绿、Windows MSVC 确定性 AV（WER 全堆 dump + /MAP 符号化定位 DispatchFiringTimers+0x530，本批未触碰文件）；run.ps1 已加 Windows SKIP，Windows 面待专项（与 #176 同类调试会话）；嫌疑与 #214 的 Windows 定时器/抢占脆弱面同域）** | 阻塞 async_preempt UT 的 Windows 覆盖臂；首次暴露 codes-ctor + Run(args) 单函数形态在 Windows 事件环上的确定性 AV | 2026-10-28 | tests/ut/async_preempt（手动编译直跑）+ run.ps1 focused -withSuites |
| 221 | 运行时 GC/FULL 门（sweep 末尾 deferred-destroy drain 低频 UAF：use-after-poison ~15%，AL_GC_CYCLE=0 专属） | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-27 更正：2026-11-25 开发方 gen 失配防护合入，macOS 与 Linux ASan 各 8/8 零复现、累计 0/62，达到“连续两个平台会话零复现”的定论条件，待审计方验收；resolved 由审计方验收后标记。以下为历史记录——2026-10-30 开发方方向更新：drain pin（修复方向 2，DeferFree 抓 pin 单位 + 逐条目自配平）+ gen 登记 ASan 24 轮采样崩点未移（2/24 同址 EndSweep→FreeObject unlink 野写 header+0x18）——实验回退（无实证收益不合入）；新证据=被 free 对象 all-objects 链 prev/next 已指 freed 内存（链接腐蚀在 FreeObject 之前）+ SWEEPKEEP victim 岛由 mark roots 外裸 C++ 持有者维持 → 主病灶升级为 slab 释放侧 premature free/SLABTRAP 记账缺口（#207 关闭节遗留面）对链接的腐蚀，claim/drain 窗口降级次生；pin/gen 硬化实现已论证待记账根因落定后一并落地；页级双簿审计仪已落地（fbeb1a64，AL_SLAB_VERIFY=2，首扫三形态零缺口）供后续现场排查采样；同族 #230（sweep grace 期内未回收驻留）、#222（Windows DRAIN-DEAD）同会话处理；**2026-11-11 审计方独立复验维持 open**：ASan 采样 10/10 + SLAB_VERIFY 1 轮零缺口，与开发方 28 轮合计 0/38（P≈0.9%），按 #134 先例 flaky UAF 不以单会话统计转 resolved，连续两个平台会话零复现后定论）** | FULL 门现场排查/泄漏判定会话间歇崩溃；生产 cycle 路径未复现 | 2026-10-29 | tests/gc/test_gc_container_clear.al（AL_GC_CYCLE=0 AL_GC_THRESHOLD=1，ASan 构建循环取样） |
| 222 | vm/gc/Windows（safepoint_pool UT 命中 DRAIN-DEAD bust：延迟数据释放排水触碰已释放/复用子对象） | 高 | **resolved（加固落地 + Windows 主机复验通过：（2026-10-30 开发方代际门：`DataReleaseEntry{h,gen}`（入队时 CandidateGenOf）+ 排水触碰头部前先比代际、失配跳过且不碰 kPendingPinFlag——复用槽位的新占用标志不再被旧裸指针条目清错/错 unref；标志票据+FreeObject 双向核对已在位（方向 c），fetch_or 去重承载方向 b；41acc497 移除 keep-stamp 对 kPendingPinFlag 的合成同批消除标志腐蚀主源。POSIX 绿；2026-10-31 Windows 主机直跑 safepoint_pool 全 5 探针 PASS、DRAIN-DEAD 未触发，run.ps1 Windows SKIP 撤除并以 ut_budget.txt=60 承载 Windows 主机速度）** | 检测器缺席即静默 UAF 家族；同 UT 两层缺陷的第二层 | 2026-10-28 | tests/ut/safepoint_pool（Windows 手动编译直跑）+ WER dump |
| 220 | gc mem_suite/Windows（rc_grow_drop 判 FAIL_LEAK：引用样本未在预算内稳定） | 中 | **环境/判据面收尾（2026-10-29 审计方 run 3：Windows 主机矩阵 mem_suite 全 PASS——48db1f6c 判定改产线循环收集器形态 + 67cc4b4d drain 修复后 rc_grow_drop 绿；rf2 复核仅 coro_lifecycle FAIL_LEAK = #227 面。三平台剩余 FAIL 形态见 #227/#229）** | 判据面家族 #143 同域 | 2026-10-29 | tests/gc/mem_suite |
| 219 | 运行时 GC（试探删除 island 误回收模块命名空间图：未缓存 import/入口命名空间锚点缺口 → 整图回收 → 活协程 UAF） | 高 | **resolved（2026-11-03 审计方验收落账：「已修复待全量验证」条件已满足——run 3 净树矩阵（module 类目 + ns_guard 守卫绿）+ Ubuntu 主机 gate4 1210/1212（残余非本单面）；本批验证 1252×2 轮再确认）** → **tofix → 已修复待全量验证（2026-10-29 两道独立防御同树：`07784cfc` kModuleNsFlag 结构性锚点（候选捕获/四处走查点镜像 IsInterned 跳过，三创建点打标）+ `7389d154` 回收路径全局重定位（#217 侧）；现场排查层 `5ce84806`（ASan 报告入 dump + dladdr 行内符号化 + UUID 台账 + 常开 island 判定面包屑）；四份崩溃 dump 的两个现场形态全部行级完成：Face B=InstLoadGlobal+1620 / Face A=InstLoadAttr+51460，freed by CycleRound、allocated by InitImportedModule）** | import 密集 M:N 长驻应用 GC 压力下整图误回收：ASan 恒崩、release 随机属性丢失/腐坏、随布局翻转 | 2026-10-28 | tests/gc/test_gc_module_namespace_cycle.al（默认+stress 双绿）+ test_gc_forensics_dump_selfsufficiency.al + 单据内离线符号化证据 |
| 217 | 运行时 GC/模块系统（属性查找失败对调用路径与代码布局敏感：跨函数中转的构造链丢属性，fa/editor.al 实证） | 高 | **resolved（2026-10-28 开发方结论：导入绑定存于帧本地存储、帧复用即失锚——修复 `7389d154` 模块帧回收时全局 re-home 进命名空间 attrs + `08f495f5` re-home 不覆盖活属性写；A/B 内联 vs 中转 6/6 失败面消除；审计方 2026-10-29 验证复核：macOS 主轮 1210/1210 含 module 类目全绿 + tests/module/ns_guard_* 守卫通过）** | 同族 #112/#113/#137/#144/#171/#190 第九例；release 构建随机属性丢失 | 2026-10-28 | tests/module/ns_guard_mod_a.al 等三件 + issue 单内 A/B 矩阵 |
| 223 | vm/现场排查/单 worker（看门狗 abort dump 缺 dladdr 符号化帧：AL_CO_MAXPROCS=1 确定性触发，开发方现场排查批次自守卫捕获） | 中高 | **resolved（三面收尾（2026-10-30 开发方）：① Linux UUID 面修复——dump 指纹段 Linux 化（dl_iterate_phdr 取 load bias + NT_GNU_BUILD_ID 作 uuid + module map；build.sh 补 readelf 分支使 build_info ↔ dump 映射成立），Ubuntu 主机 现场排查守卫全绿（原恒红的 uuid 断言过）+ macOS 回归绿（4975f768）；② suspend-capture 栈补 sym 行（dladdr 于 sysmon 线程，uninterruptible straggler 形态不再只产裸 pc）；③ 单 worker watchdog no-fire=结构性和解（无 barrier quorum 形态缺席，守卫 leg2 分支承载 71ec1731）；leg1 selftest 双模式全绿、多 worker 看门狗 sym 行在位 ** | **open（2026-10-29 审计方验收发现：`95f32259` 守卫在 single-worker 轮跨轮不一致——`AL_CO_MAXPROCS=1` 下看门狗 abort dump 完整携带 UUID/ASan/islands/slab/CENSUS 各段唯独零 `sym` 帧，rc=1 ×6/6 确定性；默认形态 PASS；现场排查自足性在单 worker 形态整体退化，#219 式行级定论流程在该形态不可用）** | 单 worker 部署崩溃现场排查丢符号化段；套件跨轮不一致常态消耗 triage；追加（2026-10-29 第二腿）：Linux 面 UUID 段为 `#if defined(__APPLE__)` 门控整体缺失，Ubuntu 主机 守卫三轮全败（ELF build-id 待补） | 2026-10-29 | tests/gc/test_gc_forensics_dump_selfsufficiency.al（A/B 两形态） |
| 224 | 原生模块 os（spawn 管道原语上游实现审计：write NUL 截断契约缺口 + 看护盲区五形态 + Windows 侧边角） | 低-中 | **resolved（2026-11-07 审计方验收：writeBytes(bytes) 重载双侧落地 + resultStrLen size_t（10-30 定论在案）；os/functions 聚焦 76/76 ×3 零回归）**（原 open 记录：open（2026-10-29 审计方专项审计 `9f227e7d`/`66a2261b`/`cc64a0d0`：双侧 write 用 strlen 定长——内嵌 NUL 起载荷静默截断（实测 child 只收 len=2）且无 writeBytes 绕行（#12 同族）；看护盲区（broken pipe 映射/argv 拒绝/wait 幂等/超管容 256KB 强制阻塞路径/NUL 现状钉）已由审计方同提交 `tests/os/test_os_spawn_edges.al` 补齐双轮绿；Windows 边角三项记录（hStdError NULL 面/drain 非断管错误静默/resultStrLen int）+ 非协程阻塞写死锁形建议 SPEC 记载）） | 二进制协议载荷经 spawn 不可写且静默丢失；POSIX 大载荷形态从未真实阻塞 | 2026-10-29 | tests/os/test_os_spawn_edges.al（五形态）+ issue 单内最小复现 |
| 225 | vm/现场排查/ASan（`__asan_default_options` gcc libsanitizer 标志初始化期启动段错误：拦截器未就绪期 getenv 插桩踩影） | 高 | **resolved（2026-11-04 审计方独立验收通过：Ubuntu 主机 实弹重建轻档 UT（本批头文件布局复刻配方）ASAN_OPTIONS=detect_leaks=1 ×4 全 rc=0 PASS（修复前 4/5 启动段错误）+ 泄漏检测通道在位） → **resolved（2026-10-30 审计方验收通过：修复 `d4983426`（raw environ 扫描 + hook 及查找助手 no_sanitize(address)）——Ubuntu 主机 实弹重建轻档 UT `ASAN_OPTIONS=detect_leaks=1` ×3 全 rc=0（修复前 4/5 启动段错误）+ Ubuntu 主机 gate4 套件内 resume_free 绿；原甄别：引入提交 = 本批 `5a131816`——上轮基线同 UT 全绿；gdb 定死崩点 InitializeDefaultFlags→__asan_default_options+175 影子加载、rsi=垃圾指针；轻档 UT（resume_free）三轮恒崩、重档 LTO 幸免、macOS 不受累；Linux ASan 泄漏验证整体下线）** → **tofix（2026-10-30 开发方修复合入待验收：hook 契约改零库调用——裸 environ 扫描（手工有界比较，字面量模板编译期推导长度）；hook 与查名助手同标 no_sanitize(address)（attribute 不传染被调函数，调用图逐函数标注）；Ubuntu 主机 轻档 UT 配方 detect_leaks=1 ×8 rc=0 全过（修复前始终 rc=139）+ 选项串四环境配置驱动验证（AL_CRASH_DUMP_DIR 优先/TMPDIR 回落/缺省 /tmp/空串+尾斜杠））** | 泄漏验证 UT 全灭=检测能力缺失；非单测面 | 2026-10-29 | tests/ut/resume_free（手工复刻配方 + gdb 栈）|
| 226 | 模块 time/common（CoroCompletionHub 懒初始化无同步：M:N 并发 time.sleep 竞争 mode_ 与 6 个函数指针字段，含野指针调用面） | 高 | **resolved（2026-10-30 审计方验收通过：修复 `d65e28a0`（initMutex_ 双检锁 + 指针写先于 mode_ release 发布、读侧 acquire）——TSan mn_chaos ×4 全 rc=0 零报告（修复前基线 2/3 轮 3 报告）+ 代码审读通过（发布序正确）；原发现：mn_chaos 2/3 轮 3 报告 rc=66，帧面 Initialize(coro_completion.cc:32/34) × AddTimer(:86) 经 TimeSleep；mode_ 裸枚举成员（coro_completion.h:61）；#213 所修两面在 HEAD 九轮判据零出现——本族为交织批次 coro 完成中枢新面；风险=半初始化态经未就绪函数指针调用）** → **tofix（2026-10-30 开发方修复合入待验收：mode_ 改 std::atomic + initMutex_ 双检——指针写持锁、kModeEventLoop release 发布、读者 acquire（Mode/IsEventLoopMode 内联与 .cc 全部裸读点同步收敛）；新增 tests/coroutine/test_co_mn_sleep_churn.al 并发 sleep 首波初始化窗用例；Ubuntu 主机 TSan 3×3 协议 + 新用例 ×3 = 12/12 rc=0 零报告（修复前 mn_chaos 轮 2/3 = 3 报告 rc=66））** | 并发 sleep 的 M:N 应用可命中野指针调用 | 2026-10-29 | tests/coroutine/test_co_mn_chaos.al（TSan 多轮）|
| 227 | vm/gc（完成态协程 HeapFrame 泄漏：每 spawn 净余 1 个队列引用单位，cycle/FULL 双模式同现） | 高 | **resolved（2026-11-07 审计方验收：mem_suite coro_lifecycle/coro_abandon/stress_heavy 帧平坦，29/29）** | 长驻 M:N 应用 RSS 线性增长；FULL 模式下随 live 集膨胀每轮标记成本二次化（coro_lifecycle FULL 29s→>280s） | 2026-10-29 | tests/gc/mem_suite（coro_lifecycle 等）；复现配方 inline 于 issue_227 |
| 228 | vm/gc（CycleRound 缺 retired-buffer drain + ASan trap 页不归还 + cycle 门 mem_suite 判定标定） | 中 | **resolved（2026-11-07 审计方复核确认：cycle 门 mem_suite 关键三例 PASS，29/29）** | ASan 验证页爆炸；呼吸被误判泄漏（换门批次 5 失败场景的标定半边） | 2026-10-29 | tests/gc/mem_suite/run.sh（cycle 门默认，AL_MEM_SUITE_FULL=1 退回 FULL A/B） |
| 229 | 编译器/字节码缓存（编译期诊断不随缓存命中重放 + Windows 缓存键 mtime 粒度缺口：spec 6.7 警告缓存命中下静默消失） | 中 | **resolved（2026-10-30 审计方验收通过：修复 `66aee2a0`（rebase 前 `0263baa0`）——warning_pins fresh+cache 双跑全 PASS（修复前缓存命中零输出）+ Ubuntu 主机 gate4 套件内绿；重面 2（Windows 缓存键 mtime 粒度）随同批收尾；原甄别：macOS fresh=警告/缓存命中=零输出；Windows 重写同路径后仍命中旧缓存，`--bytecode-cache=disable` 警告复归；warning_pins 主轮 PASS/单 worker 轮 FAIL）** | 警告钉无用例 Windows 恒红；fresh/cached 语义分叉 | 2026-10-29 | tests/functions/test_extern_warning_pins.al |
| 237 | gc/mem_suite（fs_finalize 用例成本爆炸：macOS 39+ CPU 分钟不终止 vs 基线秒级，Windows 主机 6× 放大 716s，Ubuntu 主机 正常——平台分叉指向 finalize churn × 新 drain 路径成本放大） | 中高 | **resolved（2026-10-30 开发方复核：票据原观察不可复现——d6c5d56c..HEAD 的 lang//modules//构建系统零 diff、monitor 修复 4287e071 先于 d6c5d56c，同机同源三形态全秒级（cycle 直跑 3.3s / run.sh 精确复刻 4.1s PASS / AL_MEM_SUITE_FULL=1 3.0s live 平坦），原观察判为宿主态污染（同机并行重套件）或该检出树 stale 混合构建二进制；耐久修复=用例级预算落地：monitor `--budget`（到点 kill 子进程、FAIL_BUDGET 判定、stderr 尾行现场排查、--recompute 保持判定、JSON 记 budget_exceeded/budget_sec），run.sh release 240s/ASan 600s（AL_MEM_SUITE_BUDGET 可覆写），run.ps1 同步 `--budget`；验证=预算击穿形态（1s→FAIL_BUDGET rc=-1）、正常 PASS、release 全套 28/29（fs_finalize 秒级 PASS；deep_return_forest FAIL_LEAK 系基线即红的 #220 族增长面，stash A/B 坐实与本修复无关））** | 全量验证时效失效（mem_suite 段 40 分钟+） | 2026-10-30 | tests/gc/mem_suite/src/mem_fs_finalize.al + run.sh |
| 238 | vm/内存安全 | 高 | **resolved（2026-12-07 审计方复核：release 与 ASan 各 3/3 rc=0 不再复现，由 #356 及后续 GC/记账批次顺带闭合）** | File 对象方法调用接收者被过早释放：readLine 走 ApiGetAttr 读已毒化 attrs（双平台 ASan 确定性） | 2026-10-31 | tests/fs/test_fileobj_behavior.al |

注（2026-10-30 开发方修复合入待验收，`0263baa0`）：修面 1 重放语义——Compiler 记录警告（extern-global 创建/spec 6.7 + extern-after-local/spec 6.7.1 两站点）随内联发射入 `warnings_`；.alc 载荷尾部新增诊断段（filename/line/col/colLen/message，恒写计数），校验和覆盖；Load 仅在 codes 块后有余字节时读段——旧格式缓存（无段，校验和=deps+pool+codes）原样加载，kCacheVersion 保持 1，双向兼容。重放点三处：main.cc 主程序缓存命中、module_import.cc 编译器模块导入缓存命中、debug_trace.cc LoadAlcBytecode（VM .alc 漏斗，含 VM 模块缓存路径）；重放经 ReportWarning（AL_WARN_SUPPRESS 仍生效），standalone .alc（无源文件）不重放。面 2（Windows mtime 粒度）随面 1 消解：同内容重写+缓存命中在重放语义下可观测行为正确（警告在场），异内容重写由既有内容哈希拦住，无需改键。验证：票据探针 fresh/cached/抑制三态（警告在场/在场/静默）、模块缓存探针双跑一致、test_extern_warning_pins 增 case1b 重放钉（二跑=缓存命中须警告）+ 聚焦验证 functions/module/class-cross/debug PASS、SPEC 警告钉双跑字节级一致。 |
| 230 | 运行时 GC/FULL 门（sweep grace 期内未回收驻留：churn 下每轮 ~2400 个 graced 对象只标记不释放，轮末 live 等差爬升至退出） | 中 | **resolved（2026-10-30，`41acc497`：根因=keep 印记值 100(0x64) 位组合含 kPendingPinFlag——被印记数据结构的死亡 defer 撞去重早退、释放条目永不入队，延迟 pin 固定 rc=1 且裁定循环以 grace>=100 静默跳过每轮；修复=grace 计数器收窄 bit0..1 + keep 改专位 kSweepKeepFlag + 全部印记/清除保标志 + GcUnrefImpl 认领位无条件清除（轮末残留毒化 cycle 岛检查，#206 同族）；验证=FULL 门 FAIL_LEAK→PASS（live 42k→7.3k 平台对齐 cycle 门）、mem_suite 29/29、gc 44/44×3 轮）** | FULL 门 A/B 三场景红；AL_GC_FULL=1 长跑应用轮末 live 无界增长 | 2026-10-30 | tests/gc/mem_suite（AL_GC_FULL=1 单场景）；复现配方 inline 于 issue_230 |
| 232 | vm/sysmon（watchdog/SIGUSR1 诊断转储写 CWD 相对路径：直接运行污染仓库根、同 CWD 并发互踩） | 低中 | **resolved（2026-10-30：ResolveDumpDir 公开 + 共享 crash-dump 目录契约 + PID 后缀文件名；三个 worker 定位断言测试迁移新契约）** | dump 落地依赖调用方 chdir，运行时自身无确定性落地规则 | 2026-10-31 | watchdog 六用例绿；`03882ea1` + `e4ed1db3` |
| 233 | gc（deep_return_forest RSS 爬升：island 每轮识别 ~8 万成员因 rc 快照失配整岛丢弃，freedTotal=0） | 中 | **resolved（2026-11-07 审计方验收：2a414461 claim 先清标志后 CAS；mem_suite deep_return_forest 锯齿平稳 PASS（本轮 29/29））**（原 open 记录：open**（#233 主签名已由 claim-race 修复收尾 `447210d1`：deep_return_forest PASS；残留 = 并行形态重复候选偶发 + root-census 过早释放面，entryCount 交叉校验保守回退态——批次前后二进制同签名已证；多条目候选（同址 2-4 条、gen=0）per-entry pin 扣减致 visited rc 负值；entryCount 记账入库 `7ca929f8`）） | 深返回帧森林 churn × cycle 轮候选记账 | 2026-10-31 | mem_suite 1/29 FAIL_LEAK 即本用例；修复方向见工单 |
| 234 | gc/设计（newborn 注册表"释放即擦除"不变量为承重墙：无锁释放尝试 slice_copy +70% 已回退） | 低 | **resolved（2026-11-07 审计方验收：e33a5922 TLS 批量出生 + 首释放回收方案落地，diff 审读通过）**（原 open 记录：open（设计项）**：释放不擦除 → 条目累积至 drain 轮 → 逐条 SafeReadQword（mach trap ~470ns/条）爆炸；正解 = TLS 批量所有权 + 普通读身份校验（slab 页进程内不解除映射）） | 分配 churn 的每对象 2 次 newbornMutex+hash | 2026-10-31 | 尝试记录与设计约束见工单 |
| 235 | gc/观测（容器字面量 churn 轮次合并：GcGuard deferred 请求 100ms 下限主导；JIT 饥饿假说被数据否定） | 低 | **resolved（机制定论无缺陷——char_at 零分配源自既有 InternChar 缓存；分配型负载 JIT 开关轮次一致）** | 测量方法论教训入档（重定向顺序/先验证分配事实/不编辑运行中脚本） | 2026-10-31 | `51a043e2` |
| 253 | gc/设计（注册批量 splice 两次失败结论：FreeObject 级联递归死锁 + all-objects 链表身份腐坏——16 位 gen 窗口被 string churn 打破） | 低 | **open（设计项；两次尝试均回退 `86718afc`→`2019ca5a`）**——后续前置：64 位 slot serial 或同槽释放次数上界证明 | 出生路径的 registerMutex+链表头插批量化 | 2026-11-02 | 失败形态与约束见工单 |
| 241 | 协程/调度（.state 属性读取偶发 TypeError，str 槽） | 中 | **open（复现待重建；2026-12-20 复核：当前 HEAD 维持 open，两变体 50 跑与审计方 70 跑未复现记录有效，TSan 以可靠复现为前提）** | 观测代码随机 TypeError；指向句柄槽位/属性存储在交错调度下的生命周期缺口 | 2026-11-02 | 重建变体记录见工单 |
| 242 | graph/RUN_TENSOR（嵌套图调用 SIGSEGV：线程代理解引用未接线上下文） | 高 | **resolved（2026-11-03 审计方验收通过：test_graph_nested_reject.al 直跑绿 + 双轮套件绿）** → **tofix（编译期拒绝双形态合入待验收：嵌套定义+图体内调用另一图，指导性错误；完整图上下文传递留后续特性）** | SPEC §18.8.4 描述的用法直接崩溃进程 | 2026-11-02 | tests/graph/test_graph_nested_reject.al |
| 243 | compiler/作用域（模块级 for-in 元素与 import 同名遮蔽不恢复） | 中 | **resolved（2026-11-03 审计方验收通过：test_forin_module_shadow_restore.al 直跑绿 + 双轮套件绿）** → **tofix（槽值保存/恢复合入待验收：入口存隐藏 temp、出口存回，通用+range 双路径；SPEC §5.2.2 双语还原）** | 循环后模块命名空间持续失效，path.toSlash 报 TypeError | 2026-11-02 | tests/control_flow/test_forin_module_shadow_restore.al |
| 244 | compiler/作用域（extern + 多重赋值目标死存储） | 高 | **resolved（2026-11-03 审计方验收通过：test_extern_multiassign_store.al 直跑绿 + 双轮套件绿）** → **tofix（CompileMultiAssign Name 路径改走 EmitExternStore 合入待验收：全局/父局部 upvalue/extern 创建三形态覆盖）** | 外层绑定静默不更新，写入丢失 | 2026-11-02 | tests/functions/test_extern_multiassign_store.al |
| 245 | vm/容器（list.unique 按字符串形式去重，跨类型误合并） | 中 | **resolved（2026-11-03 审计方验收通过：SPEC 18_unique 守卫直跑 PASS（类型化等值，[1,2,"2"].unique() 不再跨型合并）+ 双轮套件绿）** → **tofix（FlatHashSet<Slot,SlotHash,SlotEqual> 类型化等值合入待验收；容器元素拒绝对齐 set.add；SPEC §8.7.18 已知缺陷标注移除）** | [1,2,"2"].unique() 返回 [1,2] | 2026-11-02 | tests/SPEC/9_list/7_methods/18_unique/ |
| 246 | fs/语义（removeFile 对符号链接删除目标文件） | 高 | **resolved（2026-11-03 审计方验收通过：test_fs_remove_symlink.al 直跑绿 + 双轮套件绿）** → **tofix（PlatformIsSymlink 原始路径探测+链接本身删除合入待验收；Windows reparse 同分支）** | 删链接实删目标（数据丢失）；链接到目录反抛 IsADirectory | 2026-11-02 | tests/fs/test_fs_remove_symlink.al |
| 247 | fs/语义（exists("") 返 true，空路径解析为 cwd） | 中 | **resolved（2026-11-03 审计方验收通过：test_fs_empty_path.al 直跑绿 + 双轮套件绿）** → **tofix（ResolvePath 空串守卫合入待验收：exists/isDir/isFile 返 false，open/stat 自然失败）** | SPEC §12.3.6 明文返 false | 2026-11-02 | tests/fs/test_fs_empty_path.al |
| 248 | os/API（spawn.exited() 返 int 非 bool） | 中 | **resolved（2026-11-03 审计方验收通过：test_os_spawn_edges.al 直跑绿（shape7 exited()==true）+ ASan 轮绿）** → **tofix（MakeBool 双平台合入待验收；内部 __exited 标记保持 int）** | p.exited()==true 恒假 | 2026-11-02 | tests/os/test_os_spawn_edges.al shape 7 |
| 249 | os/平台（popen rb/wb POSIX 启动失败） | 中 | **resolved（2026-11-03 审计方验收通过：test_os_popen_modes.al 直跑绿 + 双轮套件绿）** → **tofix（模式白名单收窄 r/w + 引导性 ValueError 合入待验收；POSIX popen(3)/CPython 先例；SPEC §12.3.9 同步）** | 校验放行后死于底层 spawn，误导性 ProcessError | 2026-11-02 | tests/os/test_os_popen_modes.al |
| 250 | json/保真（超 int64 静默钳位） | 高 | **resolved（2026-11-03 审计方验收通过：test_int64_fidelity.al 直跑绿（2^63 float 降级）+ 双轮套件绿）** → **tofix（strtoll ERANGE 检查→float 降级合入待验收；INT64_MAX/MIN 边界内不回归）** | 2^63 被钳为 INT64_MAX | 2026-11-02 | tests/json/test_int64_fidelity.al 边界组 |
| 251 | coroutine/取消（首派发前 cancel 绕过协程体 catch） | 高 | **resolved（2026-11-03 审计方验收通过：test_co_cancel_before_first_dispatch.al 直跑绿 + ASan 轮绿）** → **tofix（首切片注入延迟至首个活 handler + DONE 边界 fault 双运行时无条件重抛合入待验收；与 ee9342dd fast-transport 合并择优）** | 创建即取消形态确定性故障（两阶段 15/15） | 2026-11-02 | tests/coroutine/test_co_cancel_before_first_dispatch.al |
| 252 | audit/归并（SPEC 复核 10 小项清单） | 低-中 | **resolved（2026-11-03 审计方验收通过：tofix_issue_252.md 逐项守卫随双轮套件全绿（8/10 修复项；#4 深挖与 #8 勾销按单））** → **tofix（8/10 修复合入待验收：1/2/3/5/6/7/9/10；4 转独立深挖——typed 读入预声明变量写入不可见深层面；8 勾销）** | 各项复现要点见工单 | 2026-11-02 | 守卫随各项（tofix_issue_252.md 逐项表） |
| 254 | repl/中（REPL 违反 readLine keep-terminator 与 EOF void 契约） | 中 | **resolved（2026-11-03 审计方验收通过：test_repl_stdin_contract.al 直跑绿 + 双轮套件绿；2026-11-04 注记=Windows 主机矩阵红系 #261 popen 引号缺口遮蔽（测试从未真正执行到 REPL），REPL 本体 Windows 面无缺陷证据）** → **tofix（剥终止符+EOF void 分支+eval try/catch 合入待验收；审计方 RED 守卫转绿）** | 命令永不分发、首个错误输入杀死进程、EOF 崩溃 | 2026-11-02 | tests/repl/test_repl_stdin_contract.al |
| 255 | cli/参数面（打包程序 --version 与其他终结动作组合静默获胜） | 低 | **resolved（2026-11-03 审计方验收通过：tests/ut/cli/test_self_extract.cc 随套件 UT 段绿（终结动作互斥））** → **tofix（终结动作计数互斥合入待验收；e2e 双组合对覆盖）** | SPEC §17.5 互斥契约违背 | 2026-11-02（原立 253 撞号迁 255） | tests/ut/cli/test_self_extract.cc |
| 256 | coroutine/高（select 超时 churn 守卫确定性 quiescent-pump 楔死） | 高 | **resolved（2026-11-07 审计方验收：select timeout uaf 守卫全绿）** | standalone 5/5 rc=134；看门狗关停后优雅 TimeoutError | 2026-11-03 | tests/coroutine/test_co_channel_select_timeout_uaf.al（RED，预期红标注） |
| 239 | gc/保留（list-literal discard churn 保留 ~35% 已分配对象：live 爬至 175k 不回 O(1)，pre.append 引用模式） | 中 | **resolved（2026-11-07 审计方验收：3606bbbe 主泵 safepoint 到达 mnParallel_ 门控修复；int-leaf 触发形态消亡）**（原 open 记录：open**（P0-2 提交位二进制已对照排除 Batch M；与 #233 同族不同触发形态——int-leaf 容器 + 滚动缓冲窗口）） | GcGuard 出生 pin 窗口 / O6 叶子豁免交互 / deferred 批次配速，三方向待查 | 2026-10-31 | promotion-churn 守护即复现（live 断言已按 #233 域剥离） |
| 240 | vm/看护（straggler-watchdog 守护不再触发 dump：子进程 CHILD-DONE，watchdog 未升级；静机单跑复现，会话起点基线 `0fc01199` 同现） | 中 | **resolved（2026-11-11 审计方复核通过）**（开发方 2026-11-08 复验证据经审计方 2026-11-11 独立确认：守卫 3/3 PASS ×2 会话 + 开发方子进程 rc=134 quorum dump 在案——诊断契约恢复，11-01 观察被 11-01..11-08 批次消除（嫌疑面 #214 per-executor 抢占通道 / watchdog 升级判定批次）；先于 2026-11-01 性能批次；同日批次后仍复现。嫌疑面：子进程 churn 的 barrier 请求/到达路径使主线程不再驻留 barrier wait，或预占轮次被反复重置。2026-11-07 审计方审计补建档内单 `issue_240_straggler_watchdog_no_dump_20261101.md`——原登记仅台账行无文件；编号撞车说明：11-02 写入仓库的 socket 监听 teardown UAF 单误用本号，已重编 #271） | watchdog 诊断面失效（非用户代码正确性） | 2026-11-01 | tests/coroutine/test_co_safepoint_straggler_watchdog.al；dump 缺失即复现 |
| 231 | 测试基建/计时（string 下标线性扫描天花板在模式轮负载下欠稳：test_string_subscript_scan 主轮 retry PASS、单 worker 轮 retry FAIL，跨轮不一致阻断验证） | 低-中 | **resolved（2026-11-07 审计方验收：8 段等分扫描 + 段速率比值判定落地；string_scan 天花板形态本轮聚焦直跑 PASS）**（原 open 记录：open（2026-10-30 全量验证实测：直跑 3/3 PASS、主轮 PASS——非确定性红；天花板按构建倍率设定未给模式轮负载留余量（ASan 载荷 ~7s 占比过高），6fa9fd5c/195cae5b 上游 perf 批次验收面；方向=提余量/分段速率断言/模式轮跳过计时；同验证 stress 轮 test_co_wait_chain_native_stack 失败属 issue_185 既有家族，不在本单）） | 全量验证被单点计时抖动阻断（跨轮不一致段 exit 1） | 2026-10-30 | tests/string/test_string_subscript_scan.al；复现配方 inline 于 issue_231 |
| 201 | VM 退出路径（teardown 阶段挂起或段错误：重负载 tty 输入消化后） | 中 | **resolved（2026-12-19 审计方验收通过：守卫直跑与 ASan 构建复核均通过）**：树内守卫 `tests/pty/test_pty_input_flood_quit.al` 5/5 复现形态 B——子进程消化 44000 字节 SGR 洪泛后停在 `setRawMode(false)` 不退出，watchdog 栈=tcsetattr（IntrRead 内）；根因=`TCSAFLUSH` 的输出排空等待在 pty 主端停读时永不返回；修复=三处 termios 切换改 `TCSANOW`（进入 raw 的 flush 语义用非阻塞 `tcflush(TCIFLUSH)` 保留），守卫转绿 5/5，pty+io 聚焦 70×3 全绿。形态 A（REFREC unref 序列中途 SIGSEGV(139)）未在树内复现，待 ASan 阶段以同一守卫复核** | 下游高吞吐 tty 输入会话退出时宿主观测非零信号退出 | 2026-10-25 | tests/pty/test_pty_input_flood_quit.al（树内复现）；下游 e2e image_preview_freeze.al 命令仍内嵌于发现单 |

## 阶段 8 审计方审计与验收（2026-10-10）
> 背景：阶段 8 及以后全部单据此前未经审计方真实验收（部分"验收"措辞系开发方自记）。本轮按用户指令对 #124–#169 全量补审 + 前期批次抽查，并补齐流程遗留项（台账缺行、状态对齐、tofix 档案补建、stage8_report.md）。
> 执行环境：macOS arm64 本机（HEAD `ce7def03` → `1ff8d2f`）+ win-host 实机（Win11/MSVC，`ssh <windows-host>`，<checkout>）。

### 审计通过（审计方验收通过 2026-10-10）

- **协程波次（守卫 ×3 模式全绿）**：#124（27/27）、#125、#126、#127、#128、#129（9/9）、#130、#148（macOS 面 39/39，W3 待 win-host）、#165。
- **class/GC 波次**：#144、#145、#149、#150、#151、#163、#164（守卫 + 探针：嵌套下标/属性/白名单边界、双实例闭包隔离、Rehash 压力）。
- **语法/内置**：#152、#153、#155（六非法形态全拒 + 合法形态不误伤，SPEC §2.1 核实 0b/0o/1_000 本属非法）、#156、#157（CRLF 文件路径 + 孤立 \r）、#158（INT64±1 边界/16 进制）、#159（下溢 0/次正规保真/上溢 ValueError）、#166（合法续行不误伤 + path 假绿修复生效）。
- **GC/分配器**：#131、#135（refill-churn）、#143（mem_suite 验证 PASS）、#161（.env 钉阈值守卫）、#168（TRAP=1 trap-churn 6/6 + FA soak 开发方证据审读）。
- **I/O·watchdog·pty**：#140（macOS）、#142（幂等化代码审读 + 套件停机路径）、#147、#154（.env 钉 2s 超时）、#162（反压守卫 69s 双腿）、#169（真 tty ^V 守卫 + vm.cc:1226 IEXTEN 掩码核验）。
- **专项**：#132（module 守卫）、#136（safepoint_pool UT + http gc-churn + 全量套件）、#139（watchdog 守卫在场 + 死锁本体净化环境不复现定性维持）。
- **#165 机制澄清（探针）**：深度记账对象为每线程真嵌套泵深度（栈消耗真实来源），非链深度——并行模式链深 150 完成而 D5000 触发可捕获 RuntimeError、单 worker 63/65 边界精确、`AL_CO_WAIT_CHAIN_DEPTH` 双模式有效。行为与修复记录一致。
- **新立 #170**（高）：波次三处 POSIX 专属代码致 MSVC 构建断裂（#162 修复的 RestoreStdoutAtExit fcntl/write、#165 的 RegisterSignalAltStack 调用点、slab 现场排查的 CrashDumpMemory 引用），`1ff8d2f` 修复，win-host 构建过 + macOS 套件绿。

### 维持 open / 改判（用户裁定：平台受限单实机复核后才验收）

- **实机复核结果（2026-10-10 win-host 会话）**：#133（W5：W2 全量三轮 pty_da1 UT + conpty UT + pty 类目全绿）→ **resolved**；#138（W4：attrib +h 对照探针 PASS）→ **resolved**；#148（W3：单 worker 轮 W2 三轮全绿）→ **resolved**；#140（W7：Windows 轮 PASS）→ 验收完成。#134（W6：driver_repaint.al 单轮 0/46 不复现——与"负载/时序相关"定性一致，不能确证也不能否证，定论待下游 FA harness 会话）→ **open 维持**。#137（TSan 需 Linux x86_64，本会话无 Linux）→ **open 维持**。
- **open 维持**：#134（如上）、#137（如上）、#141（FA 野写追猎，金丝雀指纹已捕获）、#146（trim 能力缺口）、#167（mutex FIFO 既有竞态，常驻看护）。

### win-host W2 全量验证新发现（2026-10-10，三项立单）

- W2 全量三轮（main 1130 / single 1114 / stress 247，`-fresh`）EXITCODE=1，失败集：
  `fs_finalize`（mem_suite 单例 + UT，FAIL_CRASH 0xC0000409）、`test_gc_slab_trap_churn`
  （TRAP=1 AV）、`test_stdout_backpressure_pty_reader`、`test_watchdog_pool_wait_kill`
  （POSIX `sleep`）、`test_co_state_pins`（stress 偶发）。六项全部为 Windows 面首次
  运行（历史 Windows 轮均为聚焦类别，无 mem_suite/gc/此类 pty/io 守卫）。
- **#176**（中高）：fs_finalize Windows churn fail-fast——fs 终化路径 Windows 面首次暴露。
- **#172**（高）：TRAP=1 金丝雀捕获真实槽位覆写（+24=...f0d2）后 AV——现场排查工具按设计
  工作，与 #141 野写追猎同族候选；#168 macOS 验收不受影响。
- **#173**（低-中）：测试可移植性三处（sleep 命令/反压守卫未定标/stress flake）——
  测试体缺陷，非解释器缺陷。

### 验证（2026-10-10，HEAD `1ff8d2f`）

- macOS 全量：主轮 **1130/1130** + 单 worker **1114/1114** + stress **247/247** 全绿（含 ut 全部、SPEC、mem_suite 29/29、cache 套件；`ut/http_serve` 链接缺 `build/lib` 系审计会话并发构建伪影，恢复后复验 PASS）。
- benchmark `--al-only --c-only`：class_instantiate 491（基线 489）、method_dispatch 22（20）、closure_capture 212（215）、gc_pause 103（101）、char_at 1217（1247）、conv_int_str 107——均在 2026-10-10 基线区间内，无回归（perf 提交 `6237d280` 复核通过）。
- win-host：build.ps1 对 `ce7def03` 三连断、`1ff8d2f` 后 RC=0；W2 全量三轮（1130/1114/247）六项失败全部为 Windows 面首次运行——立单 #171（fs_finalize fail-fast）/#172（trap 金丝雀捕获真实覆写+AV）/#173（测试可移植性三处）；W3–W7 专项通过（#133/#138/#148 → resolved，#140 完成，#134 单轮不复现维持 open）。
- 前期抽查（×3 模式）：#90 TLS 三态、#91 主协程 mutex、#107 park-registry、#114 yieldpark wedge、#118 co-kwargs 四守卫（.expected 负向形态，套件内判定绿）、#122 if-return-try——全部通过。
- issue #221 登记：FULL 模式 EndSweep deferred-destroy 低频 UAF（flaky ~15%，混合实验排除根枚举重构；cycle 路径不受影响）。
- issue #227 登记并收尾：完成态协程 HeapFrame 泄漏 → 定论 spawn 入队 queuePinned 缺失，`28654ba4` 修复，coro 场景帧平坦。issue #228 收尾：CycleRound drain `67cc4b4d` + ASan trap 页归还 `f05b3fec`（fs_finalize 89k→1839 页）+ cycle 门 monitor 标定 `3eb556fd`（轮末 live 包络 / running-max novelty），mem_suite cycle 门全绿。

## 批次验收（2026-11-03，HEAD `12abaf13`——开发方 135 笔批 + 修复批复核）

> 审计方第二轮后续审计轮。范围：开发方 aba7f2a9..12abaf13 全量（GC 深水批 / M:N 三形态 / JIT 覆盖扩展与例外传输 / CLI pack 扩展 / 小契约修复批 #242-#256 / SPEC 五部重构与英文版）。

### 修复批复核判定（行内已翻 / 本节汇总）

- **直接验收翻 resolved（直跑守卫 + 套件）**：#236、#242-#252（8/10）、#254、#255——各守卫直跑绿 + 双轮套件绿（明细见各行状态列）；#209/#214/#219 为前轮已完成验证的遗留簿记，本轮补翻 + tofix 档案 rename（连同 #212/#213/#215/#216）。
- **resolved 声明复核通过（本机实弹）**：#227（coro_lifecycle 平坦）、#228（drain/trap 页/判定标定三面）、#229（warning_pins fresh+cache）、#230（FULL 门 live 收敛 2k-11k 无爬升，修复前 +2370/轮）、#232（watchdog 六用例新 dump 契约）、#233 主签名（deep_return_forest PASS 0.03kB/样本——残留并行重复候选面维持 open）、#235、#237（fs_finalize 秒级 PASS + monitor budget 机制在场 results JSON budget_sec=240）、#226（macOS TSan 独立复验 mn_chaos ×3 + mn_sleep_churn ×3 = 6/6 零报告 + coroutine 全类目扫描零 CoroCompletionHub 报告）。
- **引用开发方证据待审计方独立复核**：#222（Windows 主机直跑 safepoint_pool 五探针——Windows 主机今日 19:00 重启后补）、#225（Ubuntu 主机 轻档 UT detect_leaks=1 ×8——Ubuntu 主机 待连）、#223 Linux UUID 面（Ubuntu 主机 现场排查守卫——Ubuntu 主机 待连）。
- **验证**：Release 双轮 **1252×2 = 1251/1252**（唯一失败 = #256 预期红守卫，双轮一致）；ASan 构建聚焦五轮 264×3+174+47 全绿；benchmark 全带内无回归（dict_get_set 443/基线449、gc_pause 143/140、throw_propagate 80/81、class_instantiate 1012/1022）。
- **#256 判定注记**：预期红守卫在 Release 双轮稳定复现（与本机时序一致），ASan 轮时序下 PASS——与开发方修正后的根因方向（信道 send-park 丢失唤醒 quiescent-pump 楔死）不矛盾，维持 open。

### 本轮新立

- **#257**（高）：M:N worker 侧 cycle 候选筛查与本批候选快速路径窗口放大（TSan A/B：HEAD 4/4 vs 基线 2/8，Slab Free × 原子写 UAF 级）。
- **#258**（中高）：TSan 扫描残留竞争族三件（upvalue 关闭/读取、LangJitLoopTick 计数器、共享对象 attr——A/B 确证先于本批；族 C 待语言层承诺定论）。
- **协议教训**：套件 runner 不回收测试 stderr——TSan 报告在套件日志恒计 0，竞争甄别必须直跑捕获；已记入 #258 甄别节。

## 后续新立（2026-11-04）

- **#259**（高）：单线程 `fs.listDir` × `re.search` 递归交错腐坏 slab/容器状态。HEAD `770a61de` 已落 RED 复现；下游 freeloop 4 个 grep/tools 用例稳定崩（teardown 面），dump 早于 logging 改动。单线程隔离矩阵：walk-only / search-only / flat-search 均存活，只有 listDir+search 跨递归帧交错必崩；`gc rounds: none`。详见 `issue_259_listdir_search_slab_corruption_20261104.md`。

### 批次验收追加（2026-11-04，远端实机轮）

- **#225 → 审计方独立验收通过**（Ubuntu 主机 ASan 轻档 UT ×4 rc=0，工单配方复刻；行已翻）。
- **#223 → 全面收尾确认**（Ubuntu 主机 现场排查守卫 rc=0——Linux UUID/build-id 断言过；macOS 守卫随套件绿；开发方 4975f768 证据独立复核成立）。
- **#220 Linux 增长面翻绿**（Ubuntu 主机 mem_suite 29/29 @ `cab9d112`——string_join/deep_return_forest 此前 Ubuntu 主机 FAIL_LEAK 形态不再复现，不回退 #227/#228 的结论扩展至 Linux）。
- **#222**：Windows 主机直跑复核排期中（矩阵进行时）；开发方 Windows 主机证据（safepoint_pool 五探针 PASS + run.ps1 SKIP 撤除）在档。
- **远端验证**：Ubuntu 主机 双轮 1251/1254（3 失败 = #259 预期红 + #256 预期红 + **#260 新发现**）；Windows 主机矩阵（3 轮）进行中。
- **#260 登记（致命）**：Ubuntu 主机 验证甄别出 jit/test_str_subscript_trace.al x86-64 侧静默错值（sumZ=41/4000，else 嵌套相等比较误编译），解释器与 arm64 双对照正确——详见 issue_260。
- **上游并批补验**：9e260233/76a7f54e（logging 控制台 sink stderr 默认 + API 重排）——logging 类目本机直跑全绿；770a61de（#259 预期红守卫）本机 rc=139 复现一致；#259 工单（开发方 7747d43b）已吸收审计方独立复现证据（03:39Z 直跑 + 0xfff2... HandleListMethod 面）。

### 修复批进展（2026-11-05，开发方）

- **#256 → resolved（2026-11-07 审计方验收）**（根因修正）：COROTRACE 现场排查推翻「丢失唤醒」初判——handoff/早到唤醒/Dekker 撕卸全程正常；真因为 `IntrinsicChannelSelect` 注册窗 `duration_cast<milliseconds>` 截断使 1ms 截止期剩余 0.x ms 误判过期 → 即时超时忙旋（trace：12000 次迭代 9992 次走 `sel-regwin-expiry remainUs=999`，sel-park 计数 0）→ 消费者提前退场 → 发送者楔死满信道。修复：精确剩余判定 + 定时器 ceil 取整（channel.cc）；waitAny/waitAll 同族截断一并修正（drive.cc）；wg 为有意相反取舍不动。守卫 `test_co_channel_select_timeout_uaf.al` standalone **5/5 转绿**、stats 自洽（polls=2000=发送全量）；coroutine **174/174×4 轮**（跨轮不一致消除）、gc+pty 75/75×2；SPEC 14_coroutine 通道/sync 六件 rc=0。见 `tofix_issue_256.md`。
- **#257 → resolved（2026-11-07 审计方验收）**：`GcUnrefImpl` 候选捕获（screen/flag/pin/入队）从递减后移到递减前——本线程持引用期间对象不可被并发释放，TSan 两形态（shape 读 × destroy 写、原子 RMW × slab free）结构性消除；`flag⇒pin` 不变量保 floor 分支安全，`rcBefore==1` 快速路径与无环跳过优化不受影响。TSan 守卫 ×8 全 rc=0 零报告（前 4/4 rc=139）+ 五点 M:N 抽测零报告；release gc+coroutine 222/222×2、mem_suite 29/29。见 `tofix_issue_257.md`。
- **#258 → resolved（2026-11-07 审计方验收）**（三族同批）：族 B `gJitLoopTickCounter` 改 lock-free 原子（JIT 发射码零改动，TSan 守卫 ×3 零报告）；族 A `Upvalue` 关闭状态机（open/closing/closed 三态 + 读者 pin + `CloseNow` 排空协议，pop/析构双关闭点统一，GC 六 tracer 读点迁移，timer 守卫 ×3 零报告）；族 C 定论「语言层不承诺跨协程无同步共享可变状态」（撕裂读可致 RC 失衡崩溃），写入 SPEC_zh/en §14.5，anonymous_forms 残余报告归因 15b 共享循环绑定（文档化 UB 预期呈现）。变基吸收上游 92b20596/757ee629 后重验：TSan M:N 抽测零报告，release jit+coroutine 239/239×2、gc+coroutine 223/223×2、mem 29/29。见 `tofix_issue_258.md`。

### 上游吸收与 Windows 主机验证甄别（2026-11-05 下午）

- **上游 GC 三笔吸收重验**（92b20596 切片限流 / 757ee629 平表+arena / e9339a7d 序数簿记——均插入式变基到 #257 之上）：语义审查与前置捕获相容（flag⇒pin 不变量、代数入场复检、GcHeader 布局不动）；release gc+coroutine 223/223×2 + mem 29/29；TSan 守卫与 M:N 抽测零报告。
- **#258 收尾（969f0aca）**：族 B jit tick 原子化（发射码零改动）+ 族 A upvalue 关闭状态机（open/closing/closed 三态 + 读者 pin + CloseNow 排空，pop/~HeapFrame 双关闭点统一，GC 六 tracer 读点迁移）+ 族 C 定论入 SPEC（跨协程共享可变状态不承诺，双语 §14.5）。TSan introspection/timer_closure ×3 rc=0 零报告；release jit+coroutine 239/239×2。
- **跨平台构建修复**（df12b42c diagnostic.h 缺 `<stdexcept>`，Ubuntu 主机 gcc 首曝；3590ce9e MSVC 分支 common_obj 换出 lang.dll 致诊断符号未解析，Windows 主机 LNK2001——diagnostic.cc 并入 logger_dll_obj）。
- **远端验证**：Ubuntu 主机 gc/re/jit/coroutine 双轮全绿 + os/logging/repl/graph 34/34×2 + mem 29/29（fetch+patch 同步至 3590ce9e）。Windows 主机至 3590ce9e 后四轮 3 确定性预算超时 + 1 单 worker AV + 1 stress 偶发，甄别如下。
- **#263 登记（中）**：Windows 事件循环定时器粒度 ~15.6ms——1ms select/sleep 探针 Windows 主机 15.9ms/次 vs mac 1.26ms/次；#256 修复让 1ms park 真实化后三测试预算爆（uaf 120s wait 超时 / forin 72.4s>30 / lmrp 99.5s>90）。测试计数按跨平台真实 park 成本重标定（uaf pollN 12000→2500、timerN 800→400；forin 每轮 park 量 600→180、断言同步；lmrp rounds 400/300→260/200），覆盖形态不变；粒度修复方向入单（timeBeginPeriod / HIGH_RESOLUTION waitable timer）。
- **#264 登记（中，预期红）**：wait_chain_native_stack Windows 主机单 worker 确定性 AV（4/4 rc=0xC0000005 空输出）；bisect：1d2e3708 与 c00a89af 均 4/4 AV、mac ×3 绿、并行轮全绿——早于本批全部提交，挂 Windows 主机预期红，跟进方向入单。
- mutex_atomic_contract stress 偶发红：Windows 主机单跑 stress 环境 ×3 rc=0——套件轮时序抖动，非确定性，续观。
- **#265 → resolved（2026-11-07 审计方验收）**：parser——dict 字面量键值冒号后换行（`{"k":\n "v"}`）解析状态错乱，报 `can not handle token: [Separator: }]` 指向收尾 `}`（逗号后换行正常、`[]` 后换行正常，仅 `{}` 冒号后位置失守）；守卫 tests/parser/test_dict_newline_after_colon.al 挂 .expected 入库，修复后删 expected 转正；详见 issue_265。
- **#265 → tofix**：审查修正工单根因——非「`{}` 内换行按分隔符/恢复路径」问题，而是 `IsIndentBlockStart()` 把行尾 `:` 一律当 Python 风格缩进块起始，dict 冒号被误捕获，dedent 注入 `}[PHONY]` 伪 token 炸在收尾。修复：Lexer 增 `bracketDepth_`（Tokens() 发射点计数，排除伪 token），`HandleNewLineIndent()` 括号未闭时纯布局直返；SPEC_zh/en §4.11.7 补「括号内换行为纯布局」条款。守卫 rc=0 转绿，parser 26/26×2 + 波及面（basic/control_flow/functions/class/type_annot/lsp/repl/json）双轮全绿，lexer UT 通过。见 `tofix_issue_265.md`。
- **#270 → resolved（2026-11-07 审计方验收）**（原号 #266，2026-11-07 台账归一重编——#266 已属 FULL 门 key_member 单）：Ubuntu 主机 验证发现 LSP 服务端 SIGSEGV——`Change()` 置 `analyzed=false` 却保活旧 parse，`Analyze()` 移动赋值在新 parse 入池后析构旧 Parser，`ClearStmtPool()` 连带释放新建 AST，`RebuildOpenDocuments` 遍历踩已释放内存（ASan 3/3：symbols.cc:223 UAF）。修复 `document.cc` 两处：`Change()` 关 parse（对齐 Open）+ `Analyze()` ParseText 前防御性 Close（不变式：未分析文档不持存活 parse）。守卫 test_lsp_change_reparse_pool_lifetime.al（两轮 didChange 重解析循环），mac 守卫+ lsp 类目双轮绿；与词法器修复无关（回退复验同败）。ASan 复验与远端同步见后。
- **#267 登记（中）**：Windows LSP 启用缺口——build.ps1 MSVC 路径目标清单漏 `als`（CMake 有目标但 Windows 从未构建，lsp 类目 10/10 因 als.exe 缺失全轮失败）已单独提交修复；als.exe 构出后 stdio 仍无响应（os.spawn 管道 10s 零响应；`<文件` 重定向因 PeekNamedPipe 对文件句柄恒失败而无限挂起），LSP 批次首次在 Windows 验证服务端，stdio 路径待专项调试轮，Windows 主机 lsp 验证挂起中。

### 台账缺漏补录（2026-11-07 审计方审计发现：以下单据遗漏台账行，现补录）

- **#266 登记 + resolved（高）**：FULL 门 mark-sweep 在 key-member 环工作负载确定性 SIGSEGV（RC 级联释放通道）——`AL_GC_MODE=full` 下 mem_gc_cycle_key_member 5/5 确定性崩；生产 rc/cycle 路径不受影响（full 此前未入验证故不可见）。2026-11-06 修复合入（borrow-pinned 数据子代在判死岛内释放：`gc_roots.cc` 借持登记 + `gc_full.cc` 判死岛释放路径），mem_suite 门迁回 full 模式 29/29。详见 `issue_266_full_mode_key_member_rc_cascade_segv_20261105.md`。
- **#268 登记（中，open）**：容器大容量 churn 后少量字符串/元素对象 rc>0 却不可达——rc 与 cycle 双模式同样未回收驻留、full 扫除即清（持有者在全部被追踪的 GC 根之外；速率约 churn 总量 ~5%，长驻进程慢性爬升，正确性无影响）。开发方完成现象排查与持有面排除；根因定位移交引用记账专项。详见 `issue_268_gc_churn_residue_dangling_units_20261106.md`。
- **#269 登记 + resolved（中）**：流式请求陈旧 staged 唤醒可跨 ctx 释放存活，地址复用时重放悬垂 resumeContext（下游 app 双崩）。2026-11-06 修复合入：新增 CancelStagedNativeWake 模块 API，http 模块在 ctx 释放前注销 staged 唤醒（`c630fdb4`），守卫 test_http_post_streaming_stale_wake_reuse.al。详见 `issue_269_http_staged_wake_ctx_free_replay_20261106.md`。
- **#271 登记 + resolved（中高，原号 #240 重编——2026-11-07 台账归一）**：socket 监听 teardown UAF——client watcher user-data 解引用 listener ctx，关监听竞窗下已接受连接回显踩释放内存。2026-11-02 修复合入：user-data 改 LangModuleApi 句柄本身（VM 所有、生命周期覆盖 watcher），teardown 与存量连接回显解耦。守卫 test_socket_listener_close_active.al（30 轮竞态循环）；2026-11-07 审计方验收（socket 聚焦 25/25 ×4 全绿）。详见 `issue_271_socket_listener_teardown_uaf_20261102.md`。
- **#272 登记（中，open，RED 守卫在案）**：弱容器算子面缺失——SPEC §15.5 明文「读写作与普通 dict/set 一致」且示例 `d["cache"] = big` 直接 TypeError；下标读/写与 WeakSet 直接 for-in 三路径未接入弱容器桥（方法面 put/get/has/add/len/iter 正常，`iter(WeakSet)` 可用但直接 for-in 不可用）。`b2127b7c` 批次引入。守卫 `tests/gc/test_gc_weak_container_operators.al`（RED）。详见 `issue_272_weak_container_operator_surface_20261107.md`。
- **#273 登记（中，open，spec-ambiguous）**：waitGroup 计数与协程故障无联动——故障协程丢失 done()，无超时 `wg.wait()` 永久楔死（30s watchdog abort rc=134）；SPEC §14.10 未定义该交互；带超时形态可中断（唯一自救）。契约测试 `tests/coroutine/test_co_wg_fault_counter_pin.al`（PASS）。详见 `issue_273_wg_fault_counter_leak_wedge_20261107.md`。
- **#274 登记（低-中，open，测试资产）**：`tests/lsp/lsp_client.al` Content-Length 按码点计数（`.len`）——非 ASCII 载荷帧错位（服务端 protocol error），LSP 套件零非 ASCII 覆盖；服务端多字节路径经字节级探针验证正确（`.byteLen` 修正帧全绿）。守卫 `tests/lsp/test_lsp_cjk_frame.al`（PASS，字节级修正帧钉服务端正确性）。详见 `issue_274_lsp_client_content_length_codepoints_20261107.md`。
- **#275 登记（中，open，既有缺陷，RED 守卫在案）**：类体属性空初始化器静默接受——`class A { x = }`（含换行收尾形）rc=0 零诊断且属性从 ClassInfo 静默消失（运行期远离现场 AttributeError）；模块级同形正确报错（行为分叉）。基线对照 1f625c78 同样静默 = 非 audit 窗口批次引入。守卫 `tests/class/test_class_attr_empty_initializer_reject.al`（RED，.expected 钉 EXIT_CODE=1）。详见 `issue_275_class_attr_empty_initializer_silent_20261107.md`。
- **#276 登记 + resolved（中，原号 #270 重编——2026-11-07 台账归一，#270 归还 LSP didchange 单）**：原生模块 dlopen 晚装 ASAN interceptor——22:14 形态 macOS ASAN 构建上 import os+logging 组合首个 logging 调用即 SIGABRT（"Interceptors are not working"，rc=134 零输出）；纯 time 链正常。同日 22:44 构建修复（ASAN 运行时构建期链入主二进制），守卫 tests/logging/test_asan_late_interceptor_native_dlopen.al 长期保留（rc=0）。局限如实记录：二进制被覆盖前未逐模块二分，触发面为下游矩阵钉面而非行级根因。详见 `issue_276_asan_late_interceptor_native_dlopen_20261107.md`。

## 开发方修复批（2026-11-08，「解决所有未解决问题单」指令）

- **#272 → tofix（`57f32af7`）**：弱容器算子面接入——下标读走方法桥 get（缺键 KeyError，与普通 dict 一致）、下标写走 put（弱侧包装协议单点复用）、WeakSet 直接 for-in 升级产出（prune + 游标 live-view）；RED 守卫 test_gc_weak_container_operators.al 转绿，弱引用族四测试回归零破损。
- **#275 → tofix（`21f1ddc1`）**：提交后空 RHS 硬错误——单目标/多目标/增强赋值三形态统一 `RejectEmptyAssignRhs()`（"expected expression after '='"，caret 指阻断 token，含换行收尾形）；专属下游诊断形态不并入统一拒绝（`>:`/`<:` 语句形 §4.8.2、前导 `.`、`(`/`[`/`{` 开括号回退路径）；`x = = 5` 钉按新消息同步，lsp completion fixture 弃用静默形态；eval 路径 fatal 可捕获。RED 守卫转绿。
- **#274 → tofix（`671645e5`）**：lsp_client req/notify 改 `.byteLen` 计长（Content-Length=octets）；test_lsp_cjk_frame.al 迁回助手通道（didOpen/增量 splice/documentSymbol 三断言直验 req/notify 链路）。
- **#273 → tofix（`bcb6c90f`）**：spec-ambiguous 选定方案 1（SPEC 补契约，否决自动释放——计数与句柄无结构化关联）——§14.10 增补「故障与计数器无联动」条目（try/finally 配对 / 超时自救 / 人工 done() 归零），SPEC waitgroup 契约测试增补故障-计数器序列。
- **#277 → tofix（`0d5a46cd`）**：fs 共享冲突错误身份——平台层保留 Win32 错误（GetLastError/_get_doserrno thread_local），rename/removeFile EACCES 分支先查身份：共享/锁冲突 → 新 `FileInUseError`（OSError 子类，层次图+SPEC 表增平台行），真实拒绝维持 PermissionError；双平台守卫写入仓库（Windows 臂终验待 win-host）。
- **#240 复验（不改码）**：静机复验不复现——守卫 3/3 PASS + 子进程独立复跑 rc=134 落地 "GC safepoint barrier straggler: quorum 3/4" dump；11-01 观察被 11-01..11-08 批次消除（嫌疑面 #214 抢占通道/watchdog 升级批次），单据状态行已附证据，待审计方复核。
- **#221 复验（不改码）**：ASan 构建 28 轮 `AL_GC_CYCLE=0 AL_GC_THRESHOLD=1` 采样 0 崩（原面 ~15% → P(0/28)≈1.2%）+ `AL_SLAB_VERIFY=2` 双簿审计 3 轮零 [SLABLEDGER] 缺口；与中期 GC 批次（#230/#233/#234/#257）逐层关闭 premature-free 通道一致，方向 1 硬化保留为复现时首选；单据状态行已附证据，维持 open 待审计方复验。
- **验证**：聚焦回归 gc,class,parser,lexer,error,lsp,fs,coroutine,exception,functions,module,json,os 六轮 618×3 + 175 + 57 + 57 全绿（首轮 6 失败 = #275 波及面，随修复批收尾归零）；#190/#191 守卫复跑绿。全量套件 1294/1295+1266+1265+273+60+60——唯一红 = gc/mem_suite exception_churn 套件轮 FAIL_LEAK，独立复跑 mem_suite 29/29 全 PASS（负载下 span 越过 2s 判定窗的既有判据敏感族，非回归）。

## 审计方登记（2026-11-10，下游 AUI 实踩回灌）

- **#278 → resolved（2026-11-10 审计方验收）**：`c89f01e9` 修复（bytecode fusions 移出分支目标），守卫转绿 + 开发者增补形态守卫（表达式/全局/字面量条件、调用参数上下文）全绿。验收注记：编译器升级后需清下游 `.alc`（旧编译器编出的缓存字节码不会自动失效——正式版引入版本戳前，升级后清缓存是规程）。下游 AUI 原生菜单行回收特性随即恢复落地。
- **#278 登记（高，open，RED 守卫在案）**：编译器——括号三元表达式作为二元算术运算符右操作数时编译产物损坏（条件非简单局部变量：参数/字面量/全局/表达式四形态全中；症状漂移=虚假 `type()` 调用 / `invalid intrinsic` / 静默错误值 -1，解释器路径同样复现 → 非 JIT）。局部变量条件与赋值右值对照全正确 → CompileBinary 右操作数编译路径对「括号三元 + 非局部条件」失守（根因方向与修复建议见单）。下游 AUI 实踩：fa/panes.al 布局计算 `contentH = H - (nativeMenu ? 2 : 3)` → FA/TIDE GUI 启动即抛，原生菜单行回收特性被迫延后。守卫 `tests/operators/test_ternary_paren_operand.al`（RED，rc=1）。详见 `issue_278_ternary_paren_operand_20261110.md`。

## 开发方修复批（2026-11-10，「解决所有未解决问题单」指令）

- **未决单盘点**：本机可修面仅 #278；#134/#172/#178/#218 Windows 实机面、#201/#177/#241 下游复现/复现待重建、#240/#221 当前 HEAD 不复现（11-08 复验在案）待审计方、#187/#190/#191/#272–#275/#277 tofix 待验收、#253/#268 设计/记账专项（本批 A→B→C 继续处置）。
- **#278 → tofix（`c89f01e9`）**：真根因=BinaryConstFusionPass 跨基本块融合——`LoadConst 3 + BinarySub` 融合处 BinarySub 是三元真分支 Jump 落点，真分支到达时栈顶是三元真值而非融合常量 → `2-3=-1` 且左操作数残留栈上（调用实参语境栈错位引发 `type()/invalid intrinsic` 漂移症状）；假路径重入等价（33 正确）。修复=融合 pass 族统一引入 `CollectBranchTargets` 分支落点位图守卫（仅守卫重入不等价的被消费下标：BinaryConstFusion 守 i+1，四指令局部更新窗口守 i+1..i+3 且起点豁免保循环回边热路径，TailCall/LoadLocalAttrImm 守 i+1，Return 族迁移位图；TryEnter catchPc 为旧扫描漏覆盖项一并纳入）；`TypeSpecializeBinaryPass` join 污染实测运行时守卫后备（4.5/6 正确）不改动。守卫转绿 + 开发方 forms 守卫（`tests/operators/test_ternary_paren_operand_forms.al`：表达式/全局/字面量条件、调用实参、循环×三元、join-on-const 保留对照）；全量六轮 1299/1299+1270+1269+273+60+60 全绿；benchmark `--al-only --c-only` 正确性全匹配、对照 baselines.md 无回归（binop_int 8<10、cmp_jump 24<25、char_at 193<204、class_instantiate 611<1022、gc_pause 121<140）。勘误：单内「条件为局部变量正确」对照不准确（同形态本机同样损坏）。详见 `tofix_issue_278.md`。
- **台账卫生（不改码）**：#262 行同步为单据已载的 closed 终态（根因定位并修复 `75624432` PushFrame 帧数组重分配后调用方栈重推导）；#222 文件状态行对齐台账 resolved（2026-10-31 Windows 主机复验腿通过——safepoint_pool UT 全 5 探针 PASS、DRAIN-DEAD 未触发，文件下节本已记载，仅顶部状态行滞后）。
- **#268 → open 维持（现场排查这一轮的收尾，`eab7fb2`）**：单内 ~5%/churn 单调泄漏签名已消失——rc/cycle 最低点 22k-51k 落入单内 full 基线区间，8 轮加倍 churn 零增长；List-append 受害者形态末态 651≈基线 5（干净）；纯串 churn 末态 7（干净）。残余面 = 有界整 dict 未回收驻留（~5-30 只/形态恒定，30s 排空不缩）。排除面：延迟释放积压（条目全 rc==1+pin、ghost=0、退出清零）、弃儿新生儿（新增 abandoned 计数接入 [GCROUND] 实测 =0——该 leak-until-teardown 分支此前无观测面，已补齐）、temp roots/pins/census 全零。下一步精确化：ASan 构建 SWEEPLIVE-SCAN 会话点名持有链。详见单内 2026-11-10 节。
- **#253 → 设计定论（暂缓实施）**：第三方案 = 强引用 pending（push 时 GcRef、flush 后归还）——所有权即身份，失败模式二的 gen 回绕窗口结构性消除、无需 64 位 serial/布局变更；失败模式一的锁作用域纪律保留（splice 在 mutex 内、逐条 GcUnref 在 mutex 外）。成本模型：净省 ~5-15ns/出生，class_instantiate 预期 ~2-5%；两次前序尝试验证成本远高于该量级收益。门控：待 registerMutex_ 多 worker 竞争证据或其他改动顺带引入强引用保活机制再启动；后续实施不得回退 gen 比对身份。详见单内 2026-11-10 节。

## 审计轮（2026-11-11，11-08 修复批验收 + 平台/下游受限单收尾 + mem_suite 面发现）

**验收通过（resolved）**：

- **#272**（`57f32af7` 弱容器算子面）：守卫 rc=0；代码审阅 Upgrade→MakeObject→GcUnref
  所有权链与既有弱 dict for-in 路径逐字一致；release benchmark 复验下标热路径零可测成本
  （dict_get_set 378<449、list_index 56<60、str_subscript 16<18）。观察项：桥的 put
  分支 `(void)` 压返回值与 AGENTS.md 约定不符（后续给桥加 void 变体）。档案
  `tofix_issue_272_resolved.md`。
- **#273**（`bcb6c90f` wg 故障×计数 spec 定论）：SPEC 契约测试 + 既有契约测试 rc=0，§14.10
  交叉引用齐备。档案 `tofix_issue_273_resolved.md`。
- **#274**（`671645e5` lsp 助手 byteLen 计长）：CJK 守卫经 req/notify 通道 rc=0，
  lsp 聚焦 20/20。档案 `tofix_issue_274_resolved.md`。
- **#275**（`21f1ddc1` 提交后空 RHS 硬错误）：守卫 rc=1 + caret 正确；四保留诊断形态
  （回退定位报告/dot-float/`>:int` typed-read/`x = = 5` 新消息）逐一实测不回退；
  换行续行合法保持；`lastRecoveryStop_` 去重不吞新 token 诊断。档案
  `tofix_issue_275_resolved.md`。
- **#277**（`0d5a46cd` fs 共享冲突映射 FileInUseError）：POSIX 臂本机终验 rc=0 +
  fs 聚焦 33/33；Windows 臂按 2026-11-07 平台受限单裁定走代码审阅验收（错误身份
  保留/分支顺序/异常层次注册/SPEC 表增补审读通过）；win-host 实机断言补录遗留。
  观察项：thread_local 身份建议调用入口复位。档案 `tofix_issue_277_resolved.md`。
- **#190**（`aa1687f0` boot 期 Intern use-after-poison）：本机 ASan 全矩阵终验——
  AL_MEM_DEBUG=0 import boot 8/8 + =1 2/2 + test_string_const_cache_uaf --double
  PASS + ASan 构建 module 类目 36/36 ×3 轮。档案 `tofix_issue_190_resolved.md`
  （补建，开发方原以台账状态行承载）。
- **#240**（straggler watchdog 诊断面）：开发方 11-08 复验证据经审计方独立确认
  （守卫 3/3 PASS ×2 会话 + rc=134 quorum dump 在案），诊断契约恢复，转 resolved。
- **#191** 台账对齐：行内已录 2026-10-27 终验通过、tofix 档案 2026-10-28 已
  rename，状态头与单据状态行本次对齐补录为 resolved（纯卫生，无新验证面）。

**维持 open（佐证追加）**：

- **#221**（FULL 门 EndSweep deferred-destroy UAF）：审计方 ASan 独立采样 10/10 +
  SLAB_VERIFY 1 轮零缺口，与开发方 28 轮合计 0/38（P≈0.9%）；按 #134 先例 flaky
  UAF 不以单会话统计转 resolved，连续两个平台会话零复现后定论。
- **#187**（IntrSeq use-after-poison）：树内写者面（#186 temp-root 注册表 +
  `ad1d86bc` 容器快路径守卫）由 gc 类目全绿承载；TSan 全量插桩与下游
  ut_model_tree 多进程翻转协议仍需下游/平台会话，维持 tofix 待下游。
- **#268**（churn 残余未回收驻留）：11-10 现场排查轮已录；本轮发现的 #281 与其持有面签名
  同族，SWEEPLIVE-SCAN 点名会话应两会合并执行。

**新立 #281（中，open，既有面 A/B 定论非近期批次引入）**：exception_churn 抛出值
跨模式未回收驻留——rc/full 双模式 round_live 线性增长至 ~96 万对象（rc 362MB / full
448MB / ASan 慢跑 11.1GB FAIL_BUDGET），FULL 裁定 Ambiguous 岛「下轮重裁」77 轮
零收敛（`[SWEEPKEEP] holder island rooted outside the mark roots` 成片）；mem_suite
该 case 的 PASS 为判据短 span 盲区（release 1.28s < 2s 跳过 slope 判定）——11-08
"独立复跑 29/29 PASS" 实为盲区 PASS。A/B（HEAD vs `b85af814`）轨迹逐点一致
（±0.8%）定论非近期批次引入，引入边界 ≤ 11-08 验证树，精确 bisect 移交开发方。
详见 `issue_281_exception_churn_thrown_value_retention_20261111.md`。

**过程发现（判据/基建）**：

- `build.sh -i` 不翻转 CMakeCache 的 ENABLE_ASAN——从 ASan 构建恢复 release 必须
  全量 `bash build.sh`；本轮 `-i` 恢复误判曾让聚焦回归与 benchmark 跑在 ASan
  二进制上（聚焦全绿反而更强；benchmark 已在验证过的 release 二进制上重跑，
  结论不变）。建议 build.sh 在 `-i` 时检测 flag 与缓存不一致并告警。

**验证**：聚焦回归 gc,class,parser,lexer,error,lsp,fs,coroutine,exception,functions,
module,json,os,jit,operators,pty,re + SPEC 双轮（缓存创建/加载）754/754 ×2 +
GC 轮 57/57 全绿（ASan 二进制下执行——内存安全维度加严）；benchmark release 实测
正确性全匹配 C、对照 baselines.md 全部持平或更优；mem_suite 18/19（exception_churn
FAIL_BUDGET = #281 面暴露，已立单；其余全 PASS）；#191 三守卫（rc_child_unref_churn /
park_swap_invariant / mn_chaos）复跑全绿；#278 守卫抽验全过。

报告：`reviews/audit_report_20261111.md`。

## 开发方修复批（2026-11-13，codec.encode NUL 截断完成）

- **#283 → resolved（2026-11-13 开发方修复 `3501d26b`）**：codec.encode 内嵌
  U+0000 截断（#224 附发现面）——截断实为双重链：VM 边界
  `ConvertVmSlotToLangSlot` 以 `strdup(str->c_str())` 分期字符串参数
  （首个 NUL 即丢字节，且 `LangSlot` 无长度字段），adapter
  `std::string utf8 = args[0].value.strVal` C-string 构造二次截断；五条
  encode 路径同病。修复 = `LangSlot` 增 `strLen` 尾域（16→24 字节，
  `LANG_MODULE_API_VERSION` 保持 1）+ 分期改 `malloc+memcpy`
  长度保全拷贝（缓冲区仍 NUL 终止，strlen 消费方行为零变化）+
  `LangSlotStrLen()` 访问器 + codec/f/socket/pty 同族 str 分期翻转
  （fs 写路径 ×4 含 writeFile 异步拷贝路径、`tcpSend`、`pty.write` 双平台
  ——fs/pty/tcpSend 的 SPEC 行为本就承诺按字节写入，实现对齐）。
  反向 `ConvertLangSlotToVmSlot` 保持 strlen（手工构造槽尾域不受信任，
  `api_probe_mod.cc` 即实例）。decode 侧 Platform note 维持规范现状。
  余留记录：os.spawn write（#224 决议钉定）、http.post str body
  （str-only 签名另案）、re/json（文本语义域）、LangNcValue native-class
  分期（独立结构体）。SPEC_zh/en §20.3/§20.6/§19/§20.1 + tcpSend 行同步。
  守卫：复现 `test_codec_encode_nul.al` 转绿（latin-1/utf-8 精确 hex +
  10 字节 WS 帧头形态）+ `test_fs_write_str_nul.al`（含 writeFile 协程
  异步拷贝路径）/ `test_socket_tcp_send_str_nul.al` /
  `test_pty_write_str_nul.al` 三件新增 + `test_fs_writefile_void.al`
  「需要长度感知字符串 C API」TODO 解除。验证：聚焦套件
  `--only codec,fs,socket,pty --spec` 四轮 100/100、100/100、99/99、28/28
  全绿；全量构建 rc=0（公共头 ABI 变更全员重编；树内无预编译外部模块，
  py/ 不消费 LangSlot，无 sizeof(LangSlot) 依赖）。详见
  `tofix_issue_283_resolved.md`。

## 开发方修复批（2026-11-13，融合局部加法 bytes 矩阵完成）

- **#284 → resolved（2026-11-13 开发方修复 `0521132b`）**：自引用重赋值
  `buf = buf + chunk` / `buf += chunk` 对 bytes 抛 TypeError（编译器对
  目标≡左操作数的局部自加发射类型无关融合指令 `Inst_ArithAddLocal`，其
  运行期矩阵必须与栈式 `InstBinaryAdd` 全集一致，bytes+bytes 缺支）。
  矩阵差集审计确认加法类型矩阵共三份副本 + 一处常量族邻面，修复面四处：
  slice.cc `do_hot_ArithAddLocal`（主解释器热路径，票据实测命中点）与
  fused.cc `InstArithAddLocal`（eval/嵌套回调/类初始化次级分发环）补
  bytes+bytes 拼接分支（GcStrData slab 缓冲 + GcNew + newborn net，空
  bytes 防御与栈式一致）；`InstIncLocal` 补 `buf += b"..."` bytes 字面量
  分支（常量侧按 strLen 权威消费）+ list 追加接受 bytes 常量元素（栈式
  `lst += b"xy"` 本就合法）；eval 语境混合 str+非 str 加法由「拼接」对齐为
  TypeError（§4.2/§4.6.1，潜伏语义分叉——同一语句随分发环不同结果不同）。
  审计确认无漂移邻面：Sub/Mul/Div 融合与栈式矩阵一致（仅文案分叉，#71
  线）、JIT RecordArithLocal 非 int/float abort 回落热路径无需改动。
  守卫：`test_bytes_self_concat.al` 转绿并扩四组（const-RHS 精确 hex /
  list+bytes 双形态 / eval 语境自加与混合拒绝 / JIT 热循环 2000 轮侧退出
  等价）。验证：守卫三模式（JIT on/enable/纯解释器）全绿 + 聚焦套件
  `--only operators,jit,string,array,builtin,error,class,coroutine,
  functions,module,list,dict,control_flow,exception --spec` 四轮
  644/644、644/644、643/643、176/176 全绿零不一致 + 新分配点 3 万轮 churn
  × {rc, full, M:N} 三模式全过。详见 `tofix_issue_284_resolved.md`。

## 2026-11-13 引用记账专项轮（gc.rcAudit + 同族修复）

- **#281 → resolved（2026-11-13，`8393ab2b3`）**：gc.rcAudit 工具一次性点名持有链——TrThrow 快路径 longjmp 跳过抛出帧析构，throw 栈顶副本每抛泄漏 1 单位，被抛 GC 值全量 rc=1 孤儿化（探针 2000/2000 孤儿→0）；mem_exception_churn rc/full 双模式末态 live 1302（基线区间）、SWEEPKEEP 0 行。mem_suite 判据补洞（末态 live 上限）随 C16 基线门落地。详见单内 2026-11-13 节。
- **#268 → open（2026-11-13 引用记账专项首轮）**：rc 记账审计工具（gc.rcAudit）落地 + 同族两项修复（#281 抛出传输泄漏 + safepoint 到-point data-release TLS 批 splice）。残余问题收窄：容器字面量 churn ~1-3% list/dict rc=1 不可达未回收驻留、REFREC 全平、flags=0、审计屏障时刻可全额枚举——收敛至 slot 级 retain 配对释放缺失（SlotRetainSlow 路径不经 GcRef 记账）。下一步：RecordRefOp 扩展至 slot 级路径重放点名。详见单内 2026-11-13 节。

## recv/accept 单次交付闸门批（2026-11-16，tcpRecvBytes 对端竞态双释放完成）

- **#286 → resolved（2026-11-16，`54491c21`）**：客户端 connect→send→微秒级
  close 的 RST 落进服务端 tcpRecvBytes 读窗口时，同一 kqueue 批次的第二个
  事件对同一 parked recv 二次进入：free 掉刚 staged 的结果缓冲（resume 撕裂
  偷指针后二次 free → libmalloc "POINTER_BEING_FREED_WAS_NOT_ALLOCATED"
  abort 于 InstCallMethod+0x2f48；ASan 钉为 heap-use-after-free 于
  ApiMakeBytes，alloc/free 同在 T0 事件循环 OnTcpReadEvent、use 在 T7
  worker）+ 对 mid-resume 协程二次 CoroUnblock（SIGBUS 变体
  InstCallMethod+0x348c）。SocketContext 增 recvArmed：TCP/UDP 读事件交付
  终态化（一次 park 一次交付，后续事件惰性至下次 recv 重挂），manual
  tcpAccept 同款闸门（同批连接事件落 pending 队列而非二次 unblock——修复
  过程中 80 客户端风暴暴露的 accept 面 "accept did not complete" OSError
  同根）。守卫：`test_recv_on_peer_reset.al` ASan/release 各 10/10 exit 0
  （修复前 6 跑 2-3 abort）；聚焦套件 `--only socket` 四轮 29/29 全绿。
  立单编号迁移：alang 检出 2026-11-15 曾以 `tofix_issue_100_open` 立单，
  100 号已被 2026-09-28 批次 recover() 票占用，关单时迁 #286 并删除旧
  open 文件。详见 `tofix_issue_286_resolved.md`。

## 2026-11-16 审计轮（全部问题单修复情况审计 + 台账对齐）

- **#282 → resolved（2026-11-16 审计方审计验收，`ecf42914`）**：本单 2026-11-11 与修复同提交合入（fix + issue 文件 + 守卫 `test_co_safepoint_uvchurn.al` 一并入库），但状态行未同步、无 tofix 档案、台账无行——审计方全量审计时发现「高危单实际已修却仍是 open」。三个修复面与单内根因方向逐条对应（native-wait-end 双屏障漏洞 + upvalue 链表收锁两阶段 reap），守卫 ASan 直跑 PASS + coroutine 聚焦四模式轮全绿。档案补建 `tofix_issue_282_resolved.md`。
- **#285 → open（登记补录）**：2026-11-14 登记（岛回收后立即 rcAudit 的审计记账记录扰动，forensics 契约测试首轮暴露；island=60 freedTotal=60 精确回收、dropMismatch/dropClaimed 全零——生产回收按设计工作，扰动限「回收后立即审计」窗口），台账漏行补录，维持 open 待定位。
- **#287 → resolved（2026-11-16，`68a33f5e` + `c7ba7cc9`）**：终端 pane 关闭序列楔死 VM 双面修复（release 阻塞收尸 SysMon abort 面 = TerminateChild 阻塞 waitpid EINTR 重试环，改有界 WNOHANG + DrainMasterQuiet；ASan 暂存唤醒重放面 = PtyAsyncContextFree 先 CancelStagedNativeWake + VM 侧 park install 吊销陈旧模块暂存项 RevokeStaleModuleWakes；连带 finish-unref trace 自由后读独立小修）。守卫 `tests/pty/test_pty_close_inflight_read.al` 6/6 + `test_pty_close_stuck_writer_bounded.al` PASS；负控探针 probe_stage/probe_stage_b/probe_wedge_w1-w4 全有界。文件层修复：单据曾以 `issue_287_open.md` 写入仓库（状态字段入文件名，违反命名协议），关单时 rename 为 tofix 档案导致 `issue_287_*` 永久票缺失——2026-11-16 审计方补建 `issue_287_pty_terminal_pane_wedge_20261116.md`（依据档案还原 §3.1 要素），archive 内陈旧 issue_100 引用改指 issue_286。standalone 复现 10 变体均未触达楔死本体，维持待办；应用上下文实机复验待下游会话。详见 `tofix_issue_287_resolved.md`。
- **台账卫生批（2026-11-16 审计方）**：31 张 resolved 票的 issue 文件头状态行与台账对齐（#199 #200 #203 #204 #205 #206 #208 #209 #210 #212 #213 #214 #215 #216 #225 #226 #229 #236 #242–#252 #254 #255——多数自 2026-10-27/11-03 验收后未同步）；summary #190 表行 tofix→resolved（2026-11-11 已验收、表行漏刷）；#25 行补「单据合并于 tofix 档案、无独立 issue 文件」协议偏差注记（与 #181 先例一致）；`tofix_issue_281_resolved.md` 按协议补建（修复记录原仅存于单内 2026-11-13 节）。
- **#288 → open（2026-11-16 审计方登记，机制本体 fab392bd 于 11-03 合入）**：macOS ASan 构建双 sanitizer 运行时实例——libhttp/libhv 经 fab392bd 打包步把运行时依赖 @loader_path 化并携带 `output/lib` 副本，主二进制与其余模块经 @rpath 解析 CLT 原件；stdlib/logging.al 顶层 import http 使 logging 类目加载 libhttp → 双实例。无预载直跑整类 abort（logging 16/http ~50/socket 2，开发方 11-16 checkpoint 68 FAIL 同面）；build.sh 包装环境（verify_interceptors=0）下 logging 类目仍 BUS "nested bug"——当前无任何运行环境能让 logging 类目在 ASan 通过。单一化判别：暂移打包副本 + 预载 → ASan 面完全消失（仅余 libhttp @loader_path 缺副本 ImportError）。验证盲区：ASan 聚焦类目集不含这三类、release 验证无 ASan。修复方向（引用风格单一化 / 打包实例统一 / 验证类目补洞）入单。
- **#289 → resolved（2026-11-16 审计方登记当日开发方完成 `f57d8f28` + 审计方验收）**：弱容器包装对象提前释放——`tests/gc/test_gc_weak_containers.al` ASan 3/3 确定性 use-after-poison @ WeakWrapperDead+0x40。开发方探针修正审计方假设：崩溃轮无任何 collect（rc 路径释放）——真根因=包装注册表 wrapperFor 裸借用 × WeakContainerPrune 死键向量析构放掉最后单位；修复=注册表持每包装 1 个引用单位 + 审计台账计入。审计方复验：test_gc_weak_containers rc=0 + 新守卫 wrapper_map_ownership（修复前必红精确崩序）+ weak_container_stress 全 rc=0；档案 `tofix_issue_289_resolved.md` 补建。窗口引入边界（11-11 ASan ×5 绿）由开发方档案跟进
- **#290 → partial（2026-11-16 审计方登记当日开发方加固 `f57d8f28`，工具卫生面已闭）**：gc.rcAudit 审计游走读 slab 封毒内存——test_gc_module_rc_audit 与 SPEC test_rc_audit ASan 确定性 use-after-poison。修复=DiagRound 子边/rc-diff 走查与三处 collector 登记表读取前封毒探测（命中记 corrupt 样本继续——审计职责是报告损坏而非毒崩），两守卫从 SIGABRT 转为断言红（expected-red TODO 头在案）。残余开放面：freed-but-linked 节点与弱容器 key referent 三次显式 collect 后仍存活的 pin-ledger 延迟面（#268 家族），待专门收尾；strict corrupt==0 断言随 pin-ledger consume 路径落地转绿
- **#291 → open（2026-11-16 审计方登记，68a33f5e 连带测试桩缺口）**：resume_free UT 桩缺 SetAttr——pty 修复批在 PtyRead 恢复路径头部新增 `api->SetAttr(..., "__readCtx", api->MakeVoid())` 注销写点，UT 桩（MakeStubApi）未实现 SetAttr → `PtyResumeErrorCase(api, PtyRead, ...)` 空函数指针调用 SEGV（pc=0，ASan 帧链已符号化）。UT 段 1 项红；pty 修复批绿验证范围（--only pty,coroutine,socket）不含 UT 子套件故漏网。修复 = 桩补 SetAttr no-op 实现，单点小修（tests/ut/resume_free/test_resume_free.cc）。
- **ut/cli 4 项失败归因 #288**（self-extract 端到端打包件冷启动 rc=34304 "Interceptors are not working"，打包布局运行时晚装自毁——详见 #288 受累面第 3 条）。
- **#292 → open（2026-11-17 审计方登记，f57d8f28 前后双测量）**：GC Full-Forensics 轮 8 项测试 480s 超时挂死（coro_cancel_frame_churn / closure_container_churn / mode_matrix / slab_cache_walk_select_cancel / mn_channel_forin_park / list_method_receiver_park_churn / mn_send_park_forin / coro_rethrow_queue_ref——全部「仅 full-forensics 轮红、其余五轮绿」跨轮不一致）；同签名 mem_suite 预算面（deep_return_forest SWEEPKEEP cls=list rc=1 kept 307.9 万对象 / intern_key_escape，c381833c 实测 c381833c 前绿→窗口回归）。`f57d8f28` 后五轮全绿但 Full-Forensics 轮 64/72 维持——FULL 门 keep 恒真裁定 × ASan 慢跑轮耗时放大叠加，移交收敛专项（裁定器对不可达持有者岛降级判死方向已在 #281 单内记录）。

## 2026-11-20 审计轮（全部问题单修复情况审计 + 11-16 后实现批次审计）

**台账补行（#293–#299，11-17..11-19 登记但漏录台账）**：

| # | 分类 | 风险 | 状态 | 标题 | 日期 | 测试用例路径 |
|---|------|------|------|------|------|--------------|
| 293 | vm/gc（对象生命周期 × finalizer） | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方补齐阻塞项，待审计方验收；此前：2026-12-30 审计方验收不通过）** | 类方法 `__finalize` 不触发——CallFinalizer 仅走 native-handle 注册路径，method 形态析构从未执行（SPEC §17.1.2 偏差） | 2026-11-17 | tests/SPEC/17_memory_governance/2_lifecycle_finalize/test_finalize.al（契约保持）阻塞项的处理记录见 `reviews/issues/tofix_issue_293_resolved.md`。 |
| 294 | vm/ops（RUN_TENSOR 面） | 低 | **resolved（2026-11-25 定性修正 + 编译期前置合入）** | 类成员字符串值转 tensor 的转换缺口——死代码标记摘除，类成员注解改为编译期统一校验 | 2026-11-17 | tests/class/test_class_tensor_member_const_init.al |
| 295 | jit/recorder | 中 | **resolved（2026-11-25 前置能力补齐后解锁；当日窗口内的下标寄存器污染回归转 #324）** | list 下标加载在 JIT 轨迹录制中不可用（entity 类型守卫拒收 IR_PTR，始终 Abort 侧退出） | 2026-11-19 | tests/jit/test_list_subscript_record.al；#324 守卫补变量下标形态 |
| 296 | vm/semantics | 中 | **closed（invalid——误诊，2026-11-20 审计方裁定）** | str 与 number 混合相加静默拼接——**前提被证伪**：本机 release+ASan 双构建全形态探针均抛 `[AL3001] TypeError`；行为自 09-11 #16 修复持续至今无翻转窗口；疑似立单方使用了陈旧二进制。守卫注释失实（85a9ab3dd 引入）同批修正，`.expected` 钉未动 | 2026-11-19 | tests/type_annot/test_str_concat_error.al + .expected（契约不变） |
| 297 | graph/编译器（崩溃） | 高 | **resolved（同 session 修复验收）** | 裸注解图参数编译 SIGSEGV（fault addr 0x0，`argStmt->stmt.Assign.value` 空解引用） | 2026-11-19 | tests/graph/test_graph_params.al（转绿，审计方 11-20 复验 rc=0） |
| 298 | vm/stdout（挂死） | 高 | **resolved（2026-11-20 完成）** | 协程 cancel × stdout 写竞争唤醒搁浅（死 lock waiter 不剪除 + 唤醒被拒绝消费，watchdog 击杀；蒸馏用例 10/10 复现） | 2026-11-19 | tests/pty/test_stdout_cancel_wakeup.al（审计方 11-20 复验 rc=0） |
| 299 | vm/teardown（崩溃） | 高 | **resolved（2026-11-20 完成）** | `~VM → CleanupCoroNativeContexts` 释放非本分配指针（libmalloc abort）——#298 生命周期契约修复消除触发条件后收尾路径可达且干净 | 2026-11-19 | 宿主快照 8/8 零命中 + ASan 双构建（见单据） |
| 300 | build（三平台断裂） | 高 | **resolved（2026-11-24 台账归一并复核）** | capability 批 ×3 处平台宏/include 缺口致 gcc/MSVC 构建断裂（审计方代修实机验证，见批次节） | 2026-11-20 | 复现命令内嵌单据（三平台构建验证） |
| 301 | compiler/类型注解 | 中 | resolved（2026-11-24 开发方验收；审计方 11-25 复核守卫 rc=0 成立） | 参数容器注解只查形态不查元素类型（`list[int]` 收 `["a"]` 放行） | 2026-11-20 | tests/type_annot/test_param_container_runtime_depth.al |
| 302 | cli/安全 | 高 | **closed（结论：用法错误，非实现缺陷）** | 安全标志置于脚本路径后被透传丢弃（与未知标志响亮拒绝不对称）——AL_OPTIONS 预设通道补齐宿主注入正途；组合语义缺口转 #326 | 2026-11-20 | tests/cli/test_option_after_script_passthrough.al |
| 303 | cli/capability-scan | 中 | resolved（2026-11-24 开发方验收；两遍制恢复超集承诺） | `--capability-scan` 对动态派发产出空清单（静默欠近似） | 2026-11-20 | tests/cli/test_capability_scan_dynamic_dispatch.al |
| 304 | vm/异常族 | 低-中 | resolved（2026-11-24 开发方验收；审计方 11-25 复核守卫 rc=0） | 协程上限抛裸 RuntimeError 而非 BudgetExceededError（`.kind` 统一接住面失效） | 2026-11-20 | tests/safety/test_safety_quotas.al |
| 305 | gc/诊断轮 | 高 | **resolved（2026-11-23 `ef05461c0`，11-25 聚焦轮复绿）** | cycle 模式 safepoint 入口 DiagRound 以陈旧 op + null target 重跑 SIGSEGV（ASan gc 验证抓获） | 2026-11-20 | tests/gc/test_gc_module_mode_matrix.al |
| 306 | cache/指纹 | 中 | **resolved（2026-12-07 审计方验收：守卫直跑 PASS（缓存指纹随编译器语义版本失效））** | `.alc` 缓存指纹不含编译器语义版本——行为变更被陈旧缓存掩蔽 | 2026-11-20 | tests/cache/test_alc_compiler_version_fingerprint.al |
| — | （#307 为编号空洞：11-20 批跳号无文件无迁移记录，2026-11-25 台账归一注记） | — | — | — | — | — |
| 308 | pty/Windows | 中 | **resolved（2026-11-25 并入 #319，Windows 实机 write 计数契约通过）** | pty.write(str) Windows 臂返回 `<unknown>`（写入计数契约缺失） | 2026-11-20 | tests/pty/test_pty_write_str_nul.al |
| 309 | pty/Windows | 中 | **resolved（2026-11-25 并入 #319：wait 生命周期按 fixture 可移植性定性）** | pty.wait 提前返回（子进程 0.7s 生命周期 vs wait 0.066s） | 2026-11-20 | tests/pty/test_pty_wait_coro.al |
| 310 | tests/守卫可移植性 | 低 | **closed（non-issue）** | canary 守卫「双平台分叉」实为守卫自身三连缺陷（CRLF/字面量漂移/路径分隔符），本体全等 | 2026-11-20 | tests/gc/test_gc_canary_fingerprint.al |
| 311 | native_module/诊断 | 低 | resolved（11-23 同会话修，四轮 18/18 复验） | 方法帧原生调用实参截断误诊案（探针/文档修正） | 2026-11-23 | tests/native_module/*（批次内） |
| 312 | vm/stdout | 高 | **resolved（2026-11-23 根因定锤并修复）** | 协程循环 println 触发 invalid intrinsic fault——stdout 所有权 park 双重 pc 回退（`5c76fc4fb`/`3bcb46519` 单点化） | 2026-11-20 | tests/coroutine/test_co_stdout_lock*.al 族 |
| 313 | compiler/跨模块继承 | 中-高 | resolved（11-23 同会话修，下游 FA/TIDE 级联完成） | 跨模块非字面量属性初始化器在实例化单元错误解析父单元符号（静默错绑/IndexError） | 2026-11-23 | tests/class/test_class_body_attr_crossmod_const.al 等 4 守卫 |
| 314 | compiler/类体 | 中 | resolved（11-23 同会话修） | 类体成员访问初始化器末段泄漏进必填属性表（零参构造误报缺属性） | 2026-11-23 | tests/class/（守卫转绿，含 d96b8a32d 复现对） |
| 315 | build/cache | 中 | resolved（2026-11-25 方向 B 合入；审计方内容哈希可复现性审读通过） | CompilerBuildId 只哈希 opcode 表——行为变更不使 `.alc` 失效（编译器源集内容哈希折入构建期指纹） | 2026-11-23 | tests/cache 6/6×3 + 端到端 mtime 核对（见 tofix 档案） |
| 316 | vm/Windows 诊断 | 中 | closed（当日修复 `bf4c3a95`） | Windows 硬预算守卫 watchdog 对 VM 线程自身 SuspendThread 自挂起（诊断路径挂死） | 2026-11-24 | tests/cli/test_safety_timeout_budget.al 实机 14/14 |
| 317 | os/Windows | 中 | closed（当日修复 `b451f4cd`） | os.spawn exited()/exitCode() 以退出码符号位判未退出——负数 NT 状态码永远观测不到 | 2026-11-24 | tests/os/test_os_spawn_exit_probe.al 双平台 |
| 318 | fs/Windows | 中 | closed（dup of #277） | rename-over-open 报 ACCESS_DENIED 而非 SHARING_VIOLATION（与 #277 同一缺陷，并入承载） | 2026-11-24 | tests/fs/test_fs_sharing_violation_identity.al |
| 319 | pty/Windows | 中 | resolved（2026-11-25 实机验收 + 守卫极性修正） | write 计数契约 + wait 生命周期（fixture 可移植性定性）；kill 后备极性写反系守卫自身缺陷（`1783ac7e3`） | 2026-11-24 | tests/pty/test_pty_write_str_nul.al、test_pty_wait_coro.al |
| 320 | pty/Linux | 中 | **closed（Linux 主机环境漂移定论，非代码回归）** | 可构建区间 bisect 全红 + 物理不可能签名 + 同期系统包变动——宿主审计跟进；守卫留树作哨兵 | 2026-11-24 | tests/pty/test_pty_write_no_reader.al、test_pty_backpressure*.al |
| 321 | build/Linux | 低 | resolved（`38e1a7447` 同会话修；原 #313 撞号迁移） | INTR-TRACE `%llu`×uint64_t 断 Linux/gcc -Werror 构建 | 2026-11-23 | 构建验证即守卫 |
| 322 | cli/Linux | 中 | resolved（`dcec35f93` 同会话修；原 #314 撞号迁移） | capability fs 检查相对路径未按 cwd 规范化（`--allow-fs` 授予形态误拒） | 2026-11-23 | tests/cli/safety 聚焦臂 |
| 323 | vm/eventloop | 低-中 | **resolved（2026-11-25 审计方回归验收）** | kqueue one-shot「取消-投递竞争」误报 lost-wakeup ERROR——expectedOrphans 分类记账（守卫 3/3 + co/ev 验证 179×4 全绿） | 2026-11-25 | tests/coroutine/test_co_kqueue_timer_orphan.al（已转正） |
| 324 | jit/后端（修复批引入） | **高** | **resolved（2026-12-07 审计方验收：守卫直跑 PASS（JIT/解释器双模式 rc=0））** | float 下标编译路径覆写 index IR 寄存器 → 循环携带下标局部污染回帧（JIT≠解释器，实测指针量级垃圾索引崩溃）；连带下界缺失 OOB 读 + x86 listData-guard 栈修复错位 | 2026-11-25 | tests/jit/test_subscript_index_reuse_poison.al（arm64 release/ASan + Windows x64 实机转绿） |
| 325 | gc/finalizer 队列（修复批引入） | **高** | **resolved（2026-12-07 审计方验收：守卫直跑 PASS（三模式）+ mem_suite 全绿）** | full 模式 method-finalize 提取保留指向同轮已释放伙伴的属性槽——drain 即 dead-object bust（实测双构建必崩；修复前为丢回调，修复后升级为必崩） | 2026-11-25 | tests/gc/test_gc_finalize_partner_island.al（三模式 + Windows x64 转绿） |
| 326 | cli/安全（组合面） | **高** | **resolved（2026-12-07 审计方验收：守卫直跑 PASS（组合门控收尾））** | `--permission --no-eval` 组合静默解除整个能力门（实测组合下被门控 fs 读放行 rc=0，fail-open） | 2026-11-25 | tests/cli/test_permission_no_eval_composition.al（已转绿） |
| 327 | cli/AL_OPTIONS | 中 | **resolved（2026-12-07 审计方验收：守卫直跑 PASS（预算选项环境通道））** | 环境通道拒绝白名单与错误文案宣称的 `--max-*`/`--capability-scan`——宿主注入预算即每次调用 exit(1) 自断 | 2026-11-25 | tests/cli/test_al_options_budget_flags.al（已转绿，含 Windows 臂）+ test_al_options_env 预算/拒绝臂 |
| 328 | cli/解析 | 低-中 | **resolved（2026-12-07 审计方验收：守卫直跑 PASS（定论 b 帮助文案对齐 SPEC））** | `--help` 承诺的无值授权形态未实现（必选值语义吞脚本路径）——帮助文案改为空值 `=` 形式，守卫同步 | 2026-11-25 | tests/cli/test_allow_flag_value_optional.al（已转绿） |
| 329 | gc/腰带判序（修复批引入） | 中 | **resolved（2026-12-07 审计方验收：代码序复核（影子探针先于代际读）+ gc 类全绿）** | deferred-destroy 代际读先于 ASan 影子探针——恰在保护对象上先 use-after-poison（同仓 PruneNewborns 有正序先例） | 2026-11-25 | 静态实锤；ASan FULL 模式五测 rc=0 |
| 330 | pty/Windows（修复批引入） | 中 | **resolved（2026-12-07 审计方验收：Windows 实机守卫通过（票内记录），macOS 编译通过）** | DA1 应答出锁后句柄 use-after-close 复用竞窗（5 字节可写进无关句柄） | 2026-11-25 | Windows pty DA1/liveness/io/lifecycle 守卫通过；时序论证见单 |
| 331 | mn/Windows（修复批引入） | 中 | **resolved（2026-12-07 审计方验收：Windows 实机守卫通过（票内记录），实栈界推导在树）** | Windows worker 栈实为 1MB——wait-chain 下限守卫死码，注释/提交说明与实现互斥 | 2026-11-25 | Windows wait-chain 守卫通过 |
| 332 | stdlib/fs | **高** | **resolved（2026-12-07 审计方验收：三张 SPEC fs 链接语义守卫直跑 PASS）** | `removeTree` 对根部符号链接做 realpath 解引用后整树删除链接目标；`copyTree`/`rename` 同族解引用形态一并修正 | 2026-11-27 | tests/SPEC/16_stdlib_modules/7_fs/test_fs_removetree_symlink.al（已转绿）+ 同目录三个链接语义守卫 |
| 333 | CLI/门控 | **高** | **resolved（2026-12-07 审计方验收：守卫直跑 PASS（fs.open 写模式门控））** | `fs.open` 一律按 `fs.read` 检查：仅持读授权即可打开写模式句柄写任意可读路径，绕过 `fs.write` 与 `--max-fs-bytes` | 2026-11-27 | tests/SPEC/20_governance/3_capability_gates/test_capability_fs_open_write.al（已转绿） |
| 334 | CLI/门控 | 高 | fixed（2026-11-27）（开发方注 2026-12-21：fixed 不在协议定义的状态词内，含义是开发方已修复、待审计方验收） | 门控路径规则不做 ~ 展开：授权可放大、拒绝清单可被 ~/ 拼写绕过 | 2026-11-27 | tests/SPEC/20_governance/3_capability_gates/test_capability_fs_tilde.al |
| 335 | CLI/门控 | 高 | fixed（2026-11-27）（开发方注 2026-12-21：fixed 不在协议定义的状态词内，含义是开发方已修复、待审计方验收） | udpSendTo 门控判定首槽句柄：目的 host 的授予永不命中、deny 清单可被绕过 | 2026-11-27 | tests/SPEC/20_governance/3_capability_gates/test_capability_net_udp_destination.al |
| 336 | http/门控 | 高 | fixed（2026-11-27）（开发方注 2026-12-21：fixed 不在协议定义的状态词内，含义是开发方已修复、待审计方验收） | http.staticFile 门控归类为 net.connect 且无根包含：门控下误拒、根内符号链接可服务根外文件 | 2026-11-27 | tests/SPEC/20_governance/3_capability_gates/test_capability_static_file.al |
| 337 | fs | 中高 | fixed（2026-11-27）（开发方注 2026-12-21：fixed 不在协议定义的状态词内，含义是开发方已修复、待审计方验收） | fs.removeDir 解引用符号链接根：经链接 rmdir 目标目录，违反 SPEC"rmdir 不接受符号链接" | 2026-11-27 | tests/fs/test_fs_remove_dir_symlink.al |
| 338 | CLI/扫描 | 中 | fixed（2026-11-27）（开发方注 2026-12-21：fixed 不在协议定义的状态词内，含义是开发方已修复、待审计方验收） | --capability-scan 把 fs.open 只报 fs.read（写模式漏报）、把 http.staticFile 报成 net.connect | 2026-11-27 | tests/SPEC/20_governance/10_capability_scan/test_capability_scan_open_static.al |
| 339 | fs | 中 | fixed（2026-11-27）（开发方注 2026-12-21：fixed 不在协议定义的状态词内，含义是开发方已修复、待审计方验收） | fs.copyTree 跟随内部符号链接：可读到源树外内容、链接环路无防护、不拒绝 dst 在 src 内 | 2026-11-27 | tests/fs/test_fs_copy_tree_links.al |
| 340 | fs/配额 | 中 | fixed（2026-11-27）（开发方注 2026-12-21：fixed 不在协议定义的状态词内，含义是开发方已修复、待审计方验收） | --max-fs-bytes 只覆盖三个写函数：句柄写入与 copy 族可绕过配额，且判定实现分裂在门控层 | 2026-11-27 | tests/fs/test_fs_quota_families.al、tests/safety/test_safety_quotas.al |
| 341 | CLI/门控 | 中 | fixed（2026-11-27）（开发方注 2026-12-21：fixed 不在协议定义的状态词内，含义是开发方已修复、待审计方验收） | 信号门控忽略审计模式：--permission-audit 下普通信号与保护信号仍被拒绝 | 2026-11-27 | tests/safety/test_safety_signal_audit.al 等 |
| 342 | fs | 中高 | fixed（2026-11-27）（开发方注 2026-12-21：fixed 不在协议定义的状态词内，含义是开发方已修复、待审计方验收） | fs.copyFile 同文件拷贝清空源文件："wb" 先于读取打开目标，自引用复制即数据丢失 | 2026-11-27 | tests/fs/test_fs_copy_file_edges.al |
| 343 | stdlib/fs | 中 | **resolved（2026-12-07 审计方验收：守卫直跑 PASS（mtime 亚秒精度））** | `fs.stat` 的 `mtime`/`ctime`/`atime` 只有整秒精度，规格承诺含小数的 Unix 秒——同一秒内的第二次写入得到相同时间戳，按毫秒比较的增量同步会漏检 | 2026-11-30 | tests/fs/test_fs_stat_mtime_fractional.al（已转绿） |

**本轮验收与新立**：

- **#291 → resolved（2026-11-20 审计方验收）**：已修未录（`6aa3e9d82` 11-17 补 SetAttr 桩）——ASan 同等编译直跑 rc=0、15 cases PASS；档案 `tofix_issue_291_resolved.md` 补建（与 #282 同款「已修未录」模式）。
- **#288 → resolved（2026-11-20 审计方验收）**：`7f3c9a7a1` 运行时副本移 bin/ 打包单一化——ASan 树 `--only logging,http,socket` 三轮 91/91+91/91+75/75 全绿（原三门在 ASan 无任何可运行环境的面消除）。
- **#296 → closed（invalid）**：见上表。
- **新立 #300（高）**：`defb1138c` 把 `ApplyCapabilityFlag` 圈进 `#if defined(_WIN32) || defined(__APPLE__)` 分支，Linux argp 分支（options.cc:601）同样调用 → gcc/Linux 构建断裂（deepin 实机验证，master 阻塞；macOS/Windows 两平台不暴露）。审计方按 #170/#209 先例代为最小修复（函数移出平台分支，零逻辑变更）解锁 Linux 验证，Linux 主机实机 rc=0。
- **新立 #301（中）**：参数注解运行时校验只做容器形态不做元素类型——`list[int]` 形参收 `["a"]` 放行，与 SPEC §3.3.4「对每个实参校验注解」承诺不符；标量/MRO 面实测完好。守卫 `tests/type_annot/test_param_container_runtime_depth.al`（现状钉，定论方向二选一入单）。
- **capability 门攻击面探针（新特性批 0c60156ec..a984bfe4a）**：默认拒绝矩阵 7/7 全过（fs.read/fs.write/net.connect/env.read/spawn/eval/gc.collect 全部可捕获 CapabilityError 且 `.capability` 属性正确）；fs 路径边界 6/6 全过（sibling 前缀陷阱/`..` 逃逸/symlink 逃逸/直接越界全堵，weakly_canonical 访问时解析）；precedence 3/3 全过（`-A` 不能复活 `--no-*`、revoke 收窄未门控运行、`--no-eval` solo 资源门保持开放）；quota 实测（--max-output-bytes 抛 BudgetExceededError、--max-coroutines 生效但抛 RuntimeError——异常族不一致立 #304）；audit 模式按设计工作。**新发现 #302（高，安全 DX）**：安全标志错位（脚本路径之后）静默丢弃且门控失效 rc=0（fail-open），与未知标志在前的响亮 rc=1 不对称——详见单据。**新发现 #303（中）**：`--capability-scan` 对动态派发调用产出空清单（`m.op(path)` → `{"capabilities":[]}`），与 §20.10「超集近似」声明相悖——空清单会被宿主读作「无需能力」，静默欠近似通道。
- **过程发现**：开发方 11-20 在途并行改动（stdio.cc/vm.cc/vm.h/intrinsics.cc，StdoutWriteState lifecycle audit）中间态编译不过且不可触碰——本轮全量验证改在临时 worktree（HEAD `4f6573c71` 纯净检出）承载；16:11 本机二进制经 mtime 核对确认为干净 HEAD 构建，此前探针结果全部有效。
- **新立 #303**（中，见上条 capability 探针行）与 **#304**（低-中：配额异常族不一致——RuntimeQuota 家族命中时应统一 BudgetExceededError，协程上限现抛裸 RuntimeError，宿主 `catch e : BudgetExceededError` 统一接住面失效；对齐方向入单）。本轮 capability/scan/quota 攻击面共立 #300–#304 五单。
- **新立 #305（高，ASan gc 验证抓获）**：cycle 模式 safepoint 入口 `GcCollector::DiagRound` 空指针解引用 SIGSEGV——`test_gc_module_mode_matrix.al` ASan 主轮+single-worker 轮 2/2 确定性红（11-16 六模式轮全绿后的新回归窗口，候选 a984bfe4a/1ae007ce8）；release 双构建同形态 rc=0，ASan 专属面；与 #290 残余面同域且升级为崩溃。dump 帧链内联入单。
- **开放单本机复验（2026-11-20）**：#285（forensics 契约窗口）本机 ASan 直跑 + 10/10 采样全绿——11-14 登记的扰动面在当前 HEAD 零复现（按 #134 先例待第二平台会话零复现后定论）；#221（FULL 门 EndSweep UAF）`AL_GC_CYCLE=0 AL_GC_THRESHOLD=1` ASan 8/8 采样干净（与开发方 28 轮、审计方 11-11 轮 10 轮累计 46+）；#268（churn 残余未回收驻留）探针形态与前测一致（整 dict 3 只 / str 1.8 万，有界恒定，无恶化）；#293（method `__finalize` 不触发）现状复确认（含显式 cycle collect 后仍不触发，open 维持）；#295（list 下标 JIT 封存）`--jit-dump` 0 条 list 下标 trace 现状一致（open 维持）。
- **Windows 实机验证新立/重开（2026-11-20，聚焦套件 fs/gc/coroutine/pty/module）**：**#277 重开 tofix**——rename-over-open-file 实抛 PermissionError（MoveFileExW 对被占用目标返回 ERROR_ACCESS_DENIED(5) 而非 SHARING_VIOLATION(32)，身份判定落空；11-11「代码审阅验收」裁定面被实机推翻，平台错误身份族改以实机断言为验收门槛）；**#308**（中）#283 pty.write str Windows 臂返回 `<unknown>`（11-13 修复晚于上次 Windows 主机验证，Windows 臂从未实机跑过）；**#309**（中）pty.wait 提前返回（0.066s vs 子进程 0.7s 生命周期）；**#310 closed（non-issue）**——金丝雀「分叉」实为守卫自身 Windows 可移植性三连缺陷（CRLF 残留 / 第一版修复的 "\r" 字面量使 child 指纹 +1/+1 两平台假分叉【教训：指纹类守卫编辑必须零新字面量，改 chr(13)】/ Windows 反斜杠 site 路径），三修合入后 macOS + Windows 主机双平台 rc=0，金丝雀本体两平台形态逐字全等（无 Windows 未回收驻留面）。#134/#133 家族 flake 在场按既有面记录。
- **下游移交单 #313 → resolved（2026-11-23 开发者会话内完成，同会话修复合入）**：跨模块继承的**非字面量**属性初始化器在实例化单元错误解析父单元符号——编译器跨模块段拷贝对全局索引指令 verbatim 保留父单元偏移，子类实例化帧按自身符号表重解析：命中无关符号即静默错绑（实测绑成类对象），越界即 `IndexError: global symbol offset out of bounds`；下游 FA/TIDE 菜单路径级联红（FA 11 项、TIDE 13 项，AUI `itemPitch = AU_PER_CELL_H` 触发形状）。修复：跨模块源改发 `Inst_InheritAttrInit` 标记，实例化时 VM 按 MRO（DFS）走链、在声明祖先的定义模块上下文执行原始 init 段；同单元拷贝保留并随链携带标记；模块局部代码引用维持 loud 拒绝（规范剩余分歧面遗留）。守卫 4 项（错绑复现 / 越界形状 / 同单元传递 / 双跨模块跳）；复验：class 54×2（编译+缓存）、cross_module_import 46×3+缓存×2、module+SPEC 全套、UT/GC-Mem/Cache 套件全绿。档案 `tofix_issue_313_resolved.md`。
- **下游回归判别 #314 → resolved（2026-11-23 开发者会话内完成，同会话修复合入）**：类体成员访问初始化器末段泄漏进必填属性表——`CompileAttribute` 把 `lib.CAP` 末段注册进类符号池（LoadAttr 操作数），构造点检查扫描全部类符号（仅排除方法/嵌套类）→ 零参构造报 `initializer must provide value for attribute 'CAP'`（裸形态与 `[lib.CAP]` 列表形态同败；AUI ut_caps_gate 两类命中）。**归属定锤**：`4bbccf123~1`（a5c361592）临时 worktree 全量构建跑同一复现同签名失败——泄漏预存；跨模块属性初始化器提交仅改 opcode 表指纹 → 下游 `.alc` 首次强制重建 → 陈旧缓存掩蔽面浮出。修复：同单元顺序路径与导入类表（`ComputeImportedClassInits`）均按 `classAttrNames`（已序列化进 `.alc`）过滤；真裸属性报错契约不变。守卫 4 面（下游复现转绿 / 命名构造 / 导入类表零参+位置+默认值回读 / 裸属性报错钉）；class+cross_module_import+module+SPEC+UT/GC-Mem/Cache 3 轮 185/185 全绿。档案 `tofix_issue_314_resolved.md`。
- **新立 #315（中，#314 定锤带出）**：`CompilerBuildId` 只哈希 opcode 表——不改 opcode 集的编译器行为变更不使下游 `.alc` 失效，行为缺陷可被陈旧缓存长期掩蔽（#314 即实证），且污染二分排障的"首次出现时间"。修复方向三选一待决策（行为纪元常量人工 bump / 编译器源内容哈希 / 构建元数据），见 `issue_315_alc_buildid_opcode_only_fingerprint_20261123.md`，open。

## 开发方修复批（2026-11-24，多平台实机缺陷轮 + 台账缺漏补录）

- **#293 → fixed（2026-11-24 开发方按延迟派发方案实现合入，待审计方验收）**：类方法 `__finalize`
  从未触发——CallFinalizer 仅走 native-handle 注册路径。内联执行在销毁级联内会重排帧释放
  时序（级联释放对象时调用方帧槽仍持有它，SLABDEAD），改为延迟派发管线：级联只打标入
  deferred-finalize 队列（队列持 GcRef 记账单位，子图钉在 rc≥1 任何 condemn 面都够不到），
  安全点（切片入口 / dispatch cadence 门 / 显式 collect 请求 / Run 尾 worker 关停后的单线程
  窗口）以嵌套调用驱动执行方法体后丢单位完成销毁。解析面覆盖动态闭包 / flat 属性闭包 /
  类方法表（owner 模块归属规则同内联派发），每类惰性缓存使无 finalizer 类型的死亡成本保持
  单次 attrs Find；island 成员维持 native 内联（无延迟窗口），EndSweep 停车条目先清死伙伴
  槽再入队，full 模式 toFree 成员提取 + 簿记归一。SPEC 17.1.2 守卫翻转断言（触发恰好一次），
  gc 聚焦套件 433/433 × 3 轮全绿（活性谷 / 记账平衡 / forensics 收敛三面）。
- **#320 → closed（2026-11-24 定性：Linux 主机环境漂移，非代码回归）**：可构建区间自动
  bisect 全红、纯文档提交被判 first bad（物理不可能签名）、假定 good 边界 6d893ffe5 复测
  同样挂死、选择性退化（cjk 写通过、停车/背压面挂死）、同期 libssl-dev 消失（全量构建
  configure 断裂）——宿主内核/系统更新嫌疑，运维审计跟进。守卫保留在树作为宿主行为
  哨兵；宿主恢复后应回绿，若审计确认无变更则重开并按停车路径专项排查。

- **#316 → closed（当日修复 `bf4c3a95`）**：Windows 实机硬预算守卫自挂起——watchdog DumpNativeStack 对 VM 线程自身 SuspendThread（挂起句柄即自己），诊断路径把运行时挂死。修复 = 调用方属 VM 线程时内联 RtlCaptureStackBackTrace 自采（Start 时捕获 vmWinThreadId_），跨线程路径维持 SuspendThread/GetContext。守卫 `test_safety_timeout_budget.al` Windows 实机 14/14。
- **#317 → closed（当日修复 `b451f4cd`）**：os.spawn 的 exited()/exitCode() 以退出码符号位判「未退出」——fail-fast 负数状态码（0xC0000409 → -1073740791）永远观测不到。修复 = exited() 改按缓存 verdict 属性判定（POSIX/Windows 双臂），exitCode() 同源；`test_os_spawn_exit_probe.al` 双平台绿。
- **#318 → closed（dup of #277）**：fs rename EACCES 形态与 #277 实为同一缺陷（MoveFileExW 对被占用目标返回 ACCESS_DENIED 而非 SHARING_VIOLATION），并入 #277 承载。
- **#277 → fixed（当日修复 `f0c3984f0`，待 Windows 实机验收）**：Windows rename/removeFile 对被占用目标补独占打开探测（EACCES 即 FileInUseError 身份重戳），错误身份族以实机断言为验收门槛。
- **#319 → fixed（当日修复 `6044cacab` + `c31ba2e2e` + `04050ac32`，待 Windows 实机验收）**：pty Windows write 返回 void 改回写入计数（SPEC 契约）；DA1 查询移出注册互斥锁（wait 生命周期与 DA1 应答互锁楔死面）；`test_pty_write_str_nul.al` 有界退出 + kill 后备（ConPTY 输入管线丢行属平台面，fixture 以有界轮询自防）。
- **#320 → open（当日登记 `c2e773b7`）**：Linux 主机 pty 背压族双回归（write_no_reader 挂死 + backpressure 空闲 CPU 6.1% 超阈；macOS 同版双绿）；回归窗口 `4f6573c71`..`a8bab69e`（11-20→11-23 批次，仅 Linux 命中），bisect 进行中。
- **#302 → closed（定论）**：安全标志置于脚本路径之后属命令行用法错误（文档已载明标志须前置；AL_OPTIONS 环境通道为宿主注入正途，`5c2c95a7` 补齐注册与透传契约 + 双守卫）。
- **#301 → resolved（2026-11-24 开发方验收）**：`607921961` 元素级参数注解校验（list/set 逐成员、dict 逐键值递归，类元素 MRO，int 压缩表示按内容判定）+ 类名注解 MRO 基类链修复（baseClassCodeIndexes 有界 BFS）。守卫直跑 rc=0 + 聚焦套件 type_annot,cli,safety 三模式 53/53 全绿（macOS ASan `c2e773b7`）。
- **#303 → resolved（2026-11-24 开发方验收）**：`9f73036b1` capability-scan 两遍制（import 绑定与别名赋值先收集、别名链解析接收者，未映射成员名计入该模块全部能力词汇——恢复超集承诺）。守卫三臂直跑 rc=0 + 同上聚焦套件全绿。
- **#304 → resolved（2026-11-24 开发方验收）**：`23f59aa2f` 协程上限抛点对齐 BudgetExceededError（`.kind = "coroutines"`，消息不变；覆盖 `--max-coroutines` 与 `capability.setQuota` 双入口）。守卫直跑 rc=0 + 同上聚焦套件全绿。
- **编号迁移（2026-11-24，撞号修正）**：11-23 Linux 主机验证会话立单与开发者会话 #313/#314 撞号（两会话独立取号）——`issue_313_linux_gcc_intr_trace_format_break`（已修 `38e1a7447`）迁移为 **#321**，`issue_314_linux_capability_relative_path_deny`（已修 `dcec35f93`）迁移为 **#322**；#313/#314 归属开发者会话跨模块属性初始化器两单不变。

## 2026-11-25 收尾批（编译器缓存指纹 + tensor 常量缺口）

- **#315 → resolved（2026-11-25 方向 B 合入）**：CompilerBuildId 在 opcode 表之外折入
  编译器源集内容哈希（compiler/lexer/parser/ir/共享 common 目录的内容 SHA1，自定义
  cmake 目标**构建期**重算，哈希不变不改写生成头以避免无谓重编）。构建期而非 configure
  期是关键——增量构建从不重跑 cmake，CONFIGURE_DEPENDS 只对文件清单变化重新 glob，
  configure 期哈希会在增量构建中冻结，恰好错过它要覆盖的内容编辑场景（实施中实测确认）。
  UT 语言归档以自有 include 集编译缓存 TU（无生成头），经 __has_include 守卫跳过该项，
  两个进程各自算 build id 无需一致。端到端验证：源内容编辑 → 头哈希变化 → 缓存 TU 重编
  → 陈旧 .alc 拒用重写（mtime 对比）；cache 套件 6/6 ×3 轮全绿。
- **#294 → resolved（2026-11-25 定性修正 + 编译期前置合入）**：原前提（静默 null tensor
  占位）属死代码标记——`(ConstType, string)` 重载零调用方，全部调用点走 `(Constant&)`
  重载，编译器常量按字面量自身类型记录，tensor 类型常量根本不入流水线。实际行为面：局部
  形态早有编译期校验（stmt_assign 标注路径），类成员形态此前无编译期校验、实例化时以无
  语境的 unexpected-constant 运行期报错（响亮但时机晚、文案不带标注语境）。收尾三件：
  类体成员收集补与局部同等的 ValidateTypeAnnotation（两形态前端统一报
  "type mismatch ... expected 'tensor'"）；死重载整体摘除；运行期常量路径补响亮 TypeError
  保险（(Constant&) 的 tensor 分支 + InstNewObject 的 varTypes 检查，指向 tensor() 内建）。
  守卫 `tests/class/test_class_tensor_member_const_init.al`——坏脚本无法存活于守卫自身
  编译单元，父进程写临时文件、子解释器运行、断言 AL2001 文案出现且成功标记缺席；
  class 58/58 ×3 轮全绿。
- **#277 → resolved（2026-11-25 Windows 实机验收）**：Windows rename/removeFile 独占
  打开探测身份重戳（f0c3984f0）实机验收通过——`test_fs_sharing_violation_identity.al`
  三轮全绿，fs 类目 34/34 ×3 轮全绿。11-20 实机验证重开的断言门槛（rename-over-open
  报 FileInUseError）关闭。
- **#319 → resolved（2026-11-25 Windows 实机验收 + 守卫极性修正）**：write 计数契约实机
  实测通过（空载荷 0 / "a\0bc" 4 / 尾 NUL 2）；wait 生命周期面维持 fixture 可移植性定性。
  守卫 `test_pty_write_str_nul.al` 首轮三轮全红暴露 **fixture kill 后备极性写反**——
  `if !sh.poll()` 只在子进程已死时 kill（poll() 语义 true=存活），Windows 上 `exit\r\n`
  命中 ConPTY 输入丢失面（#134 家族）→ cmd 存活 → 后备不触发 → wait() INFINITE 挂死
  （阻塞 native 不可抢占，watchdog 击杀）；POSIX exit 总能落地故从未暴露。极性修正后
  Windows 5/5 直跑 + POSIX 复验通过。pty 类目残余问题：conpty_repaint 2/3 红为 #134 已定性
  OS 面（守卫 Windows 保持红态），wait_coro/rawmode_off_on_cycle 各 1/3 红为已知计时
  抖动族，按既有面记录。
- **#295 → resolved（2026-11-25 前置能力补齐后解锁）**：list 下标录制封条解除——双后端
  int/float 加载路径补重放期边界守卫（元素地址 vs vector end 指针，无符号比较同捕负索引
  回绕），并修复历史 float-load deopt SEGV 真身（arm64 类型守卫的 imm 比较 scratch 毁掉
  X16 地址寄存器，`ldr d1,[x16]` 解引用立即数；lldb 反汇编实证，地址改由死 index 寄存器
  承载）。守卫 tests/jit/test_list_subscript_record.al 五形态全链路 + 双标记；jit 类目
  67/67 ×3 双架构（arm64/x86_64）全绿。
- **#268 → resolved（2026-11-25 收尾轮）**：容器 churn 未回收驻留现象全形态证伪——rcAudit 增
  AL_RC_AUDIT_ACCT 已入账样本持有面点名后，大字典 churn（rc/cycle/并行）清空排队的窗口期内记账记录
  unaccounted=0，ACCT 点名全部 rc=1 dict 为合法持有（wrapper 边 / pending-pin / 根槽）；
  字面量 churn（int/对象值 18 万次构造）零未回收驻留；"rc 最低点 > full 最低点"重定性为 GCSTATS
  采样时点假象（同点位下 full 因 keep-stamp + 宽限轮次反而未回收驻留更多）；IntrConv/temp-root
  misfire 假设证伪（出生 pin 三清除路径配对原子，11-13 的"无可枚举持有者"系根枚举面
  后续补齐前的观测盲区）。遗留观测面：主帧自指 heapFrame rc=3/exp=2 校准信号（审计
  自身协调器面系统偏移，非真实悬空）。
- **#221 → resolved（2026-11-25 定论）**：FULL 门 EndSweep deferred-destroy UAF 按工单
  完成判据定论——方向 1 硬化合入（DeferFree 捕获槽位 generation，EndSweep drain 逐条
  比对失配即跳过，与候选缓冲 ABA 防御同款，[DRAINDBG] 增 stale 桶观测；不依赖 MemDebug），
  macOS ASan 8/8 + Linux x86_64 ASan 8/8（第二平台首会话，http 裁剪工作树）零复现，
  累计 0/62（原面 ~15% 下 P≈1e-5）判面消亡。
- **#292 → resolved（2026-11-25 收尾）**：超时族 8 项 11-23 已转绿（72/72 零超时）后，
  剩余开放面当日闭合——mem_suite 慢构建预算面同口径复测 **29/29 全绿**
  （deep_return_forest / intern_key_escape 均 PASS、live 包络有界），全程 SWEEPKEEP
  零行（「mark roots 之外的持有者岛」成片不收敛面在 mem_suite 形态亦消失）；方向②
  （持有链记账汇合）由 #268 收尾轮实质完成，方向①（降级判死）对现存形态失去作用对象，
  keep 恒真语义维持原设计。
- **#295 收尾（2026-11-25）**：双下标同实体形态的合并 trace 寄存器复用崩坏以录制器
  消重收尾（subscriptOperandRefs_，复用即弃录退解释器，语义无损）；ASan 构建
  jit+class+cache 131/131 ×3 + gc 七模式轮全绿。

## 2026-11-25 审计方复现批（Tide 下游告警移交 · eventloop 诊断误报定性）

- **#323 → open（当日登记，红态守卫 `e5fed333` 随单写入仓库）**：macOS kqueue 分支把
  「one-shot 定时器已触发 × DelTimer 取消同批竞争」误报为 ERROR "one-shot wakeup
  LOST (timer bookkeeping bug)"——回收点无法区分预期孤儿事件（唤醒已由会合/超时臂
  送达）与真记账缺陷；下游 Tide --web ~2 行/700ms、本仓 8s 窗口 1,054–1,762 行，
  实测消息账目全平等（无真实丢失）。守卫
  `tests/coroutine/test_co_kqueue_timer_orphan.al`（+ `_churn.al` fixture）当前预期
  失败；修复方向（expectedOrphans 分类记账，改动限 `__APPLE__` 臂）附单，待开发方处置。
- **#323 → tofix（2026-11-25 开发方当日修复）**：eventloop macOS 分支 expectedOrphans
  分类记账合入——`DelTimer` 的 EV_DELETE 得 ENOENT 且条目从 `timers` 摘除、以及
  deadline 后备先删挡不住已入队事件两处记录 ident,两个回收点同临界段消费记录并降级
  debug;未记录孤儿保留 ERROR(double-remove 仍可检出);改动限 `__APPLE__` 路径,
  上限 4096 防御帽。守卫 `tests/coroutine/test_co_kqueue_timer_orphan.al` 转绿 ×3
  （修复前同负载 3/3 必红,1,054–1,762 行/8s）;fixture 边界加固为
  `recv + leftover == sent` 严格账目;聚焦验证 coroutine、eventloop 全绿。详见
  `tofix_issue_323.md`,待审计方回归验收。**2026-11-25 审计方回归验收通过 → resolved**：
  守卫直跑 3/3 rc=0；`--fresh --only coroutine,eventloop` 聚焦验证 179/179 × 4 轮
  零失败；expectedOrphans 锁内配对与上限 fail-noisy 设计审读通过；档案已按协议
  重命名 `tofix_issue_323_resolved.md`。

## 2026-11-25 审计轮（11-23..11-25 修复批次全量审计 + 台账归一）

- 报告：`reviews/audit_report_20261125.md`（批次审读记录、验收证据、过程审计）。
- **#323 → resolved**（见上节验收记录）。
- **新立 #324–#331 八张**（高危三：JIT 下标寄存器污染错编、finalizer 队列伙伴死引用
  必崩、`--permission --no-eval` 能力门 fail-open；5 枚 RED 守卫随单写入仓库：jit 1、
  gc 1、cli 3）。其中 #324/#325/#326 为**修复批次自身引入的回归面**，开发方守卫盲区
  同源：只测常量/单面形态。
- **开发方自验收单复核**：#301/#303/#304（守卫直跑复验绿，判 resolved 成立，但流程
  违规记入报告 §4.1）；#295（resolved 当日窗口含 #324 高危面——面转 #324 处置）；
  #293 fixed 批引入 #325（转单处置）。
- **台账归一**：主表补齐 #300–#323 缺行（24 行）+ 本轮 8 行；#307 注记编号空洞；
  #306 tofix 档案与 #301/#303/#304 验收档案补建随开发方下一批。
- **卫生移交**：`capability_scan.cc:146` `(void)bound;` 违硬规；SPEC_en 缺 AL_OPTIONS
  段；`test_co_kqueue_timer_orphan_churn.al` 被套件全平台独立收集（建议 SKIP 门或
  改名）；观察项 O-1（stdout 审计环无条件锁成本）/O-2（AL_OPTIONS 子进程洗除 vs
  提交说明措辞）/O-3（DiagRound consumed 哨兵复用活枚举值）。
- 验证：coroutine,eventloop 179/179×4；jit,gc,cli 聚焦六轮 147×3+73×3，失败集合
  与 5 枚新 RED 守卫精确一致（#325 六轮恒定红），零意外失败（报告 §5）。
- 远端（Linux）复验腿：#323 SKIP 臂实测 rc=0；#324/#325 的 x86_64 腿被宿主环境
  阻塞（libssl-dev 消失、全量 configure 断裂，与 #320 漂移记录同源；该 build 目录
  本次尝试前已无 makefile，既有 11-24 二进制未受损），顺延补验并录入两单。
  过程发现 O-4：开发方 11-25 两处跨平台证据（#221 裁剪工作树、#295 双架构载体未注）
  不满足独立复现纪律，要求后续记录工作树形态与构建命令（报告 §6）。

## 2026-11-30 全库审计开票（#344–#417，74 单）

- **报告**：`../audit_report_20261130.md`（基线 `ff4168ad`）。方法：20 领域并行子代理逐行读码 + 最高危结论直读复核，约 230 项发现归并为 74 单（家族票内含逐项清单与复现要点）。
- **状态**：一律 `tofix（读码发现，待探针复现与修复）`；修复阶段逐条探针，无法复现的转 resolved 并附证据。
- **阶段映射**：P0 #344–#351（本次开发批提交缺陷 + 守卫强化）；P1 #352–#389；P3 #390–#398；P4 #399–#401；P2 #402–#411；P5 #412–#417。
- **审计期间上游已解决**：#343/`ff4168ad`（fs.stat 小数秒，对应本次发现 L1）。
- **台账补行（2026-12-06 全量对账补录）**：#418–#430 为 2026-11-30..12-03 期间登记（JIT/GC/socket/lsp/sysmon/coro 批次）但漏录本表，现按编号补入 #417 与 #431 之间；#113/#116/#238/#263–#292/#334–#342 同批补入各自邻段。

| # | 风险 | 一句话 |
|---|---|---|
| 344 | 高 | 新增 fs 守卫 Windows 分支调用不存在的 os.getenv，且 BASE=%TEMP% 会被 removeTree |
| 345 | 高 | copyTree 配额预检与拷贝共享 visited：无环链接误报 ELOOP、菱形链接被拒、错误归因错 |
| 346 | 高 | 链接根守卫按原始拼写探测：~/link、link/、link/. 绕过守卫删/复制链接目标 |
| 347 | 中 | os.chDir/chmod 门控展开 ~ 而实现用字面路径（判定与执行不一致） |
| 348 | 低 | 信号 audit 模式一调用两条事件行（边界 + 模块内各一条） |
| 349 | 高 | copyFile 同文件仅字符串比较：硬链接截断共享 inode 假成功 |
| 350 | 中 | ABI 删成员/重排而版本保持 1 与 SPEC 条款矛盾（裁决：改文字契约为字节一致 vendored 头） |
| 351 | 中 | 守卫强度强化 11 项（G1–G11：断言不钉住修复契约） |
| 352 | 致命 | fs 路径参数含 NUL 静默截断：删除/写入作用于前缀路径（全接口） |
| 353 | 致命 | os.kill pid 截断 32 位传内核：2^32→杀进程组、2^32-1→广播；pid 0 未拒 |
| 354 | 高 | popen/spawn/pty 输出 NUL 截断；system/setEnv/argv 参数 NUL 截断 |
| 355 | 高 | copyFile 忽略 fclose(dst) 失败（截断假成功）；copyTree 文件源先建目标再失败 |
| 356 | 高 | 原生持有引用泄漏/UAF：fs.walk 不释放、findIter 共享 retain、locals 泄漏、迭代器漏注销 |
| 357 | 致命 | array 维度乘积溢出：eye(2^32) 构造即越界写；zeros 族 shape/存储失配 |
| 358 | 高 | arange 无上限 + double→size_t UB + 不查配额；构造/apply 抛出泄漏 |
| 359 | 致命 | list.slice/下标切片步长溢出 → 越界读崩溃 |
| 360 | 高 | 容器遍历期间回调修改容器 → UAF/死循环（map/filter/reduce/for-in） |
| 361 | 高 | GC：native __finalize 内复活对象仍被级联释放（UAF） |
| 362 | 高 | GC：native __finalize 抛异常卡死屏障、回收永久停摆 |
| 363 | 高 | EnsureNativeModuleLoaded 缓存命中无条件 GcUnref：第二次按需加载释放命名空间 |
| 364 | 高 | 原生方法调用后 namespaceObj 不还原：后续命名空间调用 UAF/错挂 |
| 365 | 高 | 模块 API 所有权：CallModuleFunction 消费调用者参数、转换不查 freed 集、FreeFunction 双释放 |
| 366 | 中 | DictIter 忽略停止；Dict/Set 遍历与 attrs 读写无锁；负 argc；注册空名 |
| 367 | 高 | JIT：内联方法体 int 加/减/乘编成除法；traced 构造器忽略实参 |
| 368 | 高 | JIT：trace 内 park 破坏帧；异常重放双份副作用；fallback 丢默认参数 |
| 369 | 中 | JIT 守卫缺失家族（IR_VOID 翻类型/属性全局 store 忽略状态/下标寄存器污染/零除重放/调试面/孤儿 trace） |
| 370 | 高 | 类型特化局部运算信任注解：/= 后 IncLocalInt 读位垃圾；float 变体读出 NaN |
| 371 | 中 | StoreAttrImm 越界静默丢弃 + 漏 GC 注记（循环不可回收）；LoadAttrImm 异常类型不一致 |
| 372 | 高 | BinaryAddReturn 不关 upvalue（UAF）；LoadLocalReturn 模块级不停机；融合 return 跳过类型检查 |
| 373 | 高 | 比较语义三处不一致（融合字符串长度优先/LocalLocal bool bytes 恒 false/基础同 tag 恒 true） |
| 374 | 高 | finally 处理器泄漏家族（catch 路径 exit 不弹/finally 内 throw 双执行/外层重处理/兄弟互捕/graph 边界） |
| 375 | 中 | TailCallSelf 省略默认参数未初始化 + 无递归上限 + 跳过参数校验 |
| 376 | 高 | for-range 单参无类型检查；内置调用打包歧义（sorted(key=) 垃圾槽分发、≥2^20 字面量碰撞） |
| 377 | 致命 | `a : 5` 解引用空 typeName 崩溃 |
| 378 | 高 | 数字紧贴冒号后缀胶水：`5:str` 变字符串、`5:bool` 变 false |
| 379 | 高 | 解析静默接受家族（空模块/残缺 try 丢弃/obj.5 非致命/续行引号盲扫/f-string 错切/空插值） |
| 380 | 中 | 缩进一行只弹一档挂错块；dedent 错档静默；elif 链与嵌套 f-string 无深度守卫 |
| 381 | 高 | 用户函数/类名撞内置名 → 静默死代码（影子集只登记赋值/导入） |
| 382 | 高 | eval 无法 import 源模块；导入模块内 eval 读 A 写入口 |
| 383 | 高 | 导入并发竞态；失败毒化 compilingModules_；仅 .alc 成环无限重执行；大小写双实例；目录劫持；失败 init 泄漏 |
| 384 | 高 | 缓存失效面家族（依赖变更不失效/移动 checkout 旧路径锚/删源执行陈旧码/stdlib 静默失败/非原子写/--code 污染/未引号 rm/无界分配） |
| 385 | 致命 | TLS 主机名从不校验；caBundle 失败静默回退系统信任库 |
| 386 | 高 | 门控绕过家族（userinfo 冒号/大小写不敏感 FS/listen 解析失败回退 0.0.0.0） |
| 387 | 高 | http 二进制 NUL 截断家族；Cookie 头丢失；req path 含 query |
| 388 | 高 | socket 挂死/UAF 家族（recvBytes close 不唤醒/connect 陈旧帧/echo 掐断/端口包装/SIGPIPE） |
| 389 | 中 | resolved（2026-12-03，发现单状态行为准）：三项治理一致性契约在当前 HEAD 全部成立——门控 sys.exit/exit() 退出码直传且旁路用户 catch（探针 rc=2/3 无 CAUGHT 输出）；--no-eval 独门下 eval 拒绝而保护信号 enable 与 fs 写全开；native.load 查询按白名单判定（fs 真/json 假）、--no-native 撤销胜过一切授权且 capability 模块自身同被拒；三项随 P4 capability-scan 重构顺带落定但当时未留守卫，补 tests/cli/test_governance_consistency_contracts.al 三族契约钉住，待审计方验收 |
| 390 | 高 | 信号（disable UAF/回调内 waitSignal 孤儿忙旋/backtrace 非信号安全/SIGURG 假 EINTR） |
| 391 | 中 | channelSelect 破坏挂起发送者 FIFO；截止与已提交交接竞态 |
| 392 | 中 | 事件循环（AddTimer 回滚弹错项/WatchFd 重绑不一致/Windows timers 无锁/饱和跳过池探针） |
| 393 | 中 | **resolved（2026-12-10，`a03f88f4c`）**：失败 spawn 配额回滚、handler spawn 纳入配额、无接收者路径释放编译器压入槽位；协程配额守卫通过 |
| 394 | 中 | **resolved（2026-12-10，`31b981f4b`）**：生成器步进增加重入保护，取消路径绕过 yield 冻结阀；生成器并发与取消守卫通过 |
| 395 | 高 | **resolved（2026-12-10，`aee13ac5e`）**：长时长协程睡眠回退正确传递 `longSecs`，`test_time_long_sleep_fallback.al` 通过 |
| 396 | 高 | **resolved（2026-12-10，`563fe184d` 及同族修复）**：模块共享状态改为线程安全或调用方隔离，模块并发守卫通过 |
| 397 | 高 | **resolved（2026-12-10，`498e001c`）**：spawn 管道设置 close-on-exec，读取路径有界，`os.sleep` 使用定时器；spawn 管道和线程池守卫通过 |
| 398 | 中 | pty（超时截断/wait 弃管 HUP 忽略子进程/尺寸不校验/UTF-8 跨块拆断） |
| 399 | 高 | resolved（2026-12-10，发现单状态行为准）：扫描器缺口已修复（符号导入按解析目标登记真实能力、层级与 stdlib 源模块走完整搜索链传递、裸调用词表补 exit.handler/terminal、词法致命 incomplete 清单 + exit 1、文件 lexer 与运行时 NUL 同判）；守卫 test_capability_scan_gap_family.al 四轮绿；提交 c6d51cbb，待验收 |
| 400 | 中 | resolved（2026-12-30 审计方验收通过；原状态 tofix）：打包家族五形态已修复（SFX 探针前移 + 保留字逐字转发、Windows owner SID 校验 + 提取后属主复检、缓存清理改 tag-hash 全名匹配、AlpaSource.executable + kAlpaAttrExecutable 写入、PackApp 同文件守卫前移）；ut/cli e2e + 守卫三轮绿；提交 b937cdde，待验收（Windows 实机待远端批次） |
| 401 | 低 | resolved（2026-12-10，发现单状态行为准）：CLI 选项家族已修复（缺值吞 flag → 共享边界扫描器检验：无裸值形态报 requires a value、域授权旗标改绑裸值并归一 `--flag=` 使手写/argp 一致；`--code` 代码串后 token 全部转脚本参数（原首位置参数被静默丢弃）；`--` 中段保留为规范已有结论行为不改，守卫锁定）；SPEC udp 目的地用例此前靠误绑偶然通过，夹具绑定主机与探测目的地分离后真实验证 deny 胜出；守卫九臂 + cli/safety/SPEC 聚焦回归全绿，待验收 |
| 402 | 中 | 全局函数越界/溢出（range 回绕/repr 无界递归/iter 越界/assert 零参） |
| 403 | 中 | 容器方法语义（filter 真值分裂/join NUL/sort 忽略比较器/-0.0 哈希违约/同名类键/slice 非整/sum 跳过）。状态：**resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方补齐阻塞项，待审计方验收；此前：2026-12-30 审计方验收不通过）；原记录：开发方已修复，待审计方验收；2026-12-21 开发方补注）**。阻塞项的处理记录见 `reviews/issues/tofix_issue_403_resolved.md`。 |
| 404 | 高 | json 家族（JSONC 尾逗号+注释/jsonc=false 松散/stringify 深度/modify 嵌套重复键/add 缺 value/col 字节/偏移错位/循环泄漏） |
| 405 | 中 | **resolved（2026-12-07 验收：NUL 形态随 ABI 整备闭合——pattern/subject 以（指针，字节长度）对传入 PCRE2，findIter 复制长度保真，编译缓存键含长度，VM 字符串转换改 strLen 权威；守卫 test_re_nul_payloads.al 13 断言全绿，SPEC re 章节补长度语义；六形态全闭）** | re 家族（fullMatch 回溯缺口/零宽字节步进/错误码当无匹配/NUL/flags/group/purge） |
| 406 | 高 | GB18030 尾字节索引差一：126 码点解码错、126 错位、126 被 U+FFFD 吞 |
| 407 | 中 | math（sum/prod/clamp double 精度/lcm 溢出/dict 当空表/pow NaN/seed 截断） |
| 408 | 中 | **resolved（2026-12-07 验收：decode NUL 随 ABI 整备闭合——输出（data, len）长度承载 + VM 转换器 strLen 权威，utf-8/utf-16le/latin-1 NUL 往返无损；守卫 test_codec_nul_roundtrip.al 12 断言全绿，SPEC codec.decode 行改长度承载契约，原文档化截断处置撤销）** | codec UTF 家族（F5-F7 放行/U+FFFD 原始字节/latin-1 编码器/decode NUL） |
| 409 | 中 | str/bytes 方法（for-in O(n²)/find 负 start/eval env NUL 改写/.length 二次错/建议表死名） |
| 410 | 中 | **tofix（六处修复已验收：item 7 NUL 拒绝随 ABI 整备闭合——15 入口 + format 字段 ValueError 拒绝，守卫 test_path_nul_reject.al 18 断言全绿；item 6 Windows 宽路径仍待实机批次）** | path 家族（relative 空串/format 接受容器/非整静默/尾反斜杠/commonPath/Windows 编码/NUL） |
| 411 | 中 | array 语义（matmul 零跳过/inverse 阈值/full 形状/set 错位/linspace 类型/单参 reshape/NaN/T 环岛） |
| 412 | 低 | fs SPEC 对齐家族（errno 缺失/FIFO 读/isLink tilde/isWritable/chmod/错误类型族/truncate 缓冲） |
| 413 | 低 | resolved：os/pty/signal/sys/time/debug/logging 对齐家族已修复（debug 断点每帧行变化门 + hook 异常重抛 + setTrace 帧局部 tracer 含 GC 登记/logging 级别校验 TypeError 与注册名反查 + basicConfig 关闭旧 handler/StartBackend 文件态标志修重试假成功/sys.frame int64 域与 exit 非 int TypeError 与 processMemory 32 位域与 sys.path 四项真实顺序含新 ABI 尾槽位 GetEntryDirectory/time 严格 arity 与 NaN-inf ValueError 与 waitSignal 32 位上界/os isatty 32 位域与 chDir-chmod-hostname 挂 .errno/signal SIGUSR1-2 运行时保留与 enableSignals 两遍原子化与按信号解锁与 Windows Ctrl+C 未启用不吞）；SPEC zh-en 九处同步含治理门控段（protected 断言由文件名虚过改为异常类断言）；守卫十一个新增或扩展转绿，聚焦回归八类四轮全绿（180/152/151/12） |
| 414 | 低 | **resolved（2026-12-07 P5 批次：12 项逐条处置——端口/URL scheme/HEAD CL/禁自动重发/超时值域+TimeoutError 分类/头 CR-LF/TLS 形参严格类型/staticFile MIME+常规文件门/recv 族 kind TypeError/accept CLOEXEC+udp 无 REUSEADDR/嵌套 park 泄漏/body U+FFFD+服务器 503·413 限流；连接期 10s cap 为 vendor 约束记录在案；守卫 10 张，`--only http,socket --with-suites` 四轮全绿）** | socket/http 对齐家族（端口/URL 边界/HEAD/重发/超时/头注入/静默丢参/资源上限） |
| 415 | 低 | resolved：内置函数对齐家族已修复（eval/exec code 驻留复用终止无界增长/hex-oct-bin-format 一次性字符串/enumerate-zip-map 按 SPEC 懒化且 map 多列表/input 十进制与空行空串/readLine 字符串提示符/exit 非整 TypeError/format 先量长渲染/repr-str-fstr 统一最短往返浮点/fstr 渲染补齐类型/chr 拒代理区/sorted 与 sort 比较器统一 slot_order.h）；SPEC zh-en 五处同步；守卫九个转绿，聚焦回归四轮 271/275（唯一红为预先存在的取消窗口缺陷 #433） |
| 416 | 低 | resolved：编译器/注解对齐家族已修复（返回注解复用参数同款校验/推断覆盖 Unary 与数值二元/kw 聚合与 void 默认值识别对齐 HasArgDefault/CallMethodImm 与 kw 打包位宽编译守卫/0b-0o 常量去重/dict 重复常量键与模块顶层 return 编译拒绝/注解信任面定论静态查推断可得表达式）；SPEC §3.3.5/§11.1/§13.1 zh-en 同步；守卫七个（type_annot×4、functions、module、dict）转绿，聚焦回归三轮全绿 |
| 417 | 低 | resolved：文档/测试卫生家族已修复（SPEC ABI 计数 78→73 + 门控路径 tilde 语义补录、六处陈旧注释改现行接口、扫描清单字段名笔误、5 个游离探针删除、4 个 list 测试迁位、token 命名表缺逗号越界读修复、建议表死名清理、TryEnter 注释勘误；.expected 甄别已存在）；守卫 tests/ut/token_names/ + tests/ut/method_names/ 转绿，聚焦回归三轮全绿 |
| 418 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-22 开发方修复完成，待审计方验收）**：GC stress 轮环境下 walk 产出元组的子对象在退出普查里被判为单成员 island——触发条件重新定界为低 GC 阈值；根因是退出时延迟的数据子对象引用只排空一次，级联出的下一层条目留在普查之前；修复为退出时循环排空到两条推迟管线为空，守卫普查臂解除 stress 跳过并新增深嵌套列表守卫（修复记录见 reviews/issues/tofix_issue_418.md） |
| 419 | 低 | resolved：未观察故障的即时打印对无位置故障输出 "文件:0:0"，与 ReportError 的 line≤0 约定不一致；MarkUnobservedFault 即时打印复用该约定修复；守卫 tests/ut/unobserved_fault_format/ |
| 420 | 高 | resolved：M:N 并行下 native 终结器内联执行引发锁序反转（VM 线程持全局锁取容器锁、worker 持容器锁取全局锁，互等至 watchdog abort，宿主长连接应用必现挂死）；并行锁启用时终结器改为排队到终结器 drain，在无锁安全点完成派发；守卫 tests/socket/test_socket_finalize_mn_parallel_store.al |
| 421 | 中 | resolved：第二个 tcpListen 触发 `__finalize` 重复注册抛错（RegisterListenerContainer 假设幂等，ABI 实际拒绝重复，fire-and-forget 多监听场景不可用）；注册收尾到首次建 registry 时；守卫 tests/socket/test_handle_container_semantics.al |
| 422 | 高 | resolved：编译调用路径的裸 slot 结果带 kTagObject 标签流入对象指针消费点（解引用 0xFFF1 前缀垃圾地址，字段实测确定性 SIGSEGV）；对象指针操作数在装载点统一剥 tag；守卫 tests/jit/test_jit_method_object_return_tag.al |
| 423 | 中 | open（2026-12-07 复核无变化，待宿主 soak）：宿主应用 SIGBUS 于 GcNew<Object>，slab freelist 疑似被踩（单次观测、低频；崩点是读者不是写入者，真实破坏源未知）；诊断证据与 soak 计划内嵌票据，需宿主长跑复测 |
| 424 | 中 | resolved：x86_64 后端未同步 #422 的原始引用掩码（回退调用结果作为接收者/属性对象直接解引用，Linux/Windows x86_64 宿主链式调用落 0xFFF1 前缀地址 SIGSEGV）；五个原始引用消费位点统一经 StageObjectArg 装载并剥 kPtrMask；守卫同 #422，x86 实机 jit 类别回归 |
| 425 | 高 | resolved：x86_64 构造 pin 释放调用游离于全量寄存器保存纪律之外，摧毁活跃 IR 值（跟踪构造对象的内联方法读取结果被 helper 内部残留寄存器值替换，静默错误结果无崩溃）；pin 释放纳入全量寄存器保存纪律（9 push/pop + 保护区实参设置）；守卫 tests/jit/test_jit_inline_arith_ctor.al，arm64 后端不受影响 |
| 426 | 低 | partial（2026-12-07 复核：第 2 项 store 映射已由后续批次闭合，第 1/3 项仍开放）：JIT 覆盖缺口三处（全 int 列表下标/非 this 接收者属性 store/LoadAttr class 翻转重定向）；无正确性问题——不可记录形态一律回退解释器语义正确，仅覆盖率受限 |
| 427 | 高 | resolved：void 赋值后声明属性读取穿到 attrs hash 陈旧快照（inline cache 不缓存 void 槽，跨事件读取到历史状态且陈旧对象可继续参与读写）；全部读取面统一为"声明属性的权威值在 flat 槽，void 是合法属性值"，守卫测试全轮转绿 |
| 428 | 中 | resolved：看门狗 quiescent 检查误杀 native 阻塞协程（合法长驻进程——http 服务器等——无 AL_VM_WATCHDOG=off 保护时空闲 30 秒被以"挂死"名义 abort）；修复提交随本票落库 |
| 429 | 中 | resolved：悬空成员访问的硬错误破坏 lsp 补全（用户正在输入 `this.`、`obj.` 的文档是编辑常态，解析硬错误恢复丢弃整条语句，包围 class/function 的行区间塌缩，成员补全退化为全局列表）；修复提交随本票落库 |
| 430 | 高 | resolved：burst spawn 4 个 sleep 协程的"唤醒丢失"定性为守卫侧非原子计数器竞态（运行时唤醒零丢失；COROTRACE 全链路证据 + 无竞态对照实验） |
| 431 | 高 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-04 开发方修复完成，待审计方验收；2027-01-01 开发方补建修复单并复核守卫）**：类继承跨模块反射损坏——继承方法 hasattr 恒 false，entry 脚本子类调用继承方法直接 AttributeError（编译器 stmt_class.cc 跨模块基类块只并入属性、显式跳过方法名，同模块块两者并入；下游覆盖式弹层能力探测失效）。修复 `ad428b407`：跨模块基类处理把父类方法名并入子类方法名集合；HasObjectAttr 在实例属性槽未命中时回退类方法表，与属性读取同一存储。2027-01-01 复核：守卫 `tests/class/test_class_inherit_cross_module_hasattr.al` 通过，`--only class,module,functions --fresh` 三轮各 204/204（修复记录见 reviews/issues/tofix_issue_431_resolved.md） |
| 432 | 中 |resolved（2026-12-19 审计方验收通过）：类方法默认参数已统一常量默认值解析，等待回归验收；原问题为拒绝 void 字面量（`method parameter default must be a literal`），与规范"默认参数值"允许 void 的表格矛盾；模块函数同形合法，方法走更窄的标量路径。回归补遗：统一提交一度使顶层标量默认值（`= 1`/`= ""` 等）落入"非常量表达式"拒绝分支（全量重建 stdlib/logging.al 编译失败暴露），已在常量默认值树构建器补充标量字面量分支修复，八种默认值形态最小复现 + 全量构建 + 聚焦回归（唯一失败为另案 RED 守卫）通过 |
| 433 | 高 | **resolved（2026-12-07 守卫侧根因，运行时零缺陷：燃烧器灾难性回溯正则依赖 #405 修复前的「超限静默无匹配」旧语义，`2659df6d` 后按 SPEC 抛 RegexError，目标协程携带真实 fault 收场；四张守卫燃烧器改 json.parse 大字面量数组 ~100ms 原生段，取消窗口语义零改动，四张全 PASS）** | cancel 窗口竞态守卫族确定性失败——t.wait 对已取消目标抛出 className 为 RegexError 的异常（预期 CancelledError，四张取消窗口守卫全红）；定界为预先存在（7ab86298f 独立构建复现），与 12-06 P5 批次无关 |
| 434 | 中 |resolved（2026-12-19 审计方验收通过）：跨模块继承类的同类内构造误报继承属性缺默认值（继承默认值载体——常量补丁/段拷贝/InheritAttrInit 标记——均在方法编译之后才就绪）；修复在基类合并时于类 Code 提前记录继承默认值（字面量记父类常量、非字面量记 End 占位、裸属性保持拒绝），顺序与命名构造校验消费该记录；一并修复同根因的字面量默认值与同模块孙辈链变种；守卫 tests/class/test_class_inherited_default_literal.al、test_class_inherited_default_chain.al 加工单守卫三张全绿，聚焦回归 class 双轮 67/67，2026-12-19 审计方验收通过 |
| 435 | 中 |resolved（2026-12-19 审计方验收通过）：模块级 for-in 元素名为内置函数时循环体读取解析到内置函数而非元素（InitIntrinsicSymbols 预登记内置槽位，CompileFor 复用槽位分支不登记 moduleScopeShadowedIntrinsics_，循环体读取经 CompileName/CompileCall 的 LoadIntrin 快路绕过帧槽位；赋值/import/函数类定义三个绑定站点均登记，循环为唯一遗漏）；修复=模块级循环在迭代器表达式物化后、循环体前登记内置名遮蔽（generic 与 range(N) 特化两路径各自对齐，登记点在迭代器编译后保住 `for sorted : sorted(xs)` 类循环前快照读内置的语义），登记永久生效与模块级赋值/import 遮蔽一致，循环后保留最后一次迭代值；守卫 tests/control_flow/test_for_intrinsic_name_binding.al 十四场景转绿 + 新增 import 内置槽位复用交互守卫 tests/module/test_import_intrinsic_forloop_restore.al，SPEC §7.5.8 与 for-in 注记 zh-en 同步 + 两张 SPEC 守卫补齐；聚焦回归 control_flow/module/builtin/functions 双轮 200/203（唯一失败为三张预存在红，A/B 定界另登记 437/438），2026-12-19 审计方验收通过 |
| 436 | 高 | resolved：input() 真实 stdin EOF 返回空串已修复（read-until-void 循环无限自旋挂死；根因为空行语义改造后两条真实 stdin 读取路径在剥换行后才判空，EOF 与空行坍缩同形；改为先判原始长度，零字节映射 void，与 readLine keep-terminator 契约对齐）；守卫 tests/os/test_os_spawn_pipes.al 形状 5 转绿，tests/io/test_stdin_devnull_eof.al 与 test_feedInput.al 保持全绿 |
| 437 | 中 | **resolved（2026-12-07 审计方处置：骨架语义已被规范废除，两张守卫删除，拒绝面由既有 module return reject 守卫覆盖；module/control_flow 聚焦回归 78/78 三轮全绿）** | 两张模块级 return 守卫与 5256df633 引入的"顶层 return 编译拒绝"语义相悖；规范与实现一致拒绝，提交时漏改旧守卫；A/B 定界为预存在 |
| 438 | 低-中 | **resolved（2026-12-07 审计方处置：fixture 断言改为规范组合——实测 sys.path[0] 入口目录、[1]/[2] 注入项、空条目跳过，运行时与规范一致；遮蔽序断言保留；守卫 PASS + 聚焦回归 78/78 三轮全绿）** | AL_MODULE_PATH 多路径守卫 fixture 断言旧序（首个注入项在 sys.path[0]），运行时与现行规范一致，fixture 预期相悖（60d8c5404 引入，2026-11-09）；A/B 定界为预存在 |

| 439 | 低 | **resolved（2026-12-10，`869f525af`）**：`isinstance` 第二参数为字符串时抛出 `TypeError`，不再按名称查表；`tests/builtin/test_builtin_arity_matrix.al` 新增拒绝守卫，合法类型描述符形态保持通过 |

| 440 | 中 | **resolved（2026-12-07 ABI 验证轮 ASan 构建发现：PopFrame 失败导入分支先 GcUnref 后读 className，帧持末引用时 rc 归零即释放，读落已释放 slab；修复=快照 className 后再入集，ASan 守卫完整通过 + module,codec 聚焦回归全绿；pre-existing 于 ad564010e，release 视角潜伏）** | VM 失败导入路径释放后读（use-after-poison），ASan 必现中止、release 潜伏 |
| 441 | 高 | **resolved（2026-12-10 审计方验收；此前台账缺行，2026-12-16 补齐）：JIT 方法调用保留局部字符串实参的标签——记录器把局部字符串 target 读成裸指针，CALL_METHOD_RUNTIME 机器码给裸指针加对象标签，Find 收到的参数无法与节点字符串标识匹配，热循环结束后递归查找的对象结果变 void；守卫 tests/jit/test_jit_recursive_lookup_loop_result.al** |
| 442 | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方补齐阻塞项，待审计方验收；此前：2026-12-30 审计方验收不通过）**：方法形 __finalize 复活对象的二次死——守卫按 SPEC §17.1.2（终结器每次生命周期至多运行一次，复活后第二次死亡直接析构）更正断言；复活对象滞留到 teardown 的成因是终结器帧弹出后残留的 self 槽位，RunMethodFinalizer 现在清理其帧之上的残留（修复记录见 reviews/issues/tofix_issue_442_resolved.md）阻塞项的处理记录见 `reviews/issues/tofix_issue_442_resolved.md`。 |

| 443 | 高 | **resolved（2026-12-08 会话内修复：真实缺陷点=resolveDeadlineCases 发送分支 erase 后读 it->consumed 的迭代器失效解引用（ASan container-overflow 3/3 确定性、list 即真 UAF），deadline 计时器唤醒+条目未消费路径必经；修复=erase 前快照 closedByClose/consumed 两布尔，全文件其余 erase 站点复核无同类模式；验证=测试直跑 5/5 绿 + coroutine 聚焦双轮 185/185，coroutine 类回归门恢复；票据原嫌疑（跨线程条目票据）经全站点复核证伪，加固项保留）** | channelSelect waiter 陈旧解引用 | 2026-12-08 | tests/coroutine/test_channel_select_fifo_deadline.al；单据 issue_443 |

| 444 | 高 | **resolved（2026-12-10，`00c657250`）**：Linux libstdc++ 快速异常传输的 `std::string` 移动赋值交换旧缓冲区，`longjmp` 跳过局部 `Exception` 析构，导致每次投掷约 30B 的 message buffer 泄漏；修复为暂存前用作用域内空 Exception 交换并析构旧记录。Valgrind 3 次投掷 63B/2 blocks → 0；约 140k 次投掷 4,138,603B/139,939 blocks → 40B/1 block（剩余为 `InstDefineClass` 一次性元数据分配）；Linux `exception_churn`/`exception_rethrow` PASS，Linux 守卫转绿，macOS 异常守卫和 Windows gc/coroutine/functions 聚焦四轮全绿。GC stress 下的预算边际测试在修复前后 A/B 一致，不属于本单 |

| 445 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-22 开发方修复完成，待审计方验收）**：M:N stress 下 RunCoroSlice 写入 GC-poisoned 槽内存——test_co_anonymous_forms 在 stress 环境 1/3～1/5 偶发 ASan use-after-poison（WRITE 8 到收集器 quarantine 毒化槽，故障落测试 PASS 后的 teardown/续跑段，MnWorkerLoop→RunCoroSlice）；根因=重复队列条目被另一 worker 弹出后 FinishCoro 提前释放 DONE 路径仍在写的帧，修复=HeapFrame::sliceFinishing 窗口旗标让 FinishCoro 让路（mnParallel_ 门控）；复现循环 30 次零中止，Release coroutine+gc 1522/1522；ASan 模式既有失败面另立观察项（与 #418 的 teardown 清理遗漏同环境族，修复单见 tofix_issue_445.md） |

| 446 | 中 | **resolved（2026-12-10，`b72e22ca5`）**：解析前将字符串中的 `\\u0000` 转换为项目层私有区标记，cJSON 完成语法解析后恢复嵌入 NUL，并按长度创建字符串；对象键使用同一路径；vendor 保持只读。守卫 `tests/json/test_json_nul_roundtrip.al` 与 JSON 聚焦套件通过 |

| 447 | 中 | **resolved（2026-12-09 会话内修复：写停放面孔=池线程阻塞 write() 跨 slave 挂起在 Linux 内核不返回、cancelFlag 无法运行——池写改非阻塞翻转 + PtyPollCancellable 100ms POLLOUT 切片（取消旗标切片间生效、EAGAIN 重轮询）+ 写完恢复阻塞模式；闲置 CPU 面孔=背压子进程对满缓冲的重试成本（平台相关数个百分点，真自旋读 50%+），守卫阈值按平台收紧保留 AL_BP_CPU_MAX 覆盖；验证=Linux test_pty_write_no_reader 2.0s 收敛 + pty+lsp 56×3 全绿 + Linux 全量终判 pty 零失败）** | Linux 宿主 pty 写停放路径自旋/挂起 | 2026-12-08 | tests/pty/test_pty_backpressure_idle_cpu.al、test_pty_write_no_reader.al；单据 issue_447（开发方注 2026-12-21：票据与台账都写 resolved，但没有验收记录，也没有 tofix 文件，请审计方确认） |

| 448 | 高 | **resolved（2026-12-19 台账归一：本行是 #480 同缺陷的误编号行，缺陷已随 #480 修复并于 12-19 审计验收；socket 上下文跨线程字段原子化 + 停靠登记 release/acquire）。开发方复探：当前树 macOS 直跑 20 次 + 单 worker 20 次 + 强制并行 10 次 + stress 10 次，共 40 次 rc=0 零失败、无新崩溃报告**：socket close 与停放唤醒竞态偶发 SIGABRT（macOS 直跑约 1/4 崩溃，跨轮不一致竞态特征）；原定验收判据（macOS 连续 20 次直跑无崩溃）已满足，Linux TSan 判据随批 1 bundle 验证轮补跑 |

| 449 | 高 | **resolved（2026-12-08 会话内修复：在途初始化追踪+等待者停车——InstImportModule 在 registry 命中、缓存未写且 pending>0 时登记 waiter 停车（必须含 pending 检查：静态导入引导期预注册，首个导入 pending=0 无条件停车即死锁），模块体帧退役三点+失败分支统一 RetireModuleInit 唤醒，等待者重执行导入落缓存或报错；停车前自行回卷 pc（retryPc 仅诊断，普通指令 yield 无人代回卷）；主上下文命中在途窗口抛 RuntimeError 同阻塞 send 契约；验证=identity 探针 5× 单实例 + 六形状语义不变 + 守卫 test_module_concurrent_import.al 5× 绿 + 六类目聚焦双轮 379/380（唯一失败为 stdin-cancel 预存在 flake 另案））** | 函数内 import 在两个协程执行同一导入点时重复初始化模块 | 2026-12-08 | tests/module/test_module_concurrent_import.al；单据 issue_449 |

| 450 | 中 | **resolved（2026-12-09 会话内修复：适配层总预算定时器——http.get 停放期间事件环按 timeout 挂一次性定时器，先到以 TimeoutError(.timeoutSec) 恢复；worker 迟到投递见 resolved 丢弃并回收上下文（定时器路径 deferredFree，双投递 UAF 已闭）；验证=macOS overall=2s → TimeoutError@2.006s + Windows 定时器 2.007s 切断 + http 60×2 全绿 + Windows http+socket 95-96/96；保留面=e1 的连接阶段预算内核级抢占（Windows 栈 unreachable OSError 3.5s < overall）留 libhv 路径改造，守卫按平台分支记录）** | Windows 下 http 连接阶段截止期不生效 | 2026-12-09 | tests/http/test_http_connect_timeout_class.al；单据 issue_450 |

| 451 | 中 | **resolved（2026-12-10，`77aadf62f`）**：Windows WSAPoll 轮询快照在未持有 `watchersMutex` 时读取并复制 watcher vector，跨 worker 的扩容/删除造成 heap corruption；修复为 watcher 锁内完成计数、容量预留和快照复制，并保留 watcher 变更唤醒。`test_recv_on_peer_reset`、`test_socket_client_main_context`、`test_co_module_race_family` 连续 20 轮共 60 次全绿，失败 0 次 |

| 452 | 高 |resolved（2026-12-19 审计方验收通过）：模块路径导入不参与字节码缓存依赖级联——开发方修复合入（2026-12-09，`tofix_issue_452.md`）：指纹重设计为传递依赖闭包（规范标识+记录路径+内容哈希，编译期闭包记录组装，校验期单一路径哈希比对），同 run 生效；Test 13 转绿，套件 68/68（新增 T15-T23 守卫：传递级联/删槽/重排/字面量默认值/入口不动/标识钉住/原生依赖/多根逃逸标识，全部镜像 .ps1）；聚焦回归 cache+module+class 三轮 157/157 + SPEC 438/438 + UT 全绿；2026-12-19 审计方验收通过 |

| 454 | 中 |resolved（2026-12-19 审计方验收通过）：类属性访问器——开发方实现（2026-12-10，2026-12-12 修订，`tofix_issue_454.md`）：property name [= init] { get {...} set(v) {...} }、隐式背衬槽、构造参数经过 setter 而默认值直写背衬槽、不含自由变量的访问器不占实例槽位、四条写路径和 setattr/原生 SetAttr 的分派、缺少 getter 或 setter 时抛 AttributeError、与 weak 互斥、融合跳过访问器名字、访问器名字集合序列化、LSP 识别 property 成员；SPEC §7.1.3；2026-12-19 审计方验收通过 |

| 455 | 中 |resolved（2026-12-19 审计方验收通过）：循环闭包捕获改为每次迭代新建绑定——开发方实现（2026-12-10，2026-12-12 修订，`tofix_issue_455.md`）：for-in 元素每次迭代新建绑定、闭包捕获当次迭代的绑定（Inst_CloseSlotUpvalue）、元素绑定随循环块失效、while 计数变量保持共享、块作用域（块内新建的名字在块结束时失效，对已有外层绑定的赋值更新该绑定）、SPEC §3.4/§5.2.2 重写、约 20 个分类的测试和标准库迁移；2026-12-19 审计方验收通过 |

| 456 | 低 | rejected（2026-12-10 需求方确认：现有块形匿名函数已满足下游需要，不实施） |

| 457 | 中 |resolved（2026-12-19 审计方验收通过）：可追踪容器（读写观察）——除 2026-12-14 已交付的验收表路径外，切片语法、`~c`、列表方法 min/max/sum、`empty`、`bool(容器)`、字典 copy/map/filter/reduce/slice/join/merge 源侧、集合 union/intersection/difference/toList/copy/map/filter/join 现已逐元素/逐键触发读取事件；print 与 f-string 渲染、flatten 嵌套子读取按 SPEC §12.4 写明不触发；同日并行会话交付 tofix_issue_482（子容器整数存储下标读取传播）与 tofix_issue_484（模块 API ListLen/ListGet） |

| 458 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 open）**（2026-12-14 需求方验收退回）：模块热重载——开发方已实现 `reload(name)`（`tofix_issue_458_resolved.md`），退回原因：进程内的文件变更通知没有交付（`fs` 无监听函数），见需求单"验收意见"一节；已核对通过的部分见同节；2026-12-19 开发方复核确认该退回前提已不成立（fs.watch 已交付并有三平台端到端用例，合并窗口缺陷经 #521 修复，见 `tofix_issue_458.md` 复核节），待需求方复验 |

| 453 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-19 开发方复探：守卫默认模式直跑、单 worker 5/5、强制并行 3/3 通过，socket 类目聚焦套件零失败，待审计方复核定论）**：manual 监听器连接churn 后间歇性 accept/数据投递饥饿——形状 A=accept 交付后 tcpRecv 8s 无数据（守卫上下文 3/3）、形状 B=先入队连接后 park 的 tcpAccept 永不交付（隔离 1/3）；隔离无 churn 三连通过，判定上下文相关间歇缺陷；默认 echo 模式不受影响；根因方向=adapter one-delivery-per-park 门与 drain-first 队列的读事件注册/门状态泄漏；守卫侧已按可确定形状收窄 |

- **编号迁移（2026-12-10，撞号修正）**：12-08 socket 守卫批立单与同日 pty 写停放单撞号（两会话独立取号）——`issue_453_manual_listener_event_starvation`（原 `issue_447_manual_listener_event_starvation`，tofix 在办）迁移为 **#453**；#447 归 pty 写停放单（resolved，待审计方验收）不变。取号纪律重申：立单前取两族文件名数字最大值加一，禁用字典序截取；pre-commit 钩子已加重号拦截。
- **编号迁移（2026-12-17，撞号修正）**：full 模式自引用单与同日 eval+reload TSan 单撞号（两条开发线独立取号）——`issue_492_full_mode_self_edge_not_reclaimed`（原 `issue_486_full_mode_self_edge_not_reclaimed`）迁移为 **#492**，其修复记录落盘为 `tofix_issue_492.md`；#486 归 eval+reload TSan 单不变。
- **编号迁移（2026-12-17，撞号修正二）**：被导入模块闭包标识单与同日解析器 AST 池单撞号（上游基线与本会话并行取号）——`issue_506_imported_module_self_reference_closure_identity`（原 `issue_494_imported_module_self_reference_closure_identity`，单内标题当时留作 #n）迁移为 **#506**；#494 归解析器 AST 池单不变。
- **编号空洞（2026-12-16 盘点）**：#174、#175、#307 三个号从未发放（历史号段残留空洞，无对应发现单与修复单）；台账与文件两侧编号其余完全对齐（每张单一行，469 张对 469 行）。取号一律按数字最大值加一，空洞不回填。
- **主流偏离审计批次（2026-12-10 全量审计）**：306 项偏离清单定稿入库（A 类真离群 66 / B 类阵营 153 / C 类文档已有明确规定的刻意设计 87），分组登记为 #459–#474（2026-12-16 由单行拆为逐号行）；整体方法论、逐项细节与设计决定见 `reviews/mainstream_deviation_audit_20261210.md`；#454/#455/#457/#458 已实现并各有 tofix 记录。

| 459 | 高 | resolved（2026-12-21 开发方按甄别结论实现，提交 `866046c60`，守卫直跑通过）——链式比较改编译期报错（含显式括号形式，§4.4.7 警告升级）；跨类型/void 排序返回 false 为 §4.2 明文设计保留；见甄别结论 |
| 460 | 高 | resolved（2026-12-21 开发方按甄别结论实现，提交 `79a4e271e`，守卫直跑通过）——`const x : T` 只声明改为编译期报错（规格自相矛盾：合法写法但永不可写）；不采纳 definite-assignment 方向 |
| 461 | 中 | resolved（2026-12-21，本提交）——`>:` 目标带注解按注解解析、不符抛 ValueError，无注解保持内容推断；数值目标整行字面量（尾部垃圾拒收）、str 目标原样、空行带注解为普通行/无注解仍 EOFError；守卫 tests/io/test_input_typed.al + test_input_typed_mismatch.al + SPEC 镜像 test_io_input.al；input()/>: EOF 形态差异保留 |
| 462 | 中 | resolved（2026-12-21 开发方按甄别结论实现，提交 `705fa5cdd`，守卫直跑通过）——超 int64 字面量静默环绕改编译期报错；下划线分隔符、`5.`/`.5` 不做（现有写法可表达） |
| 463 | 中 | resolved（2026-12-21 开发方按甄别结论实现，提交 `ca176f5ed`，守卫直跑通过）——新增 `math.div(a,b)`（int(a/b) 经 float 超 2^53 不精确）；取整与 % 恒等式对齐，SPEC 先行 |
| 464 | 高 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-21 开发方实现，待审计方验收，见 reviews/issues/tofix_issue_464.md）——类可定义 `__equals(other)`（`__finalize` 同族钩子），`==`/`!=`/unique/成员判断按其结果，未定义保持身份比较；容器 `==` 不改；`__hash` 与字典按值作键本轮不做；配套 #468 |
| 465 | 中 | resolved（2026-12-21 开发方按甄别结论实现，提交 `007445a76`，守卫直跑通过）——`unique()` 改与 `==` 一致（1 与 1.0 合并保留首次出现，§9.7.18 与 §4.2 矛盾统一到 `==`）；类型分级全序排序保留；同级对象地址序实施时核实 |
| 466 | 中 | non-issue（按设计维持）——越界自动扩容填 0、上限 1M 为 §9.4 明文设计，负向越界抛 IndexError 不变 |
| 467 | 中 | non-issue（按设计维持）——裸名内置优先 §7.5.7、DFS MRO §7.9.3 均明文设计；自定义异常经 throw 类实例 + 类型 catch 已满足；嵌套类前向引用有等价写法 |
| 468 | 中 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-21 开发方实现，待审计方验收，见 reviews/issues/tofix_issue_468.md）——同类方法内经同类实例访问私有成员放行（编译期推断类型 + 运行期类链），跨类硬隔离维持 |
| 469 | 中 | non-issue（按设计维持）——d.join/d.slice/同构 map、重复常量键报错、容器禁作键均为 §11/§12 明文自有接口 |
| 470 | 高 | non-issue（按设计维持）——无同步共享 UB 为 §14.5/§14.14 明文（Go 同族声明）；竞态排查用 TSan 构建；检测器登记可选后续；"取消先于派发"子项单独核实 |
| 471 | 中 | non-issue（按设计维持）——裸 yield 让出与 `yield expr` 生成器为 §14.9 明文 ALang 语法设计 |
| 472 | 中 | non-issue（按设计维持）——异常展开释放/正常返回持有为 §14.13.1 明文契约，改任一对称形态都破坏现行契约 |
| 473 | 低 | resolved（2026-12-21 开发方按甄别结论实现，提交 `e320105f8`，守卫直跑通过）——math.isInf/isNaN/isFinite、os.isAtty 别名 + sys.coroId/tid 载 SPEC + strftime 入全小写例外；push/append、ops.*、fstr 不动 |
| 474 | 低 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-21 开发方实现标准库五项，待审计方验收，见 reviews/issues/tofix_issue_474.md）——本轮实施 strptime/mkTime、digest、codec base64/hex、uuid、random；语法类缺口现有写法可满足不做；测试框架等登记待排期 |
| 475 | 中 | open（2026-12-20 进展盘点）：reload 追加的旧代码不回收（约 200 KB/次，SPEC 15.2 钉定限制）——按代回收的两个前置（无引用判定需逐引用面存活扫描含 JIT trace 失效回调；下标复用破坏按 code 下标键控的映射需句柄化/重映射推广）维持 open 为设计项；安全子集（回滚代释放）经评估因同样依赖下标复用机制暂无独立收益，随本单排期（见发现单进展节） |
| 476 | 中 |resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-19 审计方验收不通过：孤儿值派发给普通 recv 后被取消即销毁，见 issue_525_orphan_plain_recv_cancel_loss_20261219.md）：通道改为按送达序号维护孤儿队列，`recv`/`tryRecv`/`channelSelect`/`len` 在缓冲区之前先取孤儿队列，close 后仍可接收；守卫 `tests/coroutine/test_co_channel_select_orphan_order.al` 含确定性孤儿工厂与统计多读者两段，三种调度模式通过；发现单的 ASan 单 worker 压力复验待审计方执行；阻塞子单 #525 已于 2026-12-19 修复（`ChannelDetachParked` 的 recv 分支按送达序号回填孤儿队列，见 reviews/issues/tofix_issue_525.md），本单待随子单重新送验 |
| 477 | 中 |resolved（2026-12-19 审计方验收通过）：`sysmonActive_` 与 `mainCoro_` 改为原子成员（VM 对象在 main 栈上，故 TSan 报"stack of main thread"），切片路径一次原子读出 mainCoro_；TSan 下发现单三张用例各 10 次与 `--only coroutine` 的验收待审计方执行 |
| 478 | 低 |resolved（2026-12-19 审计方验收通过）：JSON 解码与 JSONC 编辑共用互斥解析入口，错误偏移取自该次解析的返回位置。macOS Release 的 JSON 类目和协程模块竞争用例已通过，待 TSan 复验。 |
| 479 | 低 |resolved（2026-12-19 审计方验收通过）：`StableVector` 长度原子发布（release 发布/acquire 读取，退役指针数组不回收以保证进行中的读取），import 与 eval 两个写入方由 `codesAppendMutex_` 串行化（recursive，全局锁序 codesAppend → lazyCache）；InternCodeSymbols 自取追加锁并按 `codeInternStamp_` 跳过符号表未增长的代码，该跳过一度漏掉 eval 符号合并后的入口代码扁平表重建（exec/eval 嵌套用例报 NameError），已恢复合并后重建（增量追加并预留容量防 rehash）；parser 全局 AST 池在 eval/reload 并发编译时报竞争，已改 thread_local；TSan 下 concurrent_import 10/10、race_family 5/5 无报告，eval-reload 组合守卫在 TSan 构建下约半数 SIGSEGV（DefineFunc 操作数被改写为任何路径都不产生的值），已立案 `reviews/issues/issue_486_eval_reload_tsan_definefunc_operand_20261216.md` 跟踪，本票 TSan 验收以该票闭环为准 |
| 480 | 中 |resolved（2026-12-19 审计方验收通过）：原生停靠登记项改为 release 发布、全部解引用扫描点 acquire 读取（含协程 stdout 停靠同形点）；socket 上下文跨线程字段全部原子化（handle/langCoro/langApi/resultInt/resultStr/connectError/firstErrcode/resultStatus/op/timerHandle/cancelled/recvArmed/pendingCount/recvMax），分配改 `new`/`delete`；pendingFds 数组随监听器路径工单处理；TSan 与 ASan 验收待审计方执行 |
| 481 | 低 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-22 开发方加固完成，待审计方验收）**：http 客户端连接失败后释放请求上下文时进程中止（单次观测）——逐项审计排除原前提（calloc 自引入、字段窃取即置空），按防御式收口两个机制面：等待旗标原子化、HttpContextFree freed CAS 一次性守卫 + 字段释放后置空；浸泡探针 tests/handover/http_free_soak/soak.al 本机 200 对连接失败全绿，两台构建主机浸泡待验证轮补记（加固单见 tofix_issue_481.md） |
| 482 | 高 |resolved（2026-12-19 审计方验收通过）：已追踪容器经传播获得观察器的子列表在元素全部为整数时，下标读取不触发读取事件，深层依赖追踪漏记读取；原因是解释器下标读取的快速路径对整数存储的列表不检查已追踪标志，直接登记的列表会被转出整数存储，经传播的子列表不会；修复后已追踪的列表走通用读取路径；macOS arm64 上 list、jit 类目与 SPEC 套件的聚焦回归通过，2026-12-19 审计方验收通过 |
| 483 | 中 |resolved（2026-12-19 审计方验收通过）：容器持有一个闭包、闭包又捕获这个容器时，这个引用环在 full 模式下不回收，列表、字典和类实例均如此（稳定全部残留）；根因定位到 full 模式孤岛判定跳过 callable 槽，经闭包 upvalue 的引用单位不可见，容器被当作外部可达保留，且旧清扫次序的失效 upvalue 重收会在对象释放后解引用；修复后反向图记录经闭包的边、清扫在清槽级联与释放之间重收失效 upvalue，cycle 模式试探删除语义不变；守卫 tests/gc/test_gc_full_closure_cycle_reclaim.al；ASan 内存套件 30/30，gc 与 native_module 聚焦套件通过，2026-12-19 审计方验收通过 |
| 484 | 低 |resolved（2026-12-19 审计方验收通过）：模块 API 的 ListLen 与 ListGet 对已登记观察器的列表不触发读取事件（fs.watch 与 fs.waitChange 这类原生入口读取调用方列表时，依赖追踪看不到），对照的三个迭代入口早已逐元素触发；修复后 ListLen 发一个 #len 事件，ListGet 对范围内下标各发一个事件并向读出的子容器传播观察器；native_module 与 fs 类目聚焦回归通过，2026-12-19 审计方验收通过 |
| 485 | 高 |resolved（2026-12-19 审计方验收通过）：可追踪容器只有下标读取向交出的子容器传播观察器，字典的点号读取、get、values、items 与列表的 for-in、map、filter、reduce、iter/next、reversed、first 交出的子容器不带观察器，之后的读写都不触发事件；修复后所有把元素交给用户代码的读取路径统一经 NotifyContainerElementRead 发读取事件并传播观察器，切片、copy、扫描与渲染的行为不变；字典 reduce 不带初值时第一个条目的读取事件一并补上；macOS arm64 上 list、dict、jit 类目与 SPEC 套件的聚焦回归通过，2026-12-19 审计方验收通过 |
| 486 | 高 | resolved（2026-12-19 审计方验收通过）：根因是 eval 追加路径的发布块在释放 codesAppendMutex_ 之后才做符号合并与操作数重映射，第 4 步的循环上界在锁外重读 codes_.size()，并发写入方（fixture 首次 import/reload 次代/另一条 eval）落在窗口内时范围被拉长到别人的新鲜代码段，把已按其自身基址重映射过的 DefineFunc/CallDirect 操作数再加一次本条 eval 的 baseIdx（实测 5→8，基址对账全部吻合：入口 3 代码、eval base=3、fixture base=4）——不是内存破坏，与 #445/#418 无关；修复后第 3/4 步整体移入追加锁临界区，锁序不变；TSan 下组合守卫 20/20 通过（修复前约 50% SIGSEGV），concurrent_import/eval/eval_complex/race_family 各 5/5；Release 守卫通过 |
| 487 | 高 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方补齐阻塞项，待审计方验收；此前：2026-12-30 审计方验收不通过）；原记录：2026-12-19 审计方验收不通过：环拒绝误伤同名遮蔽与隔层同名形状、匿名形态绕过守卫滞留内存，见 issue_523 与 issue_524）**：嵌套函数在块内按值引用自己、两个嵌套函数互相递归，都会形成闭包强引用环，rc/cycle/full 全部泄漏（rc 实测每个约 126/250 字节）；修复后函数体内按值读取自己的名字编译为 LoadSelf（运行闭包，不捕获外层绑定），嵌套互递归捕获环编译期拒绝并给出环名与替代写法，协程派生与 exit handler 的函数帧补上闭包身份，SPEC §6.5 中英文同步；守卫 tests/SPEC/6_functions/5_nested/test_nested_self_name.al 与 tests/error/ 两个环拒绝用例；聚焦套件通过，待审计方验收；阻塞子单 #523/#524 已于 2026-12-19 处置（捕获时环检测与匿名持有者命名，见 reviews/issues/tofix_issue_523.md 与 tofix_issue_524_resolved.md），本单待随子单重新送验阻塞项的处理记录见 `reviews/issues/tofix_issue_487_resolved.md`。 |
| 488 | 低 |resolved（2026-12-19 审计方验收通过）：upvalue 创建不计入 GC 触发量，已丢弃闭包的捕获值要等下一次回收轮次才释放，而回收轮次只由容器分片分配推动，闭包密集而容器分配稀少的程序捕获值滞留时长不可预期；修复后 upvalue 与其指针数组的分配调用 OnAlloc 计入触发记账，闭包-only 搅动也能推动回收轮次（守卫实测搅动窗口内轮次修复前 0、修复后 2）；守卫 tests/gc/test_gc_upvalue_alloc_trigger.al；gc 与 functions 聚焦套件通过，2026-12-19 审计方验收通过 |
| 489 | 高 | resolved（2026-12-19 审计方验收通过）：位置式方法调用指令（InstCallMethod 两条绑定分支、InstCallMethodImm 两条快路径、InstLoadLocalCallMethodImm、InstCallMethodExplicit）的实参绑定循环按 argsSize 全量写入被调帧 vars，不与 argNames 校验，鸭子类型调用点多传实参时越界写帧槽——ASan 报 container-overflow（Slot 赋值先读旧 tag 的 8 字节），release 构建为静默陈旧槽位写入；AUI 画布基准崩溃点即 DrawFrame 11 实参对 8 形参垫片的签名漂移；修复后按参数上限拒绝并报 method 'X' arguments size(n) should not exceed parameters size(m)，与 CallCode/协程派生/生成器/kw 路径的既有检查对齐；守卫 tests/class/test_class_method_extra_args_reject.al（ASan 构建全绿）；bisect 确认 2026-12-16 竞态修复批的基线即崩溃，非该批引入 |
| 490 | 高 |resolved（2026-12-19 审计方验收通过）：生成器调用族三处缺陷——临时闭包生成器的 upvalue 数组在闭包死后被释放，恢复时读已释放内存（ASan 实证，静默破坏形态）；关键字参数调用的生成器使操作数栈下溢进程中止；生成器自调用在复用帧上内联执行函数体而非返回新生成器对象；修复后生成器帧经 retainedCallable 持有闭包槽、三个调用入口统一走生成器分支、编译器与运行时排除生成器代码的内联形态；守卫 tests/coroutine/test_co_generator_temp_closure.al；ASan 构建复验通过，2026-12-19 审计方验收通过 |
| 491 | 中 |resolved（2026-12-19 审计方验收通过）：崩溃读取的是主协程帧而非 handler 帧——exit(0)/fault 经 SystemExit 打断主 slice，FinishCoro 消费 queuePinned 所有权后主帧 rc 1→0 释放，随后 RunExitHandlers 驱动 handler，其首 slice 模块变量同步经 mainCoro_ 解析 partner 读取已释放帧的 state 原子量（use-after-poison）；release 形态为 handler 截断；修复为 exit-handler 窗口锚装在退出边界（FinishCoro 消费最后单位前对主帧 GcRef + 标志，Run 各路径经 ReleaseExitHandlerAnchor 在 RunExitHandlers 后释放，主协程未完成时 no-op），窗口收窄保证 rcAudit 严格账本合约无例外（初版全脚本锚使 rcAudit 稳定红，收窄后归零）；守卫 `tests/io/test_exit_handler_frame_window.al` 两退出形态全绿，最终聚焦回归 gc+coroutine+io+basic+jit 含套件 7 轮全绿；票据原"handler 帧第四条释放路径"假设已实测纠正 |
| 492 | 中 |resolved（2026-12-19 审计方验收通过）：full 模式对实例属性指回自身的对象不回收，2000 个全部残留，对照形状"列表把自身作为元素"能回收；根因定位到 full 模式孤岛判定构建反向边时丢弃自环边，自引用对象在孤岛内没有内部持有者，被当作外部可达保留；修复后 recordEdge 保留自环边，自引用分量按无外部持有者闭合回收；守卫 tests/gc/test_gc_full_self_edge_reclaim.al；gc 与 native_module 聚焦套件通过，2026-12-19 审计方验收通过 |
| 493 | 低 | **resolved（non-issue，2026-12-18 定性收口）**：试探删除的闭包边规则实测正确（callable+upvalue 双唯一持有时计内部边；全量判定打印 mathDead=1；健康交错整批回收、单环必回收）；批量探针的时序相关残留归属记账列表原始 List 节点的延迟释放链滞留（Object 包装层 + 数据子节点双对象布局，rc=0 + kDestroyDeferredFlag 卡死），已立 #517；SPEC 17.2.3 无需按设计限制改写 |
| 494 | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方在 Linux 构建主机上执行 ASan 判据轮：六个拒绝用例退出码都是 1 且没有 sanitizer 报告，待审计方验收；此前：2026-12-30 审计方本轮未能完成验收；原记录：2026-12-17 开发方修复，待审计方验收）**：Linux 下前端致命路径退出时解析器 AST 池读已释放缓冲（heap-use-after-free，SIGSEGV 破坏拒绝用例的退出码语义，macOS 因退出清理顺序相反未复现）——池改 thread_local 后，主线程 thread_local 向量的析构先于静态清理器跑，清理器遍历已释放缓冲；修复后节点释放收归池对象自身析构（先节点后缓冲，顺序由类型保证），静态清理器删除，worker 线程退出时的池节点泄漏一并解决；Linux ASan 下六个拒绝用例恢复预期退出码 1 且无 UAF，parser/lexer/error/basic/module 聚焦双轮通过 |
| 495 | 中 | resolved（2026-12-30 审计方验收通过；原状态 tofix）：原生模块 C 接口重构为稳定的核心表与领域表：头文件现有 77 个函数指针平铺且无分组，带公开数据字段、两套错误通道、按容器种类拆开的操作入口和不带句柄的事件循环入口；重构后核心表冻结为 41 个入口，事件循环、协程、虚拟机环境、执行治理、调试各成一张表，所有入口和回调以 api 为首参，可失败的入口返回状态码，容器操作统一为通用协议，值在原生调用期间借用；版本号保持 1，下游按新头文件重新编译；按阶段提交，每阶段的回归记录见 reviews/issues/tofix_issue_495.md |
| 496 | 低 | resolved（2026-12-30 审计方验收通过；原状态 tofix）：模块 API 的 ListIter、DictIter、SetIter 交给回调的元素是子容器时不传播观察器，GetAttr 读字典条目时不发读取事件，原生侧只有 ListGet 传播；修复后四个入口统一调用 NotifyContainerElementRead，元素在读取事件之前拷贝，ListIter 改为按下标遍历；守卫 tests/native_module/test_api_probe_container_observe.al；13 个类目加 SPEC 聚焦回归通过，待审计方验收 |
| 500 | 高 |resolved（2026-12-19 审计方验收通过）：rc 不回收环的前提下每种可成环值必须有弱引用方式；实现后函数/闭包（含图与类值）经 callable 侧登记表支持三种弱引用形式，协程句柄、迭代器、弱容器弱侧字符串同步接入，所有闭包环都有 weakref 改写出路；实现记录见 tofix_issue_500.md；盘点表余下仅"张量"一行待 build.sh -r 构建下确认（异常信息经探针定性为不能成环），验收标准见问题单 |
| 501 | 低 |resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-19 审计方验收不通过：反射读取对非 weak 声明属性也解包，四种读取两种答案，见 issue_530_weak_attr_reflection_asymmetry_20261219.md）：getattr、vars 与原生 GetAttr 读 weak 属性返回内部 weakref 持有者而非目标值（实测返回 `<object:weakref>`），点号读取正确，读写不对称；修复后三条反射路径统一过 WeakAttrUnwrap，目标已死返回 void，快照条目按普通容器副本语义延长存活；原生 ABI 表与守卫同步更新；gc、native_module、debug 聚焦回归通过，待审计方验收；阻塞子单 #530 已于 2026-12-19 修复（反射解包按 weak 声明门控，见 reviews/issues/tofix_issue_530.md），本单待随子单重新送验 |
| 502 | 中 |resolved（2026-12-19 审计方验收通过）：JIT 构造路径不包装 weak 属性（JitNewObject 把帧变量直接移入属性槽），解释路径包装；实测确认可达性——跟踪内容器与属性存储会中止记录，编译构造的对象经函数返回值逃逸，修复前 30/30 个返回 holder 强持有 payload，修复后 0/30；JitNewObject 镜像解释路径包装；gc、jit 聚焦回归通过，2026-12-19 审计方验收通过 |
| 503 | 低 |resolved（2026-12-19 审计方验收通过）：debug.setHook 持强引用注册回调但没有注销接口，setHook(void) 抛错；修复后提供 debug.clearHook() 并允许 setHook(void) 清除，旧回调引用随槽赋值释放，清除后钩子不激活；原生 ABI 表头无需改动；debug 类目聚焦回归与 SPEC 契约测试通过，2026-12-19 审计方验收通过 |
| 504 | 中 |resolved（2026-12-19 审计方验收通过）：模块顶层 coScope.run 后作用域对象滞留已定位为 `HandleScopeMethod("run")` 未消费 spawn 压入的协程句柄槽——每次 run() 操作数栈净 +1，接收者副本永久钉在模块帧栈底，作用域连同其子帧不可回收；修复为 spawn 返回后立即弹出该槽，反查工具同批补帧身份与具体持有槽位输出；守卫 `tests/gc/test_gc_coscope_module_frame_release.al` RED→GREEN，聚焦回归 gc+coroutine+jit 含套件全绿 |
| 505 | 低 | non-issue：两项分别结论——用户自建 weakref 作为弱容器值实测自洽（容器按弱侧语义跟踪该对象本身），关闭；复活对象弱引用确认为真实缺陷，拆立 #515 修复（复活后新建弱引用正常、旧弱引用保持失效与主流一致）  |
| 506 | 高 |resolved（2026-12-19 审计方验收通过）：被导入模块的模块级初始化链里函数按名引用自身时加载期抛 RuntimeError（下游 profile→uuid→random 导入链命中）；根因是 1e7b3307c 把按值读自己名字一律编译为 LoadSelf，而模块级函数的该读取回归前是 LoadGlobal 模块绑定读取，且 CallDirect 快路径、关键字实参调用、原生回调、属性持有调用四个帧入口不带闭包身份；修复后 LoadSelf 规则限定嵌套函数（Code 增编译期 isNestedFunction 字段），模块级函数恢复模块绑定读取，四个入口补齐 retainedCallable 锚定；守卫 tests/functions/test_function_self_name_call_paths.al 与 tests/SPEC/6_functions/5_nested/test_module_scope_self_name.al，SPEC §6.5 中英文同步；聚焦套件 363/363 ×2 与 SPEC 453/453 通过，2026-12-19 审计方验收通过 |
| 507 | 高 |resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-19 审计方验收不通过：150ms 合并窗口永久丢弃窗口内最后一次写入且未入 SPEC，见 issue_521_fs_watch_merge_window_data_loss_20261219.md）：fs.watch 背靠背两目录各写一个文件时第二个路径被第一个路径的重复通知遮蔽——Linux/Windows 一次 writeFile 扇出多条同路径 OS 通知（inotify CREATE/MODIFY/CLOSE_WRITE；ReadDirectoryChangesW ADDED+MODIFIED），第一条交付等待者后尾部重复落 pendingPaths（合并守卫只比 back()），下一次 waitChange 按 watchIds 顺序取到陈旧重复，跨目录配对断言失败（macOS 快照差分一次写只报一次所以通过）；修复后 WatchEntry.recentReports 记录每路径最近报告时刻，150ms 合并窗口内的重复通知在投递/入队前丢弃，锚点只在真实报告时刷新；守卫 tests/fs/test_fs_watch_multi.al；macOS fs 类目 51/51，Linux/Windows 套件验收待审计方执行；150ms 窗口语义经 #521 于 2026-12-19 重做为 20ms 批间隙规则并补入 SPEC §16.7（见 reviews/issues/tofix_issue_521.md），本单待随 #521 重新送验 |
| 508 | 高 |resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-19 审计方验收：守卫与 UT 待 Windows 主机轮次回收）：Windows 下 WatchFd/UnwatchFd 的注册唤醒（4b6e37245，#451 修复）让 WSAPoll 首轮立即返回，唤醒分支无条件停掉单次 RunEventLoop，UT TestFdWatch 的 50ms 迟到对端数据无人 poll，assert(g_fdFired)（154 行）失败；生产调度泵反复进入循环被掩盖；修复后 ProcessPostedCallbacks 返回实际调用数，RunEventLoop 入口先排干陈旧唤醒数据报（镜像 Linux stopFd/macOS stopPipe），唤醒分支仅在确实投递回调时停循环，空队列注册唤醒消耗数据报后继续派发；Windows AddTimer 不唤醒阻塞 poll 的 sibling gap 随单记录；macOS UT 12/12，Windows UT 与套件验收待审计方执行 |
| 509 | 中 |resolved（2026-12-19 审计方验收通过：pty rawmode/popen 守卫在 Windows 主机通过，盲发删除后污染面消失）：pty 的 DA1 盲发响应透传进子进程输入缓冲污染按键流（Windows 两个 pty 用例读到 27,91,63；31f69dc9c 记录过同签名当时归因"吞掉"）；取证确认当前 conhost 从不发 DA1 查询，盲发写入次数与测试 verdict 完全相关（0 次全 PASS、1 次全 FAIL）；修复后删除盲发路径，查询驱动应答收敛为每 pty 至多一次（Da1Entry.answered），不发查询的构建零写入；ut/pty_da1 同步新契约；Windows 五个 pty 用例与 pty 类目 38/38 × 3 轮通过，待审计方验收 |
| 510 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-26 实测定论，待审计方验收）**：复利形态在当前树不再复现——441 个 FULL 轮全部 graced=0 kept=0、live/slabPages 稳态平台（实测含与不含 MN=1 两次直跑），套件侧全部检查通过；残余 string_join FAIL_LEAK 定性为 verdict 半窗误读设计内两相位台阶（42MB 平台→40ms 台阶→130MB 稳定平台，非增长），mem_monitor 两判负分支加 final-8% 短尾窗复检后 Windows 29/29、macOS 30/30 全绿；#552 批次（temp-root 全模式 pin + 就绪队列身份 erase）与候选方向 3 的机制面重叠，归因以审计方复核为准（见 reviews/issues/issue_510_windows_full_mode_grace_pool_compound_20261217.md 解决记录节） |
| 511 | 低 |resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-19 审计方验收：Linux 主机 mem_suite 预算维度已跑，待全量轮次回收后改名）：bigstring_container_churn 的 240s 发布预算按 macOS 主机定标（实测 84.8s），Linux 主机 json 字符串流水线慢约 3 倍实测 263-264s 必然超时（FAIL_BUDGET，工作负载有界无泄漏，tofix_issue_458 曾记基线树同形态）；修复后 run.sh 在 Linux 放宽到 480s（实测两倍余量），macOS 保持 240s，ASan 档与 AL_MEM_SUITE_BUDGET 覆盖不变；Windows 的 900s 同原则已在 run.ps1；Linux mem_suite 验收待审计方执行 |
| 512 | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方补齐强制并行复验：`io`、`os` 类目连续 5 轮每轮 72 项通过，待审计方验收；此前：2026-12-30 审计方本轮未能完成验收）**。原记录：2026-12-28 同源推断：同形态确定性挂死已由 #577 修复，修复后 Windows 两轮全量四轮全绿、单次挂死未再现，待审计方复验；2026-12-17 开发方取证立案，单次现象）：Windows 主轮 io/test_readraw_raw_byte_semantics 30s 挂死——verdict 记录恰 30s、输出段空、无 CRASH 标记，子进程首次打印前停住被超时击杀；同轮 mode 两轮 PASS（0s）；定向复现 52 次（文件重定向 12 + Invoke-Alang 同形管道 20 + 同形+CPU 负载 20）全部未再现；已排除脚手架字节与 readRaw 停泊锁序的静态窗口；候选=Windows 管道 stdin reader 极端调度交错或 #508 相邻的唤醒/单次泵面，随 #508 修复合入后的主轮重跑观察，再现则保留 AL_LOG_FILE 踪迹定位（原状态：单次现象，52 次定向复现未再现） |
| 513 | 高 |resolved（2026-12-19 审计方验收通过）：前循环绑定过的名字在后续循环体重绑并被闭包捕获后读到 void（方法调用抛 TypeError）；根因是方法调用接收者捕获先查前向局部集合而非作用域链——名字只要出现在外围函数体更晚的赋值目标里就生成 RuntimeLookup 记录，运行时按名搜索在块出口擦除映射项后回退符号池扫描，命中前一轮循环的死槽位（ClearSlot 置 void），普通名字读路径链命中优先故同形状一直正常；修复后接收者捕获链命中按槽位登记（与普通读同序），真前向捕获的记录在建绑定时回填为 EnclosingLocal 槽位（RegisterBlockOwned 中央钩子覆盖全部建绑定点），VM 与原生 ABI 无改动；守卫 tests/SPEC/6_functions/5_nested/test_rebound_loop_binding_capture_void.al 与 test_forward_capture_rebound_loop_binding.al，聚焦套件两轮各 396/396 零失败，2026-12-19 审计方验收通过 |
| 514 | 高 |resolved（2026-12-19 审计方验收通过）：方法调用接收者捕获被同名模块绑定遮蔽——db58bbc3c 给接收者捕获加"作用域链命中即按槽位"并关闭前向捕获路径，但模块层查找未被同一条件关闭，同名模块绑定存在时接收者按 LoadGlobal 发射（闭包读到模块绑定而非外围函数局部，gc 套件 weakref callable 守卫必挂，bisect a13138a56 通过、db58bbc3c 必挂）；修复后 receiverChainMappedLocal 同时关闭前向路径与模块层查找，链命中由既有分支按槽位捕获，模块绑定仅在外围均无该名字时兜底；守卫 tests/gc/test_gc_weakref_callable.al 与上游两个 rebound/forward capture 守卫；聚焦套件 418/418 × 3 轮 + 并行 187/187、SPEC 455/455 通过，2026-12-19 审计方验收通过 |
| 515 | 低 |resolved（2026-12-19 审计方验收通过）：终结器复活的对象上新建的弱引用不工作（dying 标志只在 FreeObject 清除，复活使对象不再走该路径，剩余生命周期内所有弱引用升级被拒）；修复后两条复活路径在确认存活时清除标志，旧弱引用保持失效与主流一致，cycle 模式的候选窗口差异以诊断输出记录；守卫 tests/gc/test_gc_weakref_resurrect.al；复现脚本见问题单 |
| 516 | 中 |resolved（2026-12-19 审计方验收通过）：8 例 FAIL_CRASH 实为 TSan runtime 报告 1 条数据竞争后终止进程（rc=139），非解释器崩溃；竞争=全模式 sweep 法证扫描 SweepLiveRawScanEmit 逐字读取模块 .data（主线程 safepoint 内）vs sysmon 线程 g_dumpRequested 原子交换（屏障外），同一数据段地址；"单跑不复现"系复现命令漏套件 env（无 AL_CO_MN=1 无 sysmon 并发）；修复=扫描函数插桩退出扩展 no_sanitize("thread")（与既有 ASan 退出同理由），8 例 workload 复跑全绿；弱引用守卫同二进制零报告；剩余 FAIL_BUDGET 为减速环境项 |
| 517 | 高 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-20 开发方修复完成，待审计方验收）：cycle 模式下容器批量滞留——取证会话收口：滞留分支为 EndSweep 延迟销毁排空对陈旧 freed 集（sweepBuffer_ 跨轮残留）的指针误跳且无重试路径，rc=0 延迟销毁被永久丢弃、元素单位永不释放、环被真实外部单位保守救活；修复 = freed 集逐轮收敛 + swept 跳过加代次 belt 证伪（代次匹配即活对象，重排回队列）+ sweptAlive 普查计数（见 reviews/issues/tofix_issue_517.md）；守卫 tests/gc/test_gc_cycle_batch_strand.al（沉降循环区分在途管线与永久滞留）；修复前 A/B 实测 13 采样环跨全部沉降轮存活，修复后全绿；方向 2（数据子节点遍历可见性）经取证不成立（ForEachGcChild 对包装层数据子节点 refHeld=true 遍历计数，环判定 mathDead 方向正确）；#493 按本单结论定性收口（收集器闭包边规则正确，non-issue） |
| 518 | 致命 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-19 开发方修复，待审计方验收）**：jit receiver store smash：编译后的 this 属性存储污染接收者槽位，整型假 TypeError、浮点 SIGSEGV（守卫 tests/jit/test_jit_receiver_attr_store.al 转绿） |
| 519 | 高 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-19 开发方修复；2026-12-21 守卫期望常量按 SPEC §22.6 更正为 2501 并补对照断言，待审计方验收）：jit exception replay：编译 trace 内方法调用抛异常时被调方副作用重放一次（帮助函数接通三态异常通道，JIT 与解释器同为恰一次 2501；守卫期望常量 5001 与发现单记录的解释器基准 2501 矛盾，待验收修正） |
| 520 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-19 开发方修复，待审计方验收）**：jit global rebind replay：跨协程全局重绑后恢复多消费一次旧值（真根因=五个融合比较跳转的翻转出口回落循环头重放已提交窗口，改恢复到 then 体入口；回退调用帮助函数同步接通 park 三态与非字节码方法委托派发，守卫转绿） |
| 521 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-19 开发方修复，待审计方验收）**：fs.watch 合并窗口丢弃窗口内最后一次写入（判据改写入批次间隙 20ms 按到达间隔划分，批次外真实写入不丢；SPEC §16.7 补写；#507 守卫保持绿，随本单重新提请验收） |
| 522 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-19 开发方修复，待审计方验收）**：exit handler 窗口内 spawn 走已拆除调度器 SIGSEGV（守卫 tests/io/test_exit_handler_spawn_scheduler.al 转绿；SPEC 退出钩子一节补写窗口语义） |
| 523 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-22 开发方修复完成，待审计方验收）**：嵌套捕获环拒绝误伤合法形状——读取外层函数自己的名字改为绑定正在运行的闭包（新增 EnclosingSelf 捕获来源），形状 B 可编译可运行且不构成环；形状 A（兄弟函数互相捕获）按 SPEC §6.5 维持拒绝并更正守卫断言，SPEC §6.5 中英文同步（修复记录见 reviews/issues/tofix_issue_523.md） |
| 524 | 高 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方补齐阻塞项，待审计方验收；此前：2026-12-30 审计方验收不通过）；原记录：2026-12-19 开发方修复完成，待审计方验收）**：匿名函数自引用环绕过环守卫，每次创建约 130B 进程内存线性滞留——匿名函数持有者读持有名解析为运行闭包（LoadSelf，与具名规则一致），匿名定义经 pendingAnonHolderName 登记持有者名进环检测（修复记录见 reviews/issues/tofix_issue_524_resolved.md）；守卫 tests/error/test_anon_capture_ring_leak_free.al 转 PASS阻塞项的处理记录见 `reviews/issues/tofix_issue_524_resolved.md`。 |
| 525 | 中高 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-21 开发方补充修复，待审计方验收，见 reviews/issues/tofix_issue_525.md）：交接给普通停靠 recv 的值在接收者被取消后回到通道——摘除路径按送达序号回填之外，被交接唤醒、尚未重新派发的接收者不再推迟取消注入；守卫改为确定性构造，按 SPEC §14.12 不丢失契约断言
| 526 | 中高 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-20 开发方修复完成，待审计方验收）：循环体内函数定义缺前向捕获回填与逐轮重绑——预扫描纳入具名定义、定义点补 RegisterBlockOwned（与赋值形式同契约：块内新建/逐轮重建/迭代边界冻结）、迭代起点重置候选纳入定义（见 reviews/issues/tofix_issue_526.md）；审计守卫 tests/control_flow/test_loop_function_def_capture.al 转绿，与赋值形式的形状对齐探针全部一致，分支混合形状经实测为纯赋值形式同样存在的既有块级绑定限制（未入本单处理面）；SPEC §3.4 中英补句 |
| 527 | 中高 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-20 开发方修复完成，待审计方验收）：plain stress 下 yield 停泊协程取消被扣并以未捕获故障浮出——取证（COROTRACE+指令级探针）定位为 stress 抢占在迭代间隙停车（停车时活跃 handler=0），恢复点在任何 try 之外，注入不可捕获；修复 = 裸 yield 就地投递取消（取消点在 try 内）+ 停车在 try 区域之外时注入推迟到下一次 yield（不超过两个派发点，停车在有 handler 时保持 ≤1 片原契约）+ CoroForceWake 置 cancelWakePending 强制被打断停车就地注入 + 停车摘除收拢为 CancelDetachParkedState（见 reviews/issues/tofix_issue_527.md）；审计守卫 stress 20/20 通过，reentry 取消守卫 stress 5/5，取消×停车族守卫全绿，SPEC §14.2.3 中英补段 |
| 528 | 中高 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-20 开发方修复完成，待审计方验收）：http 二进制体首 NUL 截断——取证修正根因：守卫观测的主链在客户端发送侧（`http.post` str 体 strlen 取长，隔离探针 RAW-CLIENT len=11 vs POST-CLIENT len=2，服务端解析与字典面无损），handler 字典 `BuildRequestDict` 为同形次链；修复 = post 体与 stream.write 改 LangSlotStrLen、BuildRequestDict 改带长度 MakeString（新增 HttpHvRequestBodyLen）（见 reviews/issues/tofix_issue_528.md）；守卫转绿，http 类目聚焦六轮全绿 |
| 529 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-22 开发方修复完成，待审计方验收）**：fs.walk/scanDir 搅动滞留爬坡——根因一是原生迭代器 next 回调的中间值登记在最外层作用域、无人释放，二是显式 collect 的各轮分散在后续 cadence 窗口；修复为每次推进独立作用域并在 native 调用返回后的指令边界做语句级到达，守卫 tests/gc/test_gc_walk_churn_retention.al 转绿（修复记录见 reviews/issues/tofix_issue_529.md） |
| 530 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-19 开发方修复，待审计方验收）**：反射读取对非 weak 声明属性也无条件解包（getattr/vars/原生 GetAttr/方法回退四类解包点全部补上 WeakAttrOn 类声明门控，WeakAttrOn 移入公开段；守卫转绿，gc 六模式轮零失败） |
| 531 | 中 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-20 开发方修复完成，待审计方验收）：reload 使 exit handler 逐代累积——登记带归属（ownerNs + 体执行代次），重载重跑体前撤销上一代登记（替换而非累积），失败回滚同笔撤销失败次的登记，非模块体层登记不受影响；守卫 tests/module/hotreload/test_hot_reload_exit_handler_dedup.al 转绿，module 类目聚焦六轮全绿，SPEC §15.2 中英补段（见 reviews/issues/tofix_issue_531.md） |
| O-6 | 低 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）**（2026-12-20 开发方修复，待审计方验收）：failed import 后模块体已执行的 registerExitHandler 仍生效——失败展开路径按命名空间撤销该体登记的退出钩子（复用 #531 的登记归属机制），守卫 tests/module/test_import_failed_exit_handler.al 转绿，module 类目聚焦六轮全绿（见 reviews/issues/issue_o6_failed_import_exit_handler.md） |
| O-5 | 低 | tofix（2026-12-20 开发方修复，待审计方验收）：capability.setQuota("coroutines", 0) 的报错文案自相矛盾（"0 means unlimited" 但要求 >=1）——文案改为 unlimited 是默认态而非本调用接受的取值，tuning_child_raise.al 同款注释同步，safety 类目聚焦六轮全绿（见 reviews/issues/issue_o5_quota_error_text.md） |
| O-1 | 低 | tofix（2026-12-20 开发方修复，待审计方验收）：DeferSweepFinalize 原生复活分支漏清 kWeakDyingFlag（#515 家族对称面，宿主/嵌入注册的原生析构器复活后新弱引用 upgrade 被拒）——补齐与内联腿/排空腿同语义的清旗；ALang 面契约由绿色回归钉保护（原生分支形态 ALang 不可构造，见 reviews/issues/issue_o1_defersweepfinalize_weak_flag.md） |
| 532 | 中低 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-19 开发方修复，待审计方验收；2026-12-22 守卫单进程形态直跑 PASS）**：reload 结构门漏检整个类被删除（补旧版 CodeClass 回查，删除即引导性 was removed 拒绝；SPEC §15.2 补行） |
| 533 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-19 开发方修复，待审计方验收）**：字典字面量 {1:int} 被类型胶水吞冒号静默变集合（字典解析器键位置拆分胶水 token，按空格拼写语义重建键值对；转换拼写与集合字面量不回归，守卫转绿） |
| 534 | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方补齐阻塞项，待审计方验收；此前：2026-12-30 审计方验收不通过）**：删源仅存 .alc 回退执行损坏字节码——取证更正为编译器对无源 .alc 模块只登记最小信息、跨模块继承属性合并在编译期被跳过；修复为该分支完整加载缓存并登记类代码与指纹，守卫转绿（修复记录见 reviews/issues/tofix_issue_534_resolved.md）阻塞项的处理记录见 `reviews/issues/tofix_issue_534_resolved.md`。 |
| 535 | 中低 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-20 开发方修复完成，待审计方验收）：eval env 影子键——读入键改长度保全（NUL 前缀键帧内不坍缩），写回按 isEval 门控（eval 环境只读零写入、exec 保留既有写回契约）；守卫 tests/basic/test_eval_env_purity.al 转绿，既有 exec 契约回归全绿，basic/builtin 聚焦六轮全绿（见 reviews/issues/tofix_issue_535.md） |
| 536 | 中低 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-21 开发方按定稿的 SPEC 修复，待审计方验收，见 reviews/issues/tofix_issue_536.md；SPEC 规定转置结果是与 row()/col() 一致的独立快照，守卫常量按此更正）：ndarray 二级转置返回活源对象（t2==m 别名突变，缺陷面与修复方向已定位 MakeNdArrayObjectWithT 的 backRef 捷径）——守卫断言集语义冲突：t2[0][1]==3.0 要求视图语义（写穿源），m[0][1]==2.0 要求快照语义（源不动），两种自洽语义下断言集都不可同真；待审计方裁定意图语义并校正守卫常量后按裁定实现（见发现单分析节） |
| 537 | 中低 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-20 开发方修复完成，待审计方验收）：observeRead 回调内 str(容器) 构造错误时用户异常被重入门错误替换——整体渲染通知在重入窗口内静默（不发事件不抛错，回调异常原样传播），程序化读取的重入门 RuntimeError 契约不变（reentrancy 守卫全绿）；守卫 parity 转绿，SPEC §12.4 中英补条（见 reviews/issues/tofix_issue_537.md） |
| 538 | 中低 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-20 开发方修复完成，待审计方验收）：pop/remove 交出的子容器永久携带父观察器——删除类事件改走 DetachObserversFromChild（按函数对象身份清继承副本，自登记观察器保留，tracked 旗标随清），12 个删除事件点接线；守卫 tests/dict/test_container_observe_detach_ghost.al 转绿，list/dict/set 聚焦六轮全绿，SPEC §12.4 子容器节中英补条（见 reviews/issues/tofix_issue_538.md） |
| 539 | 低中 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-20 开发方修复完成，待审计方验收）：字符串行尾反斜杠被拒 + 诊断列号 uint64 下溢——转义处理器对反斜杠+换行采用内容语义（与扫描循环对齐，守卫常量 14 的口径），escError 列回退钳到 1；守卫转绿，lexer/string/parser/basic 聚焦六轮全绿，SPEC §10.5 中英补条（见 reviews/issues/tofix_issue_539.md） |
| 540 | 低 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-22 开发方修复完成，待审计方验收）**：域授权旗标裸值绑定吞脚本路径——空格形态取值以 SPEC §20.11 为准，守卫的裸值断言据此更正；无入口程序时报告 al: no script given 并以失败退出码结束，不再落入代码字符串通道（修复记录见 reviews/issues/tofix_issue_540.md） |
| 541 | 低 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-20 开发方修复完成，待审计方验收）：re/codec 对齐残留三面——re.split 的负 rc 非 NOMATCH 抛 RegexError（与 findAll 等全族一致）、group 越界在 64 位域比较抛 IndexError（不截断）、bytes.decode 补 F5-F7 头拒绝（RFC 3629，与 codec 表一致）；两张守卫转绿，re/codec/string 聚焦六轮全绿，SPEC 中英补条（见 reviews/issues/tofix_issue_541.md） |
| 542 | 低 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-19 开发方修复，待审计方验收）**：copyTree 目标侧子目录创建失败归因源路径（create_directory 失败站点改附目标路径，与文件拷贝/符号链接两路对齐，守卫转绿） |
| 543 | 中 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-20 三形态修复完成待验收，见 reviews/issues/tofix_issue_543.md）：①SysV float-store 编译站点整数实参错位（类索引落 RCX 被当作 status 解引用，fault addr=0x1；double 占 XMM0 不占整数槽，arm64/Win64 映射本正确）→ RDX/RCX 修正，TSan 构建 rc=0 且 JITSTATS 证明编译码执行；②reload 自重载守卫夹具丢 Helper 类触发类删除结构门（归因更正：与 TSan 无关，macOS release 同样失败）→ 夹具保持 v2 结构，双平台 rc=0；③SIGSEGV 处理器内 getenv/std::filesystem 分配 → 启动期 CrashDumpPreresolveDir 缓存目录，signal-unsafe 报告 20→0，双平台自测完好 |
| 544 | 中 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-21 开发方修复，待审计方验收，见 reviews/issues/tofix_issue_544.md）：单执行器形态的退出规则——主协程结束后排空仍可运行的协程，与并行形态一致（AL_CO_EXIT_DRAIN=0 恢复直接丢弃）；不阻塞的主协程由既有的 2ms 时间片预算让出；SPEC §14.3 补充单执行器形态的调度语义与退出规则 |
| 545 | 高 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方补齐 Windows stress 模式的验证记录，待审计方验收；此前：2026-12-30 审计方验收不通过）**：当前树 `c6ce987e0` 上该用例在 Windows 的默认调度与 stress 调度下直跑共 3 次，均在 7 秒内输出 `DONE` 并以 0 退出，审计方观察到的停摆没有再现。以下为历史记录——2026-12-21 开发方修复，待审计方验收，见 reviews/issues/tofix_issue_545_resolved.md）：持容器锁的线程不再进入 GC 屏障——挂起的回收请求推迟到达，进行中的轮次在等待期间放锁；观察器回调引起的 GC 安全点死锁消除，复现用例及三种观察器变体连续运行均正常结束 |
| 546 | 高 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-21 开发方立单并修复，待审计方验收，见 reviews/issues/tofix_issue_546.md）：容器成为观察目标时，当前线程直接清空其他执行者的 JIT 缓存（ASan heap-use-after-free）；驱逐改为按纪元计数，各执行者在自己的线程上完成 |
| 547 | 中 | resolved（2026-12-30 审计方验收通过；原状态 tofix）（2026-12-21 开发方立单并修复，待审计方验收，见 reviews/issues/tofix_issue_547.md）：没有任何 try 且永不让出的协程体收不到取消；每个取消请求最多推迟一个切片，投递不超过两个派发点 |
| 548 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-22 开发方修复完成，待审计方验收）**：x86_64 SysV 零参回退调用的结果槽覆盖状态字——每次零参回退调用确定性重放一次循环体（guardExits 与多余迭代一一对应）；argv 基址统一为 0x30，守卫钉住重放形状（见 reviews/issues/issue_548_jit_fallback_call_status_slot_20261222.md） |
| 549 | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方补齐阻塞项，待审计方验收；此前：2026-12-30 审计方验收不通过）**：协程 id 首片分配使"主协程为 1"在并行调度下不成立（sys_ids 守卫 1/6 失败）、sys.tid 64 位哈希读为负——id 移到创建时分配并以 dispatchedOnce 标志承担"未派发"语义，tid 回到 logger 同款 32 位截断（见 reviews/issues/issue_549_coro_id_spawn_order_tid_positive_20261222.md）阻塞项的处理记录见 `reviews/issues/tofix_issue_549_resolved.md`。 |
| 550 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-22 开发方修复完成，待审计方验收）**：signatureHelp 按裸名取首个 stub 命中，path/uuid/json 的同名函数使签名随清单顺序漂移——限定调用先按接收者的 import 绑定过滤 containerName，裸名回退优先携带参数名的条目（见 reviews/issues/issue_550_lsp_signature_stub_container_20261222.md） |
| 551 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-23 修复已落库，等待审计方验收）**：类限定父类调用的目标类在运行期只按类名解析并取最近加载的同名类——子类与另一个模块里的父类同名、覆写被调方法且子类模块后加载时（入口从字节码缓存加载即按 import 书写顺序加载），`Parent.Method()` 绑定到子类自身的覆写并无限递归。修复：编译器按别名登记类的定义模块，父类调用的目标类常量改写为 `模块名\x1f类名`，运行期先在定义模块的代码区间内解析、再回退裸名扫描（入口脚本/局部类既有形态不变）；同名守卫三轮转绿，class+cache 类目聚焦全绿 | 守卫用三个文件的夹具连续运行两次，缓存入口的那一次失败（见 reviews/issues/issue_551_cross_session_class_binding_super_call_20261222.md） |
| 552 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-25 开发方修复完成，待审计方验收）**：ASan 模式轮三面各自定位——(1) full 轮 MarkPush 读毒化 5 例：FULL 模式临时根无 pin（"marked 覆盖 newborns"不覆盖 RC 急释路径），map/filter 快照列表在守卫存活期被尾部 GcUnref 减到 0 即释放，登记簿悬空、下一轮 mark 读死头（取证：来源打点 + AL_TEMPROOT_FREEWATCH 抓 FreeObject 现场）；修复=临时根全模式 pin。(2) MN=0 wedge 容器溢出：退出排空在切片后按陈旧索引 swap-remove readyQueue_，嵌套驱动弹条目使索引越界（release 为静默丢 pop）；且 FinishCoro 唤醒会 push 队尾被 swap-assign 覆盖；修复=六处清理循环改按身份 erase。(3) GC-stress closure_churn：非活锁，272s（负载平方复杂度）；stress 下轮数 3000→800，完整套件环境 19s。验证=ASan gc 六轮 91/91 全绿（含 full/GC-stress 轮）+ release gc,coroutine 七轮全绿（见 reviews/issues/tofix_issue_552.md） |
| 553 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-23 开发方修复完成，待审计方验收）**：Windows 套件轮下 chunkCb 嵌套阻塞守卫偶发静默放行——插桩取证定论根因（sleep 走协程路径且嵌套拒绝正常触发，[SLEEP-DIAG] 零命中证伪无帧假说、[PARK-DIAG] 123 条全 refuse 零 resume 吸收证伪泄漏假说）：真根因=drain 违反嵌套调用 pending 契约，回调抛错被暂存后按时序被后续 Call/再入清空，报错丢失。修复=drain 检查 void 结果槽（SPEC 形态 -> bool，void 即回调未返回决策）按 bool-false 同型收尾并保留 pending 到原生调用边界逐字上抛（裸值 payload 身份保持）；同链修复 return_corruption 的 catch-body rethrow 丢失。四守卫全过，http+exception 三模式 87/87×3；取证插桩随修复移除（见 reviews/issues/issue_553_windows_chunkcb_nested_block_silent_20261223.md） |
| 554 | 低 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-26 开发方修复完成，待审计方验收）**：Linux FP 模式 connect 簇状瞬态失败根因定位——fd 关闭与 recv 重挂的 check-then-act 竞争留下陈旧监听表条目，复用 fd 号的连接注册 MOD-ENOENT 被拒；修复为认领式关闭 + re-arm 后置复查 + epoll 表-内核分歧自愈 + 无协程上下文 connect/dnsResolve 抛 OSError 替代静默 void（修复记录见 reviews/issues/tofix_issue_554.md；修复后 Linux FP 直跑 160 轮零败） |
| 555 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-23 修复已落库，等待审计方验收）**：普通函数/函数值调用"实参数超过形参数"的 TypeError 报头不携带调用位置——`VM::CallCode` 在 PushFrame 之后取位置辅助函数，读到被调帧的行 0（渲染器按无效行号降级为仅文件名）。修复：切帧前连同文件名一并捕获调用点位置，超参抛出与同函数缺参抛出统一改用捕获值；复现用例 `.expected` 两模式命中，error 类目三轮 96/96 全绿（见 reviews/issues/issue_555_call_arity_too_many_position_20261223.md） |
| 556 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-23 开发方修复完成，待审计方验收）**：上游 verification-runtime 批次引入跨平台构建断裂——Windows MSVC：BuildSpawnArgv 加参后 Windows 调用点漏改（C2660）+ os/pty 七处 U8ToWide 收 std::string 无重载（C2664）；Linux GCC：新增短键 66 与 case 'B'（66）在 Linux-only 的 argp switch 重复（duplicate case）。macOS 走字符串键解析器分支，三处本机全绿不可见。修复=Windows 调用点补齐 "spawn", false + 七处 .c_str() + 短键 66→77；macOS os/cli 类目全绿，Linux/Windows 以修复后验证轮构建 RC=0 为准（见 reviews/issues/issue_556_windows_msvc_os_adapter_break_20261223.md） |
| 557 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-23 开发方立单并修复，待审计方验收）**：事件手工 JSON 明细五处未转义路径（native_call_resident、pty/os process_spawn exe、exit_forced、budget_exceeded output 配额、policy_narrowed/signal_protected）——Windows 下 `al run --json` 信封内 file/exe 字段为单反斜杠非法 JSON（\r/\a/\t 破坏路径值），POSIX 引号/反斜杠路径同样破坏；补齐转义，守卫断言事件 file 字段往返真实路径，signal 步骤改用各平台均可等待的受保护名 SIGINT（见 reviews/issues/issue_557_event_json_unescaped_paths_20261223.md） |
| 558 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-23 开发方立单并修复，待审计方验收）**：Linux Landlock 分支以构建期头文件的 `sizeof(struct landlock_ruleset_attr)` 作为规则集大小，并无条件带上 ABI v2 的 REFER 位——头文件比内核新的主机上所有 `--sandbox-os` 策略以 `Landlock create_ruleset failed` 失败退出。修复=按探测到的 ABI 计算规则集大小并屏蔽访问位；`net: none` 在网络限制不可用的内核上叠加 seccomp 拒绝非 Unix 域 socket；SPEC 同步。守卫=两条 sandbox 守卫的 Linux 分支，LSM 未启用的主机带原因 SKIP；LSM 启用主机上的完整断言待验收（见 reviews/issues/issue_558_landlock_ruleset_size_abi_20261223.md） |
| 559 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-23 开发方立单并修复，待审计方验收）**：verify-control 的 argp 数值键 65 与 'A'（allow-all）在 kCapabilityKeys 前置分发循环冲突——`--verify-control=值` 被当作 `--allow-all=值` 静默吞掉，控制服务器永不启动，argp 平台的确定性验证运行无限等待（#556 只修了 switch 的 case 66/'B' 重复，未覆盖前置循环）；键改 78，守卫=两个确定性时钟用例在 Linux 由悬挂转绿（见 reviews/issues/issue_559_verify_control_argp_key_allow_all_collision_20261223.md） |
| 560 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-24 修复已落库，等待审计方验收）**：verification-runtime 批次的 cli 三守卫（capability_scan_schema/tmp_cache_roots/policy_effective_event）与两个 UT（verification_clock/embedder_policy）在 Windows 全量轮判负。cli 守卫的重定向写法已按平台改写（上游合入），树 `8b577d2a6` 的 Windows 全量轮中三个模式轮全部通过；两个 UT 包含 sys/wait.h 并以 fork 驱动宿主场景，属 POSIX-only，在 Windows 上构建即以 C1083 失败——tests/run.ps1 现按既有写法在 Windows 上跳过它们，跳过结果以修复后的 Windows 全量轮为准（见 reviews/issues/issue_560_verification_runtime_windows_cli_failures_20261223.md） |
| 561 | 低-中 | **open（2026-12-23 取证立案）**：channelSelect 截止期守卫在 Windows 连续两个验证轮的 Forced-Parallel 轮翻转判负（main/Single-Worker/Stress 全绿，macOS 同模式多轮全绿）——非一次性噪声，候选方向为 Windows 强并行下 select 截止期唤醒精度或 FIFO 交付时序（见 reviews/issues/issue_561_windows_forced_parallel_select_deadline_flake_20261223.md） 2027-01-01 Windows 构建主机 `tests\run.ps1 -only coroutine -fresh` 四轮：截止期守卫四轮都通过（主轮、单 worker 轮、stress 轮各 194/194）；强制并行轮的判负是另一个守卫 `tests/coroutine/test_co_mutex_atomic_contract.al`，已定位为守卫自身的竞态并立 #613 修复。 |
| 562 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-24 开发方修复完成，待审计方验收）**：Windows time.strftime 多字节字面量返回空串——UCRT strftime 按当前 CRT locale 校验多字节字符，UTF-8 字面量被判非法致整次调用返回 0，增长循环封顶后按非抛出契约返回空串。修复=格式串为合法 UTF-8 时改走 U8ToWide→wcsftime→WideToU8 宽路径（同一增长循环与 1M 封顶，CPython 同路线），无效 UTF-8 保留字节路径；守卫=多字节字面量与指令混排的时区无关断言（见 reviews/issues/issue_562_time_strftime_windows_multibyte_20261224.md） |
| 563 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-29 开发方修复完成：deferred-destroy drain 的级联消费并入 ReleaseChildSlot 查询的 dead-set（drainConsumed_，跨 fixpoint pass 累积），共享子对象欠额解引用窗口关闭；Windows RWDI 复现负载修复前 1/40 崩溃、修复后 60/60 全净，mac gc+mem suite 全绿）**（原记录：2026-12-24 取证立案）**：Windows 全量轮的 Forced-Parallel 轮中，tests/gc/test_gc_vm_mechanics_rc.al 的子进程以 0xC0000005 崩溃——工作线程读取一个字符串对象的头部（引用计数与标志字，用于判断驻留标志），寄存器显示该指针带 Slot 字符串标签，而对象内存已不可读。同一棵树的另外两个模式轮通过，Linux 全量轮七个模式轮与 macOS 聚焦轮未出现。该构建无 PDB，崩溃指令与所在函数已按 RVA 记录（dumpbin 反汇编），指令形状与 gc_destroy.cc 的 ReleaseChildSlot 一致：正在销毁的对象带有指向已释放字符串的子槽。根因未定论；复现率与符号化栈待后续取证（见 reviews/issues/issue_563_windows_parallel_string_use_after_free_20261224.md） |
| 564 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-24 开发方修复完成，待审计方验收）**：module API 重构批次把 lang/c/native/CMakeLists.txt 的 native_obj 源列表写成斜杠两侧带空格的形式，CMake 按空格拆成目录项与裸文件名；macOS 的 Makefile 生成器忽略目录项照常编译（本机不可见），Windows 的 VS 生成器 configure 阶段逐项校验（Cannot find source file: //）整个构建失败。修复=恢复良构源列表并去掉多余缩进；全库扫描无第二处同类损伤；macOS 全量构建 RC=0，Windows 以修复后验证轮构建 RC=0 为准（见 reviews/issues/issue_564_windows_native_cmake_break_20261224.md） |
| 565 | 低-中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-24 开发方修复完成，待审计方验收）**：每 UT 预算标记 ut_budget.txt 只被 run.ps1 读取，run.sh 对所有 UT 硬编码 10 秒——基线 7.3–7.4 秒的 safepoint_pool 在全量套件负载下超过 10 秒被静默截断判负，且 UT 的输出本就被丢弃，超时判负与断言判负不可区分。修复=run.sh 镜像 run.ps1 读取标记首行整数。套件外直跑取证：4 次通过（7.3–7.4 秒）+ 1 次 120 秒挂死（另立 #566）（见 reviews/issues/issue_565_runsh_ignores_ut_budget_20261224.md） |
| 566 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-25 开发方修复完成，待审计方验收）**：safepoint_pool UT 偶发挂死——根因定位（带符号构建 + gdb 随跑随停，两份独立挂死栈形态一致）：GC 安全点屏障的池到达交接自旋饿死——完成法定人数的池到达置位 quorumReached_ 后，其等待谓词也含该旗标，立即醒来进入减计数/再加计数循环，除 notify 间隙外持续持有 sched_->mu_，执行线程认领回收与 sysmon GC 提醒（同一把锁）全部饿死，挂死检查不再运行（解释 120 秒无看门狗中止）；未修复基线 Linux 挂死率约 4–5%。修复=屏障等待谓词按角色区分（池成员只等本轮完成/关闭）、sysmon 抢占广播改 try_lock 有界获取、新增池交接诊断计数入看门狗转储；确定性守卫（执行线程注册原生等待 + 池到达完成法定人数）修复后 macOS 连续通过 + 套件七轮全绿 + 100 次直跑零挂死，Linux 修复后 gdb 80/80、直跑 150/150 零挂死（基线 3/60、6/150），仅回退 scheduler.cc 时守卫确定性判负（见 reviews/issues/tofix_issue_566.md） |
| 567 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-24 开发方修复完成，待审计方验收）**：module API 重构把 os spawn 助手的对象参数改为 void *，POSIX 分支调用点同步、Windows 分支孪生调用点漏改 8 处（SpawnWinWritePayload ×4、SpawnWinDrain ×2、SpawnChildPid、OsWinProcIntAttr）——MSVC C2664，os 项目编译失败，全部位于 Windows 专属代码区，macOS 构建不可见。修复=调用点改传 LangReceiverPtr(api)；全库扫描无第二处漏改；Windows 以修复后验证轮构建 RC=0 为准（见 reviews/issues/issue_567_windows_os_spawn_receiver_break_20261224.md） |
| 568 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-24 开发方修复完成，待审计方验收）**：api_probe 探针模块的 shutdown 回调以文本模式 fopen 追加，MSVC CRT 把 \n 写成 \r\n，OnShutdown 顺序守卫按 \n 切分后行尾残留回车——Windows 全量轮四轮确定性判负，POSIX 本机不可见。修复=追加改二进制模式（"ab"），守卫文件未动；Windows 以修复后验证轮为准（见 reviews/issues/issue_568_shutdown_probe_text_mode_append_20261224.md） |
| 569 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-24 开发方修复完成，待审计方验收）**：结构化事件内嵌字符串的控制字符未转义——手工拼装 JSON 明细的各调用点只转义双引号、反斜杠和换行，被拒绝的路径、shell 命令行、revoke 资源名含制表符/回车/U+0001 时事件行不是合法 JSON（回车还会截断事件行），json.parse 与严格解析器均拒绝。修复=VM 与原生模块各保留一份完整转义实现（lang/common/json_escape.h、modules/common/json_escape.h），手工拼装位点全部改用；守卫对每个事件行 json.parse 并断言原样往返，修复前退出码 1、修复后通过；cli/safety/os/pty 三模式轮 116/116（见 reviews/issues/issue_569_events_control_chars_unescaped_20261224.md） |
| 570 | 低 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-25 开发方修复完成，待审计方验收）**：getattr 取不到从另一个模块文件的基类继承来的方法——同模块基类的方法编译期合入方法表并随实例化克隆进实例 attrs，跨模块继承方法由 LinkClassMethods 运行期写入 methodTableFlat、无实例槽；属性读与 hasattr 有方法表回退，getattr 没有，反射面与访问面不一致（实测 dir/vars 对跨模块方法也漏枚举）。修复=IsClassMethod/FindClassMethodValue 共享助手收敛 hasattr/getattr/属性读慢路径三处，dir/vars 枚举补方法表项；守卫用例扩展派发与 dir/vars 断言，聚焦回归 class/module/coroutine/functions 1371 项 + cross_module_import 48 项 + SPEC 473 项全绿（见 reviews/issues/tofix_issue_570.md） |
| 571 | 低 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-25 开发方加固完成，待审计方验收）**：SPEC 子运行器 stderr 被静默丢弃 + delay fixture 就绪判定可被陈旧监听者满足——就绪循环的 `exec 3>&- 3<&- 2>/dev/null` 对 shell 持久重定向 stderr，首次就绪成功后运行器的全部诊断（含原 WARNING 与 bash -x trace）落入 /dev/null（实测 trace 消失、`>&2` 输出不可见）；就绪探针只做裸 TCP connect 且不查自身服务存活，fixture 因 bind 冲突退出时静默进入注定失败的用例轮，服务 stderr 又被丢弃——实测一次 test_http_timeout 不可诊断红面（重跑绿）。加固=移除 fd 关闭 exec、启动前端口预检 + 等待期活性检查、自身服务退出/端口占用打印命名 ERROR 并附服务 stderr；失败路径/正常路径/trace 存活性三路验证（见 reviews/issues/tofix_issue_571.md） |
| 572 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-26 开发方修复完成，待审计方验收）**：Windows 过滤令牌沙箱授权失败——启动器隐式授予改显式校验并 fail closed（路径 + win32 错误 + 补救指引），九类失败路径补 DeleteAppContainerProfile 清理（实测无新残留），run.ps1 非提升令牌 + 非当前用户属主子树头部 WARNING，守卫断言携带子进程 stderr；方向 2（属主权利自授权重试）经机理核实无命中场景不实现（见 reviews/issues/tofix_issue_572.md） |
| 573 | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方补齐阻塞项，待审计方验收；此前：2026-12-30 审计方验收不通过）**：递归函数内创建的闭包共享同一变量槽——Walk(3) 逐层创建的四个闭包在递归返回后全部读到最后一帧的值（300），未赋值帧的闭包抛 `NameError: used before initialization`；SPEC 6.7 要求每帧独立 upvalue。AUI 声明式图片延迟加载的定时器闭包实测命中。根因=InstCallDirect 自递归快路径复用当前帧 vars 存储而不关闭其开上值，递归帧的重置与写入穿透既有闭包的别名；修复=复用前与 SavedVars 恢复前先 CloseUpvaluesForFrame（无闭包形态零开销跳过）；守卫期望值按追加顺序更正（sink[0] 为 depth-0 帧闭包，正确值 0/100/200/300），修复记录见 reviews/issues/issue_573_closure_capture_recursive_frames_20261225.md残留缺陷的修复记录见 `reviews/issues/tofix_issue_573_resolved.md`。 |
| 574 | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方补齐阻塞项，待审计方验收；此前：2026-12-30 审计方验收不通过）**：eval/exec 定义的类方法派发到无关代码——合并路径只重映射指令 offset，漏配 methodTable 与 parentClassCodeIndex 两个代码索引字段，且 InternCodeSymbols 先于重映射建好平面镜像；方法派发取到 eval 编译器自身编号的陈旧索引，实测派发进内建 abs 或另一类的同名方法，repl/repl.al 全程 eval 驱动故 REPL 类定义不可用。修复=eval.cc 在 Intern 之前按模块导入路径同样式完整重映射（指令 + methodTable 逐项 + parentClassCodeIndex 非零守卫）；守卫覆盖方法派发/同类互调/exec 类/多次 eval/eval 内自实例化，修复前退出 1、修复后全过（见 reviews/issues/issue_574_eval_class_method_dispatch_20261227.md）残留缺陷的修复记录见 `reviews/issues/tofix_issue_574_resolved.md`。 |
| 575 | 高 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方补齐强制并行复验：`io`、`os` 类目连续 5 轮每轮 72 项通过，自旋未再现，待审计方验收；此前：2026-12-30 审计方本轮未能完成验收）**。原记录：2026-12-27 开发方处置：同形状上确定性的 EOF 不唤醒挂死由 #577 修复；修复后缩窄强制并行复现 7 次与两轮全量 Forced-Parallel 轮均 1748/1748 全部通过（9 轮），自旋未再现；原缩窄复现命令因带 `-ParallelOnly` 只跑默认轮已更正；自旋的转储级根因证据未取得，待审计方以多轮强制并行轮复验，见文末复核节。历史现象：Windows FP 轮 os_spawn_edges 的 readRaw 子进程（`--code` 顶层）忙等自旋不退出，父测试 `p.wait()` 无超时永久阻塞，FP 轮挂死；自旋需套件 FP 调用环境（直跑与单测三模式全过），推测为管道写端关闭后 pump 上下文不投递 EOF 哨兵的热 park/唤醒环（PollStdinOnce 管道破裂分支）；与 #512 readRaw 挂死同族。立案时黑盒证据齐备（缩窄复现 + 自旋进程命令行 + 进程树），自旋站点待看门狗转储定位（见 reviews/issues/issue_575_windows_fp_readraw_child_spin_20261226.md） |
| 576 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-27 开发方修复完成，待审计方验收）**：readLine 按写入边界拆行——主协程路径把多字符的队列条目一律当作完整行（规则本意只服务 feedInput），管道分块 `hel`+`lo\n` 被拆成两行；Windows 控制台把方向键合成为多字节转义序列条目，REPL 按 Up 即返回一个只含序列的“行”并进入续行模式，Ctrl-C/Ctrl-D 随之失效；非协程回退路径一直按终止符累积，两条路径不一致。修复=输入队列条目带来源种类（流字节累积到终止符、多于一个字符的 feedInput 是一条完整记录而单字符 feed 保持键击片段、Windows 导航键序列对行读取器不可见而对 readRaw 照常交付），SPEC §15.2 中英同步写明切行规则；守卫 `tests/io/test_stdin_readline_split_writes.al`（三平台，修复前首条断言判负）与 `tests/io/test_stdin_readline_key_sequence.al`（Windows），macOS 与 Windows 主机实测修复后通过，feedInput 契约用例保持通过（见 reviews/issues/issue_576_stdin_readline_write_boundary_split_20261227.md） |
| 577 | 高 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-27 开发方修复完成，待审计方验收）**：Windows 管道 stdin 的 EOF 不唤醒已停泊的读取协程——父进程在子进程消费完已到达的数据并再次停泊后关闭写端时，等待更多字节的 `readRaw(n)`/`readLine()` 永不返回，父进程 `wait()` 永久阻塞（默认调度与 Forced-Parallel 均实测挂死）。根因=管道读取线程 `StdinPipeReaderLoop` 的数据分支投递唤醒回调而 EOF 分支只压入哨兵与置位关闭标记，事件循环在读取线程运行期间不再轮询管道，停泊协程没有唤醒源。修复=抽出 `PostStdinReaderWake`，EOF 分支与数据分支共用；守卫 `tests/io/test_stdin_readraw_partial_eof_wake.al`（三平台，子进程带看门狗），Windows 主机修复前 8 秒上界判负、修复后通过，macOS 通过（见 reviews/issues/issue_577_windows_pipe_stdin_eof_wake_20261227.md） |
| 578 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-28 开发方修复完成，待审计方验收）**：`--pack-lib` 只按文件名放置额外文件，不同目录下同名的文件只留一份且没有任何提示——`pack.cc` 取 `filename()` 作条目名，条目名重复时直接跳过。修复=新增 `--pack-dir <DIR>`，按相对于目录的路径把目录下的全部文件打进 payload，子目录结构和同名文件得以保留，条目名不安全或目录无法遍历时打包失败并指明原因；`--pack-lib` 行为不变；规范 `SPEC_en.md`/`SPEC_zh.md` 选项表与示例同步。守卫 `tests/cli/test_pack_dir_layout.al`（修复前退出码 1，修复后通过），`tests/run.sh --only cli` 两轮各 26/26 通过（见 reviews/issues/issue_578_cli_pack_dir_20261228.md） |
| 579 | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-28 开发方修复完成，待审计方验收）**：打包产物把结构化事件写到 0 号描述符——`GetOptionsSfx` 整体清零后未把事件描述符置为 -1，`main.cc` 以 `>= 0` 判定"已配置"，终端里运行打包产物时 `policy_effective`/`process_spawn`/`process_exit` 的 JSON 行刷在界面上；源码运行不受影响，Windows 上 0 号描述符不可写而不可见。修复=初始化为 -1，打包产物无显式事件选项时不打开事件通道，显式 `--event-fd` 行为不变。守卫 `tests/cli/test_pack_app_event_sink.al`（修复前退出码 1，修复后通过），`tests/run.sh --only cli` 27/27 通过（见 reviews/issues/issue_579_cli_packed_event_fd_20261228.md） |
| 580 | fs（fs.exists 看不见 Windows AF_UNIX 端点） | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-28 开发方修复完成，待审计方验收；根因已实测更正：`fs.exists`=`ResolvePath`+`PlatformStat`，CRT `_wstat` 打不开 reparse point 而误报不存在，`GetFileAttributesW` 能看到；修复=Windows 分支回退属性查询）**（原立案记录：2026-12-28 取证立案）**：`fs.exists` 看不见 Windows 的 AF_UNIX 端点文件——端点为带 AF_UNIX tag 的 reparse point，fs 模块的属性查询不解析该形态，`socket.unixConnect` 能连接同一路径而 `fs.exists` 返回 false（探针实测连接成功在前、存在性检查在后，排除时序）。影响：以文件存在性轮询 Unix socket 就绪的代码在 Windows 上无限等待；仓库内 sandbox unix 守卫命中，已改用连接式就绪探测规避。修复方向=fs 模块存在性查询改用可解析 reparse point 的调用或两平台语义对齐，由 fs 模块属主定夺（见 reviews/issues/issue_580_fs_exists_af_unix_reparse_20261228.md） |
| 581 | 安全/沙箱（Windows display=false 缺显式拒绝，探针仍能建窗） | 高 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方在交互式控制台会话的提升权限任务中运行 `tests/ut/sandbox_display`：`withheld=0 granted=1`，待审计方验收；此前：2026-12-30 审计方本轮未能完成验收）**。原记录：2026-12-28 开发方修复完成（第二版方案），待审计方验收：Win10+ 的 WinSta0/Default stock DACL 已向 ALL APPLICATION PACKAGES 授建窗权，AppContainer 缺席拒绝无效；首版显式 DENY 使守卫转绿但同会话多周期后 launcher 自身 station DACL 写入劣化（error 5），受限登录会话一律不可写；二版=display=false 时改用每运行私有 window station（仅授本用户，容器零授权，不碰会话 station）（见 reviews/issues/issue_581_sandbox_win_display_deny_absent_20261228.md） |
| 582 | 内存安全/VM 生命周期（卸载原生模块时 API 结构 delete 类型错配） | 中 | **resolved（2026-12-30 审计方验收通过；原状态 tofix）**（2026-12-29 开发方立单并修复完成，待审计方验收）：`NativeModuleEntry::api` 持有的是 `Public()` 返回的首成员别名指针，`~VM` 与 EmergencyReleaseAll 以 304 字节的 `LangModuleApi` 视图类型 `delete` 456 字节的 `ModuleApiState` 拥有者分配（ASan new-delete-type-mismatch，Windows ASan 构建 stdlib 编译步骤中止，栈完整符号化）；修复=两处释放点经 `ModuleApiState::From` 还原拥有者类型，与 `new ModuleApiState` 配对；修复后 ASan 构建完整通过、stdlib 编译无错配（见 reviews/issues/issue_582_vm_native_api_delete_type_mismatch_20261229.md） |

## 审计轮新立（2026-12-30，#583–#593）

| # | 分类 | 风险 | 状态与摘要 |
|---|------|------|------|
| 583 | 构建/平台（Windows MSVC 构建断裂：os 适配器头文件使用未包含的 HANDLE，作业对象函数为内部链接） | 高 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）**HEAD `8bbf8df53` 在 Windows 构建主机上 os 模块编译失败（`modules/os/os_adapter.h:67` 的 `HANDLE` 未定义，C4430/C2146），临时补入 `windows.h` 后链接失败（`OsWinCreateKillOnCloseJob` 在 `os_adapter.cc:440` 被 `static` 前置声明，LNK2019）；两处均由提交 `6202dd7b8` 引入；Windows 实机验收在修复前无法进行**。守卫：`无（Windows 构建返回码即守卫）`（见 reviews/issues/issue_583_windows_msvc_os_adapter_handle_build_break_20261230.md）修复记录见 `reviews/issues/tofix_issue_583_resolved.md`。 |
| 584 | GC（cycle 进程模式下显式 gc.collect 不回收环） | 高 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）**`AL_GC_MODE=cycle` 下显式 `gc.collect("cycle")` 报告 completed、rounds 1、freed 0，不可达环存活；rc 与 full 模式下同一探针 freed 2；SPEC 守卫 `tests/SPEC/17_memory_governance/4_explicit_break/test_explicit_break.al` 在 cycle 模式下判负；根因方向是显式轮次不做新生对象修剪**。守卫：`tests/gc/test_gc_cycle_mode_explicit_collect.al`（见 reviews/issues/issue_584_cycle_mode_explicit_collect_noop_20261230.md）修复记录见 `reviews/issues/tofix_issue_584_resolved.md`。 |
| 585 | 编译器/VM（单参数自递归的直接调用指令在帧复用路径不关闭开上值） | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）**`V(n - 1)` 编译到 `InstCallDirectLocalConstSub`，帧复用分支不关闭开上值，闭包在递归返回后读到 0（递归前读到 200）；是 #573 修复遗漏的兄弟路径**。守卫：`tests/functions/test_closure_capture_direct_sub_recursion.al`（见 reviews/issues/issue_585_direct_sub_call_frame_reuse_upvalue_20261230.md）修复记录见 `reviews/issues/tofix_issue_585_resolved.md`。 |
| 586 | 编译器（类方法体内的嵌套函数互捕获环未被拒绝） | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）**方法体编译循环不调用 `RejectNestedCaptureCycles`，方法体内的 A/B 互引用环编译通过，200000 次创建后常驻内存比对照多约 40 MB；是 #487 修复遗漏的发射点**。守卫：`tests/error/test_class_method_nested_capture_cycle_reject.al`（见 reviews/issues/issue_586_class_method_nested_capture_ring_unrejected_20261230.md）修复记录见 `reviews/issues/tofix_issue_586_resolved.md`。 |
| 587 | 编译器（多赋值目标持有的匿名自引用环泄漏） | 中 | **tofix（2027-01-02 审计方验收不通过，维持 tofix）。原记录：tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）**`a, b = [function(){return a}, 1]` 不经过单目标赋值的匿名持有者登记，常驻内存 8 轮内没有重复；是 #524 修复遗漏的赋值形态**。守卫：`tests/error/test_anon_capture_ring_multi_target_leak_free.al`（见 reviews/issues/issue_587_multi_target_anon_capture_ring_leak_20261230.md）修复记录见 `reviews/issues/tofix_issue_587.md`。 |
| 588 | 内置函数（eval 与 exec 的代码串在首个 NUL 处静默截断） | 中低 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）**`EvalOrExec` 以 `c_str()` 取代码串，NUL 之后的语句不执行且无报错**。守卫：`tests/builtin/test_eval_code_string_nul.al`（见 reviews/issues/issue_588_eval_code_string_nul_truncation_20261230.md）修复记录见 `reviews/issues/tofix_issue_588_resolved.md`。 |
| 589 | 模块/退出处理器（未捕获的失败导入仍执行模块体的退出处理器） | 低 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）**导入方不捕获异常时，失败模块体登记的退出处理器在进程退出时运行一次；捕获形态已由 O-6 修复**。守卫：`tests/module/test_import_failed_exit_handler_uncaught.al`（见 reviews/issues/issue_589_uncaught_failed_import_exit_handler_fires_20261230.md）修复记录见 `reviews/issues/tofix_issue_589_resolved.md`。 |
| 590 | 容器/可追踪容器（clear 移除的子容器仍向父观察器上报） | 低 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）**SPEC §12.4 只规定 pop 与 remove 的脱离，clear 分支不脱离；先定论 SPEC 再决定实现**。守卫：`tests/list/test_container_observe_clear_detach.al`（见 reviews/issues/issue_590_container_observe_clear_no_detach_20261230.md）修复记录见 `reviews/issues/tofix_issue_590_resolved.md`。 |
| 591 | 内置方法/切片（str.slice 与下标切片对非整数边界静默按缺省处理） | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）**`"hello world".slice("1","4")` 返回整串，`a[1.0:4.0]` 返回整个列表；`list.slice` 已严格校验；是 #403 修复遗漏的同族站点**。守卫：`tests/string/test_string_slice_non_int_reject.al`（见 reviews/issues/issue_591_slice_non_int_bounds_silent_20261230.md）修复记录见 `reviews/issues/tofix_issue_591_resolved.md`。 |
| 592 | 内置方法/容器（filter 谓词返回容器或类实例时被当作真） | 低中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）**filter 以 `IsTruthy` 判定，条件语句以 `SlotConditionTruth` 判定，两者对容器与类实例的结果不同；SPEC 没有定义 filter 谓词结果的真值规则**。守卫：`tests/list/test_container_filter_truth_parity.al`（见 reviews/issues/issue_592_filter_truth_table_not_condition_table_20261230.md）修复记录见 `reviews/issues/tofix_issue_592_resolved.md`。 |
| 593 | 测试守卫/沙箱（pty 守卫的 Linux 分支写出不配平的策略；JSON 解析器没有缺陷） | 低 | **resolved（2027-01-02 审计方 non-issue 确认；原状态 tofix）。原记录：tofix（2026-12-30 开发方核查并修复守卫，待审计方验收；原状态 open）**：立案前提更正。发现单的 141 字节文档有两个 `{`、一个 `}`，不是合法 JSON，解析器拒绝它是正确行为；发现单列为解析成功的三种改动都把括号补成了两个。真实缺陷是 `tests/safety/test_safety_sandbox_pty.al` 的 Linux 分支写出的策略缺少闭合 `"fs"` 对象的 `}`，Linux 上探测策略被策略加载器拒绝，守卫因此误判沙箱可用。已补上该括号；`tests/json/test_json_parse_nested_policy_document.al` 按 SPEC §16 更正为"配平文档必须解析、畸形文档必须抛 JSONDecodeError"。解析器、策略加载器与 vendored cJSON 均未改动。修复记录见 `reviews/issues/tofix_issue_593_resolved.md`。 |

## 开发批新立（2026-12-30/31，#594–#610）

审计报告 2026-12-30 之后的开发批在三个平台的套件轮与 ThreadSanitizer 轮中发现的缺陷，以及审读实现时发现并修复的缺陷。
每张单的修复记录在各自的 `tofix_issue_N.md`。

| # | 分类 | 风险 | 状态与摘要 |
|---|------|------|------|
| 594 | 安全/能力门（Windows 上可执行名称规则不接受带 .exe 的可执行文件） | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方在 Windows 全量套件中发现并修复，待审计方验收）**：`CheckSpawn` 把裸名称规则与 basename 精确比较，Windows 的 shell 与系统可执行文件都带 `.exe`，`--allow-run=cmd` 对 `cmd.exe` 不命中，受治理的进程创建与显式 shell 选项被拒绝。修复为 Windows 上名称匹配不区分大小写并接受规则名加 `.exe`，SPEC 中英文同步。守卫 `tests/os/test_os_group_reclaim.al`、`tests/safety/test_safety_spawn_shell_gate.al`（见 reviews/issues/issue_594_windows_run_rule_exe_extension_20261230.md） |
| 595 | 测试守卫（严格沙箱策略守卫把 Windows 临时路径直接写进 JSON） | 低 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方在 Windows 全量套件中发现并修复，待审计方验收）**：守卫把含反斜杠的临时目录直接拼进策略文档，`\U` 是非法 JSON 转义，策略加载器正确拒绝，守卫在 Windows 上判负。修复为路径中的反斜杠换成斜杠，与其他沙箱守卫一致。守卫 `tests/safety/test_safety_sandbox_strict_policy.al`（见 reviews/issues/issue_595_sandbox_strict_policy_windows_path_escaping_20261230.md） |
| 596 | 测试守卫（verify 定时等待守卫推进时钟前不等子进程进入下一段等待） | 低 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方在 Linux 全量套件中发现并修复，待审计方验收）**：驱动进程在某一步日志出现后立刻推进虚拟时钟，子进程在日志之后才进入下一段等待，主线程被抢占时截止时间落在推进之后，双方互等到超时；Linux 上单独复跑 5 次 4 次判负。修复为推进前等待 50ms，顶层等待前增加就绪标记；两个平台各连续 20 次通过。守卫 `tests/cli/test_cli_verify_timed_waits.al`（见 reviews/issues/issue_596_verify_timed_waits_guard_race_20261230.md） |
| 597 | 测试基建（TLS 服务端夹具的文件名匹配用例通配，被当作用例执行并争用端口） | 低 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方在 macOS 全量套件中发现并修复，待审计方验收）**：`test_tls_server_child.al` 是 `test_tls_verify.al` 的服务端夹具，在 18443 端口启动 10 秒后自停的服务端；文件名匹配 `test_*.al`，每轮被当作用例执行并占端口 10 秒，快速轮次里与真正的用例争用端口，两边都出现绑定失败或握手失败。夹具改名为 `tls_server_child.al`，引用同步。守卫 `tests/http/test_tls_verify.al`（见 reviews/issues/issue_597_tls_server_fixture_run_as_test_20261230.md） |
| 598 | 测试守卫（两个 verify 守卫把输出重定向到 /dev/null，Windows 上命令不执行） | 低 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方在 Windows 全量套件中发现并修复，待审计方验收）**：`test_cli_verify_seed.al` 与 `test_cli_fault_window.al` 写死 `>/dev/null`、`2>/dev/null`，Windows 的 cmd 找不到该路径，子进程没有运行，守卫判负。修复为按平台选择空设备。守卫 `tests/cli/test_cli_verify_seed.al`、`tests/cli/test_cli_fault_window.al`（见 reviews/issues/issue_598_verify_guards_redirect_to_dev_null_20261230.md） |
| 599 | coroutine channel（select 落到自身条目上的交接值被缓冲区中更晚的值超越） | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方在 Linux 全量套件中发现并修复，待审计方验收）**：send 在缓冲区非空时仍把新值直接交给已登记的接收者；select 注册窗口复查轮的就绪扫描不看自己条目上已落地的交接值，取走缓冲区头部更晚的值，交接值被重新入队。修复为 send 只在通道为空时交接，select 就绪扫描先取自己条目上已落地的交接值。守卫 `tests/coroutine/test_channel_select_fifo_deadline.al`（见 reviews/issues/issue_599_channel_select_landed_handoff_overtaken_20261230.md）修复记录见 `reviews/issues/tofix_issue_599_resolved.md`。 |
| 600 | 测试基建（permission_broker 单元测试在 Windows 上无法构建） | 低 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-30 开发方在 Windows 全量套件中发现并修复，待审计方验收）**：用例的 Windows 分支没有在 MSVC 下编译过，`constexpr` 初始化 `INVALID_HANDLE_VALUE`、`u8string()` 转 `std::string`、`PROCESS_INFORMATION` 成员名、缺少 `<fcntl.h>`、向整数描述符写报告时误用接收连接的写函数，五类编译错误。逐项改写后 Windows 上构建并通过。守卫 `tests/ut/permission_broker/test_permission_broker.cc`（见 reviews/issues/issue_600_permission_broker_ut_msvc_build_20261230.md）修复记录见 `reviews/issues/tofix_issue_600_resolved.md`。 |
| 601 | 标准库 / http（流式 http.post 在接收线程收尾的窗口内漏掉队列中的分片，返回截断的响应体） | 中 | **tofix（2027-01-02 审计方验收不通过，维持 tofix）。原记录：tofix（2026-12-31 开发方修复完成，待审计方验收）**：恢复路径的排空循环在队列为空时退出，接收线程在这次退出与完成标志的读取之间又推入若干分片并置位完成标志，协程随后用已投递正文构造响应，这些分片既不投递给回调也不进入响应体。修复为读到完成标志且队列非空时再排空一轮；接收线程置位完成标志之后不再推入分片。守卫 `tests/http/test_http_post_streaming_large.al` 在 stress 调度环境单独复跑：Windows 210 次、Linux 150 次、macOS 150 次全部通过（见 reviews/issues/issue_601_stream_post_done_window_drops_chunks_20261231.md）修复记录见 `reviews/issues/tofix_issue_601.md`。 |
| 602 | 运行时 / 子进程环境（受治理运行在 Windows 上启动的子进程丢失 SystemDrive，外壳组件在工作目录下写出名为 `%SystemDrive%` 的目录） | 低 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方在 Windows 构建主机上发现并修复，待审计方验收）**：平台必需变量清单只有 `SystemRoot`；加载 Windows 外壳组件的子进程由 `SystemDrive` 推导 ProgramData 的位置，变量缺失时把该位置解析成字面文本并在当前目录下创建目录。修复为 `SystemDrive` 与 `SystemRoot` 同等列为平台必需变量，SPEC 中英文同步。守卫 `tests/os/test_os_child_platform_env.al`（修复前在 Windows 上判负，非 Windows 平台输出 SKIP）（见 reviews/issues/issue_602_windows_governed_child_systemdrive_20261231.md）修复记录见 `reviews/issues/tofix_issue_602_resolved.md`。 |
| 603 | 测试守卫 / 打包（打包入口守卫在受治理分支把自解压缓存写进仓库根目录） | 低 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方发现并修复，待审计方验收）**：受治理运行不把 `HOME` 交给子进程，自解压运行时在平台缓存目录无法确定时回落为当前目录下的 `alang-sfx`，守卫每运行一次就在仓库根目录留下一个解压目录。修复为守卫在受治理分支把 `AL_SFX_CACHE_DIR` 指向单独的临时目录并清理。守卫 `tests/cli/test_pack_entry_policy.al`（见 reviews/issues/issue_603_pack_entry_guard_sfx_cache_in_cwd_20261231.md）修复记录见 `reviews/issues/tofix_issue_603_resolved.md`。 |
| 604 | 运行时 / 原生模块接口（Call 的实参副本在被调函数抛出时泄漏；PendingError 的属性名悬垂；Release 不释放类值；Retain 空输出槽位崩溃） | 中 | **tofix（2027-01-02 审计方验收不通过，维持 tofix）。原记录：tofix（2026-12-31 开发方审读发现并修复，待审计方验收）**：`CallImpl` 的异常分支与让出分支返回前不释放调用作用域登记的实参副本，对象的引用永久滞留；`ApiPendingError` 交出指向已清空存储的属性名指针；`ApiRelease` 缺少类值分支；`ApiRetain` 对空输出槽位解引用。四处均已修复。守卫 `tests/native_module/test_api_probe_call_throw_retain.al`（修复前判负）（见 reviews/issues/issue_604_moduleapi_call_boundary_ownership_family_20261231.md）修复记录见 `reviews/issues/tofix_issue_604.md`。 |
| 605 | 标准库 / socket（`socket.unixConnect` 丢弃停泊结果，协程上下文之外调用时静默返回空值） | 低中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方审读发现并修复，待审计方验收）**：停泊未发生时 TCP 连接路径会取消连接并抛出 `OSError`，Unix 连接路径以 `(void)` 丢弃停泊结果直接返回空值，连接上下文泄漏。修复为与 TCP 路径同一形态（见 reviews/issues/issue_605_unix_connect_ignores_park_result_20261231.md）修复记录见 `reviews/issues/tofix_issue_605_resolved.md`。 |
| 606 | 运行时 / 协程调度（完成路径的所有权窗口在状态发布为 DONE 之后才打开） | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方审读发现并修复，待审计方验收）**：两个 DONE 路径先 `ForceState(CORO_DONE)` 再置位 `sliceFinishing`，其间被抢占时另一线程的 `FinishCoro` 读到窗口未开，在运行线程仍在写帧时释放它。修复为先打开窗口再发布 DONE；窗口为窄竞态，没有确定性守卫，`tests/coroutine` 四轮回归覆盖（见 reviews/issues/issue_606_done_path_window_after_done_publish_20261231.md）修复记录见 `reviews/issues/tofix_issue_606_resolved.md`。 |
| 607 | JIT / arm64（属性存储重做桩用指令计数修补空接收者分支） | 低中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方审读发现并修复，待审计方验收）**：`PatchBcondOffset` 的目标参数是字节偏移，`EmitAttrRedoStubs` 对空接收者分支传入指令计数，分支落到错误位置；x86 后端同一处正确。修复为改传 `CurrentOffset()`；该分支没有可达的确定性触发路径，`tests/jit` 四轮回归覆盖（见 reviews/issues/issue_607_arm64_attr_redo_null_branch_unit_20261231.md）修复记录见 `reviews/issues/tofix_issue_607_resolved.md`。 |
| 608 | GC（延迟销毁队列的判空读取没有持有它的互斥量） | 低 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方审读发现并修复，待审计方验收）**：`deferredFrees_` 由 `deferMutex_` 保护，两处排空循环的退出判断无锁读取 `deferredFrees_.empty()`，与并发 `DeferFree` 构成数据竞争。修复为新增 `HasDeferredDestroys()` 在锁内判空；`tests/gc` 四轮回归覆盖（见 reviews/issues/issue_608_deferred_destroy_queue_unlocked_read_20261231.md）修复记录见 `reviews/issues/tofix_issue_608_resolved.md`。 |
| 609 | 运行时 / 并发（Code 上的运行时缓存由工作线程无同步发布） | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方在 Linux 构建主机的 ThreadSanitizer 轮发现并修复，待审计方验收）**：`Code` 的 `cachedPlainMethodClosure`、`cachedClosure`、`cachedClassInitVars` 与终结器、`__equals` 的方法下标缓存在首次使用时由工作线程以普通读写惰性填充；两个 worker 同时首次触达同一个 `Code` 时，一个 worker 读到另一个 worker 尚未填完的对象，ThreadSanitizer 报告数据竞争（守卫在修复前连续 5 次退出码 66）。修复为原子发布：首个完整对象发布后只读，发布失败的一方销毁自己的对象并改用已发布的条目，已发布的闭包只在线程停止后释放；换模块的帧得到一个不入缓存的闭包。守卫 `tests/class/test_class_shared_cache_parallel_first_use.al`（见 reviews/issues/issue_609_code_runtime_cache_unsynchronized_publication_20261231.md）修复记录见 `reviews/issues/tofix_issue_609_resolved.md`。 |
| 610 | 测试守卫（test_co_intrinsic_direct 第 9 项在启动读协程之后才投喂输入） | 低 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2026-12-31 开发方在 Windows 构建主机的套件轮中发现并修复，待审计方验收）**：第 9 项先 `co readLine()` 再 `feedInput("hello")`。测试环境的标准输入已经处于文件结束，文件结束状态到达输入队列的时机不能与启动之后的投喂排序；读协程在文件结束状态生效后读取时按输入契约返回 `void`。Windows 的 stress 调度环境下直跑，两个构建分别判负 5/128 与 1/160，全量套件的 stress 轮判负一次。修复为直接形态在启动之前投喂，另加协程内部先投喂再读取的函数形态；修复后同一环境连续 160 次通过。守卫 `tests/coroutine/test_co_intrinsic_direct.al`（见 reviews/issues/issue_610_co_intrinsic_direct_guard_feeds_after_spawn_20261231.md）修复记录见 `reviews/issues/tofix_issue_610_resolved.md`。 |
| 611 | 语言演进（静态类型双模 2.0 方向：静态检查器、去守卫执行与 AOT） | 中 | **open（2026-12-31 需求方立项）**：纯动态解释执行之外以双模方式提供静态类型模式，承载 AUI 下游四项消费方诉求（判别类型穷尽检查/match、值类型 struct、泛型、AOT 静态编译）。语义草案级设计见 `design/static_typing_dual_mode_plan.md`（模式粒度、双模边界、表示层定论与 M1/M2/M3 分阶段）。动态模式语义不变；`reviews/issues/issue_474` 的语法类不做裁决维持，match 仅随静态模式引入。 | 
| 612 | 编译器 / 类成员存储（初始化器内的成员赋值按赋值序号写入声明序的属性槽，不按属性名） | 中 | **resolved（2027-01-02 审计方 non-issue 确认；原状态 tofix）。原记录：tofix（2027-01-01 开发方核查：立案前提不成立，守卫已按 SPEC 更正，待审计方验收；验收时建议处置为 non-issue）。原记录：open（2026-12-31 下游消费方发现）**：发现单实测表的六行结果全部是位置初始化器按声明顺序绑定实参。`ClassName(args)` 不调用 `Init` 方法（SPEC §7.2，`Init` 是普通方法），列表绑定到第一个声明的属性，字典绑定到第二个声明的属性（SPEC §7.2.3）；两种写法结果相同是因为两个 `Init` 方法体都没有执行。显式调用方法时，`this.attr = v` 与裸 `attr = v` 在三种声明顺序下都按属性名写入，解释执行与 JIT 模式结果相同。守卫按 SPEC 更正并改名为 `tests/class/test_class_init_method_plain_positional_binding.al`（通过），没有改动编译器与运行时（见 reviews/issues/issue_612_member_assignment_slot_mismatch_20261231.md，修复记录见 reviews/issues/tofix_issue_612_resolved.md） |
| 613 | 测试守卫 / 协程（mutex 契约守卫把通道发送停车期间的 waiting 状态当作互斥量停车） | 低 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2027-01-01 开发方立单并修复，待审计方验收）**：守卫用"会合之后句柄状态为 waiting"确认等待者已停在互斥量上。并行调度下会合唤醒可能落在发送者停车收尾阶段而被推迟，状态仍是 waiting，主协程读到的是通道发送的停车，于是提前放下一个到达宣告，或者在等待者仍在途中时断言。Windows 构建主机强制并行轮守卫判负一次（`all waiters parked`），争用下探针另有一次 `FIFO wake order` 判负。过期读取实测：Windows `AL_CO_MN=2` 下每 1000 次会合命中 7 到 12 次，macOS 默认调度 0 次。修复为逐个生成等待者，等待者唯一的等待是互斥量，轮询以单调时钟为上界；没有改动实现。守卫 `tests/coroutine/test_co_mutex_atomic_contract.al`（见 reviews/issues/issue_613_co_mutex_contract_guard_park_ambiguity_20270101.md，修复记录见 reviews/issues/tofix_issue_613_resolved.md） |
| 614 | 编译器 / 表达式（括号三目表达式后的成员调用以 else 分支的值为接收者） | 中 | **resolved（2027-01-02 审计方验收通过；原状态 tofix）。原记录：tofix（2027-01-01 开发方修复完成，待审计方验收）**：`(cond ? a : b).Method(x)` 的接收者总是 `b`。根因在字节码优化 pass `CallMethodImmFusionPass`：它把 else 分支的 `LoadLocal` 与 `CallMethodImm` 融合，没有检查窗口内是否有跳转目标；then 分支的 `Jump` 落在窗口内部，融合后两条分支都跳过接收者装载，融合指令固定读取 else 分支的局部变量，then 分支压入的值留在栈上。修复为融合前检查窗口内的跳转目标。守卫 `tests/operators/test_ternary_receiver_method.al`（修复前判负）与开发方补充的 `tests/operators/test_ternary_receiver_method_shapes.al`（修复前报 `TypeError: type() requires exactly 1 argument`）修复后都通过（见 reviews/issues/issue_614_ternary_receiver_member_call_20270101.md，修复记录见 reviews/issues/tofix_issue_614_resolved.md） |

## 开发批（2026-12-30/31，审计报告 2026-12-30 的驳回单与未验收单处置，套件轮与 ThreadSanitizer 轮的新发现）

审计报告 2026-12-30 验收不通过的 11 张单全部处置。阻塞项是文档或测试基建的 7 张已补齐并重新送验：`SPEC_en.md` 的终结器
规则、类方法形态与字节码模块章节（#293、#442、#534、#403），`SPEC_zh.md` 的协程标识符顺序说明（#549），`(void)` 强制
转换违规的移除（#487），缺失的修复单文件（#573、#574）。审计轮新立的 #583–#593 在 2026-12-30 修复。

本轮没能完成验收的 5 张补齐了平台证据。#545 的观察器回调守卫在 Windows 构建主机的 stress 调度模式下 3 次运行都在 7 秒
内结束。#178 的四个 Windows 专属用例逐项复跑通过，其中 pty 用例按设计跳过。#512 与 #575 在 Windows 的强制并行模式下
`io`、`os` 类目连续 5 轮每轮 72 项通过。#581 的显示拒绝守卫在交互式会话的提升权限任务中通过。#494 的 Linux ASan 判据
轮执行：六个拒绝用例退出码都是 1，没有 sanitizer 报告。

#218 的根因在单元测试自身：`Run` 的结果槽位是一个 int64 装箱对象，在 `delete vm` 之后才析构。测试改为先释放结果再销毁
VM，Windows 上 `async_preempt` 20 项通过，`tests/run.ps1` 不再跳过它。

三个平台的套件轮新立 #594–#600：Windows 可执行名称规则、严格沙箱策略守卫的路径转义、定时等待守卫的推进竞态、TLS
夹具文件名、verify 守卫的空设备重定向、select 交接值、permission_broker 单元测试的 MSVC 构建。审读实现新立 #601–#608：
流式 `http.post` 收尾窗口漏分片、Windows 子进程环境丢失 `SystemDrive`、打包入口守卫的解压目录、原生模块接口 Call 边界
的所有权、`socket.unixConnect` 丢弃停泊结果、协程完成路径的所有权窗口、arm64 属性存储重做桩的分支目标、延迟销毁队列
的无锁判空。Linux 构建主机的 ThreadSanitizer 轮新立 #609：`Code` 上五个惰性填充的运行时缓存没有同步发布。Windows 的
stress 调度轮新立 #610：`test_co_intrinsic_direct` 第 9 项在启动读协程之后才投喂输入。

各单的验证记录写在 `tofix_issue_N.md`。#609 修复后 macOS 与 Linux 的 release 全量套件七个模式轮全部通过；Windows 的主轮、
单 worker 轮与 SPEC 通过，强制并行轮与 stress 轮各有一个与本修复无关的用例判负（#610 的守卫，以及一处没有定位的偶发，
见 `tofix_issue_609_resolved.md`）。ThreadSanitizer 构建下 #609 的守卫由判负转为通过，基准的 `class_instantiate` 与
`inherit_call` 与基线表在同一个波动范围内。

全部单处置完毕后在 `02eb0132a` 做三平台最终全量回归，全部通过：macOS 主轮 1813、单 worker 1775、强制并行 1774、stress
345、三个 GC 轮各 95，SPEC 476/476；Linux 主轮 1812、单 worker 1775、强制并行 1774、stress 345、三个 GC 轮各 95，SPEC
主轮与缓存加载轮各 476/476；Windows（SYSTEM 任务）主轮 1809、单 worker 1774、强制并行 1774、stress 344，三个模式轮的
SPEC 各 476/476，内存套件通过（此前一次运行因两个套件实例重叠而作废，判负均为重叠产物）。#610 的守卫在三个平台的环境
矩阵中全部通过，Windows stress 环境 160 次连跑通过。

## 开发批（2027-01-01，「解决未解决问题单」指令：全部 open 单盘点）

状态为 open 的 11 张单逐张盘点。两张完成处置，状态改为 tofix；其余 9 张维持 open，原因逐张列在下面。盘点期间的 Windows
套件轮暴露了一个守卫竞态，立 #613 并修复。

#612 的立案前提不成立。`ClassName(args)` 是初始化器调用，位置实参按属性声明顺序绑定，命名实参按名字绑定，构造过程不调用
任何方法，`Init` 是普通方法。发现单实测表的六行结果全部与位置绑定一致。显式调用方法时，成员存储在 `this.attr = v` 与裸
`attr = v` 两种写法、三种声明顺序下都按属性名写入。守卫按 SPEC 更正并改名为
`tests/class/test_class_init_method_plain_positional_binding.al`，提交 `bf8e1501f`；验收时建议处置为 non-issue。修复记录见
`reviews/issues/tofix_issue_612_resolved.md`。

#431 的修复（`ad428b407`，2026-12-04）此前只有发现单内的修复记录，修复单文件缺失，发现单的状态行仍为 open。本次补建
`reviews/issues/tofix_issue_431_resolved.md`，状态行与本表对齐，提交 `84eeb06f6`。

#613 是本次新立的守卫单。`tests/coroutine/test_co_mutex_atomic_contract.al` 在 Windows 构建主机的强制并行轮判负一次。守卫用
会合之后的 `waiting` 状态确认等待者已停在互斥量上，而会合唤醒在并行调度下可能被推迟，读到的 `waiting` 是通道发送的停车。
守卫改为逐个生成等待者并以单调时钟为轮询上界，提交 `a65e63aef`。

#614 是盘点期间审计方新立的编译器单：`(cond ? a : b).Method(x)` 的接收者总是 `b`。根因在字节码优化 pass
`CallMethodImmFusionPass`，它把 else 分支的 `LoadLocal` 与 `CallMethodImm` 融合，没有检查窗口内是否有跳转目标。修复为融合前检查
窗口内的跳转目标，没有跳转进入窗口的调用照常融合，提交 `83688ec35`。

验证（release 构建，三个平台各自构建后运行，`--fresh`）：

| 树 | 类目 | macOS | Linux | Windows |
|---|---|---|---|---|
| `84eeb06f` | class、module、functions | 主轮、单 worker 轮、强制并行轮各 204/204 | 同左，各 204/204 | 同左，各 204/204 |
| `a65e63aef` | coroutine | 主轮、单 worker 轮、强制并行轮、stress 轮各 194/194 | 同左，各 194/194 | 同左，各 194/194 |
| `83688ec35` | operators、jit、class、functions | 主轮、单 worker 轮、强制并行轮各 277/277 | 同左，各 277/277 | 同左，各 277/277 |

Windows 构建主机上的复核（树 `84eeb06f`）：

| 单 | 复核内容 | 结果 |
|---|---|---|
| #172 | `AL_SLAB_TRAP=1 AL_GC_THRESHOLD=1 AL_SLAB_TRAP_ROUNDS=3` 下 `tests/gc/test_gc_slab_trap_churn.al` 10 轮 | 全部通过，没有金丝雀与崩溃输出 |
| #134 | `tests/pty/test_pty_conpty_startup_key_delivery.al` 与 `test_pty_conpty_repaint_key_delivery.al` 各 10 轮 | 全部通过 |
| #561 | `tests\run.ps1 -only coroutine -fresh` 四轮 | `test_channel_select_fifo_deadline.al` 四轮都通过；强制并行轮另一个守卫判负一次，立 #613 |
| #241 | 上述四轮的日志；macOS 上 40 个读取 `.state` 的用例在 `AL_CO_SCHED_STRESS=on AL_CO_MN=2` 下各 10 轮 | 日志里没有 `[LOADATTR-DIAG]` 行；400 次运行全部通过 |

维持 open 的 9 张单与原因：

| 单 | 维持 open 的原因 |
|---|---|
| #134 | 发现单的结论是 Windows ConPTY 宿主侧的输入丢失，本仓库内没有可修复的代码，最终结论待下游端到端测试会话 |
| #172 | 症状只在 Windows 上出现，三个日期累计 25 轮未复现；是否按现象消失处置由审计方裁定 |
| #279 | 2026-12-28 的实测把原因归到下游 AUI 仓的测试工具，修复面不在本仓库 |
| #561 | Windows 模式轮单次翻转的观察项，继续收集 |
| #423 | 需要宿主应用两小时以上的长跑复测，本仓库内只有等价守卫 |
| #241 | 2026-11-02 以来的重建变体、TSan 轮与压力探针都没有复现，原始脚本已丢失；诊断护栏留在套件轮内 |
| #253 | 设计记录，两次实现尝试都已回退，暂缓实施的条件写在发现单内 |
| #475 | 设计项，SPEC §15.2 写明了代码表只增不减的限制 |
| #611 | 语言演进需求登记单，按 M1/M2/M3 分阶段，设计文档在 `design/` |

## 审计轮新立（2027-01-02，#615–#619）

审计报告 2027-01-02 在最新代码上验收问题单时发现的缺陷。每张单配一个仓库内守卫，守卫在立案时直跑确认判负。

| # | 分类 | 风险 | 状态与摘要 |
|---|------|------|------|
| 615 | 运行时 / 原生模块接口（`PendingError` 的属性名指针随副本数组扩容失效） | 中 | **open（2027-01-02 审计方发现，守卫已写入仓库，修复前判负）**门控运行中，回调经 `array.apply` 的原生调用边界抛出的 `CapabilityError` 丢失 `.resource` 属性，直接捕获时两个属性都能读到。`ApiPendingError` 把属性名复制进 `std::vector<std::string>` 并在每次加入后立刻保存 `back().c_str()`，第二个属性触发扩容，第一个短字符串对象被移动，保存的指针指向已释放的存储。由修复提交 `cd5b28841` 引入。守卫 `tests/array/test_array_apply_callback_capability_attrs.al`（见 reviews/issues/issue_615_pending_error_multi_attr_name_pointer_stale_20270102.md） |
| 616 | 运行时 / 内置函数（`isinstance` 对类对象参数按类名匹配） | 低中 | **open（2027-01-02 审计方发现，守卫已写入仓库，修复前判负）**两个模块各定义一个同名类时，一个模块的实例对另一个模块的类做 `isinstance` 返回 true，类型描述符形式相同。实现按类名比较，注释写明名字比较只服务于没有类代码条目的记录，代码没有加这个前提。守卫 `tests/class/test_class_isinstance_cross_module_same_name.al`（见 reviews/issues/issue_616_isinstance_cross_module_same_name_class_20270102.md） |
| 617 | 编译器 / 闭包环检测（匿名函数字面量被三目或短路运算包裹时绕过持有者名登记） | 中 | **open（2027-01-02 审计方发现，守卫已写入仓库，修复前判负）**`a = true ? function() { return a } : 0`、`a, b = [true && function() { return a }, 1]` 等四种形态每次创建滞留约 125 字节，`gc.collect("cycle")` 与 `gc.collect("full")` 都不回收；直接字面量与括号形态不滞留。是 #524 与 #587 修复遗漏的包裹形态。守卫 `tests/error/test_anon_capture_ring_wrapped_literal_leak_free.al`（见 reviews/issues/issue_617_anon_capture_ring_wrapped_literal_retention_20270102.md） |
| 618 | 标准库 / http（连续调用流式 `http.post` 时协程被陈旧唤醒恢复，读取已释放的请求上下文） | 高 | **open（2027-01-02 审计方发现，守卫已写入仓库，修复前判负）**一个协程连续发起带 `chunkCb` 的 `http.post`，数百次后进程以 SIGSEGV 或 SIGBUS 结束，栈为 `HttpPost` → `HttpMakeResponseObject` → `HttpUtf8Sanitize`；或抛出 `std::bad_alloc`；不崩溃的运行里偶见响应体缺少末尾分片。连续 1000 次的运行 6 次里 5 次判负，每次之间停顿 5 毫秒后不再崩溃但截断仍出现。守卫 `tests/http/test_http_post_streaming_back_to_back.al`（见 reviews/issues/issue_618_stream_post_back_to_back_stale_wake_uaf_20270102.md） |
| 619 | 运行时 / 原生模块接口（类值参数不进调用作用域登记表，每次调用泄漏一个函数引用） | 中 | **open（2027-01-02 审计方发现，守卫已写入仓库，修复前判负）**把类值传给原生函数时，`ConvertVmSlotToLangSlot` 为类值新建函数引用并保留类可调用对象，但 `RegisterScopeHandout` 与 `ReleaseHandoutResource` 的类型分支没有类值，调用作用域结束时这个引用不释放。每次调用泄漏 104 字节，`gc.collect("full")` 不回收；macOS release 每 50000 次调用常驻内存增长约 5.5 MB，Linux ASan 下 2000 次调用报 2000 个对象泄漏。守卫 `tests/native_module/test_native_module_class_arg_leak_free.al`（修复前退出码 1）。由提交 `079d9772e` 引入。 |
