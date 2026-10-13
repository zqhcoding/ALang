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
| 23 | 编译期类型校验深度 | 中 | **resolved**（2026-09-11 验收通过） | `dict[K,V]` 参数不校验（定案：校验；SPEC §18.4 已声明目标态） | 2026-09-10 | tests/type_annot/test_dict_param_validation.al（已转正） |
| 24 | VM stdin 输入路径 | 高 | **resolved**（2026-09-11 验收通过） | macOS kqueue 对常规文件 stdin 无 EOF 边沿 → 四读路径挂起；readLine 终止符跨平台不一致 | 2026-09-10 | tests/io/test_readraw_*.al、test_readline_invalid_utf8.al（已转正） |
| 25 | 编译期类型校验完整性（#19 延伸） | 低 | **resolved**（2026-09-11 验收通过） | 参数化注解参数名不查合法性（`list[foo]` 放行）+ 多参位置形态溢出元素不校验 + 嵌套参数仅查一层 | 2026-09-11 | tests/type_annot/test_param_name_legality.al、test_positional_overflow.al、test_nested_param_legality.al、test_nested_param_case_guide.al、test_nested_param_mismatch.al、test_nested_param_ok.al（已转正） |
| 26 | VM stdin 输入路径（#24 同族） | 中 | **resolved**（2026-09-11 验收通过） | 非常规文件字符设备 stdin（`< /dev/null` 类）四读路径 EOF 挂起——kqueue 接受 char 设备注册但永无 EOF 边沿；静态核实为既有限缺口（修复前后一致），非 #24 回归 | 2026-09-11 | tests/io/test_stdin_devnull_eof.al（自含 os.popen 守卫，已转正）；见 `issue_26_devnull_stdin_eof_hang_20260911.md` 与 `tofix_issue_26.md` |
| 27 | 编译期类型校验完整性（#19/#25 同域延伸） | 低 | **resolved**（2026-09-11 验收通过） | multi-assign 带注解目标完全跳过 mismatch 校验（flat 与嵌套均静默放行），与单变量声明/声明后赋值路径分叉；静态核实为史前缺口（a286ee88 仅替换解析块，store 发射未动，非其引入），不在 #25 声明范围 | 2026-09-11 | tests/type_annot/test_multiassign_annot_mismatch.al、test_multiassign_annot_nested_mismatch.al、test_multiassign_annot_reassign_mismatch.al、test_multiassign_annot_ok.al（已转正）；SPEC §3.2.1 已刷新；见 `issue_27_multiassign_annot_mismatch_20260911.md` 与 `tofix_issue_27.md` |
| 28 | 编译器崩溃（类继承×原生类） | 高 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | `class MyErr(Exception) {}` 仅定义即 SEGFAULT（原生基类 classCodeIndex 哨兵被解引用） | 2026-09-11 | 复现命令内嵌于 issue 单（无守卫） |
| 29 | 原生模块崩溃/契约失守（fs.walk） | 高 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | fs.walk 根级 EACCES → terminate() abort；子级 EACCES 静默截断遍历（SPEC 承诺 PermissionError/跳过均未兑现） | 2026-09-11 | 复现命令内嵌于 issue 单（无守卫） |
| 30 | 虚拟机运行时 bug（异常×模块帧） | 高 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | 模块顶层 catch 中裸 `throw` 重抛丢失当前异常（SystemExit 退出码不传播，降级空 RuntimeError exit 1） | 2026-09-11 | 复现命令内嵌于 issue 单（无守卫） |
| 31 | SPEC 一致性（§4.2 强制表） | 中高 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | bool 算术"视为 0/1"实为 TypeError；列表行与特殊行为互斥+list+标量追加未记载；比较表 570 行损坏 | 2026-09-11 | reviews/spec_audit_20260911.md §BC2 |
| 32 | SPEC 一致性（优先级/措辞族） | 中 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | &&/\|\| 实为两档；§15"最低"重复；链式比较标题误导（静默 (a<b)<c）；带余除法术语等 | 2026-09-11 | reviews/spec_audit_20260911.md §E |
| 33 | SPEC 一致性（I/O 运算符） | 高 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | §4.8.2/§16.7 主示例 `name = >:input` 不可用（赋值目标静默丢弃）；input() 与 >: x 差异未区分 | 2026-09-11 | reviews/spec_audit_20260911.md §BC1 |
| 34 | SPEC 一致性（迭代章） | 中 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | range 非惰性；for-in 抛 TypeError 非 RuntimeError；continue 残句；函数作用域 import 遮蔽例外 | 2026-09-11 | reviews/spec_audit_20260911.md §BC3 |
| 35 | SPEC 一致性（默认参数） | 中 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | `F(a=1,b)` 实为合法；void 技巧需显式传 void；fstr 默认值实为支持；6.2.2 编号断档 | 2026-09-11 | reviews/spec_audit_20260911.md §BC4 |
| 36 | SPEC 一致性（类章） | 中 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | type(e).name 四处两说（§27.7 示例按原文必失败）；原生类命名参数实为支持；私有仅 this 接收者 | 2026-09-11 | reviews/spec_audit_20260911.md §BC12 |
| 37 | SPEC 一致性（容器示例） | 中 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | §8.7/§10.5/§11.3 示例函数名大小写 9 处 NameError；reduce 16→25；§11.3.13 集合漏引号 | 2026-09-11 | reviews/spec_audit_20260911.md §D |
| 38 | SPEC 一致性（字符串/切片） | 中 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | dict.slice(start,end,step) 不存在（仅键列表）；strict decode 抛 ValueError 非 RuntimeError | 2026-09-11 | reviews/spec_audit_20260911.md §BC5 |
| 39 | SPEC 一致性（模块体系） | 中低 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | 路径导入实会回退入口目录（§12.1.13 为假）；§12.2 缺 `;`；shebang 自相矛盾；参数注解仅语法 | 2026-09-11 | reviews/spec_audit_20260911.md §E |
| 40 | SPEC 一致性（socket 模块） | 高 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | setSockOpt/getSockOpt 虚构 API 4 处；tcpSend/udpBind 双模式误标；OverflowError 无支撑 | 2026-09-11 | reviews/spec_audit_20260911.md §BC6 |
| 41 | SPEC 一致性（http 模块） | 高 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | http.get `headers` 参数不存在；客户端函数"全阻塞"误标；serve"永不恢复"对 handler 模式不成立 | 2026-09-11 | reviews/spec_audit_20260911.md §BC7 |
| 42 | SPEC 一致性（re/math） | 中 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | `\w \d \s` 未开 UCP 仅 ASCII（"按码点处理"失实）；math 概括句与自身函数表矛盾 | 2026-09-11 | reviews/spec_audit_20260911.md §E |
| 43 | SPEC 一致性（fs/path） | 高 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | readFile BOM/touch mtime 未实现；expandUser 抛 OSError vs "原样返回"；isLink 反述；readLine 4KB；path.sep 恒 `/`；§12.3.0 ResolvePath 自相矛盾 | 2026-09-11 | reviews/spec_audit_20260911.md §BC8 |
| 44 | SPEC 一致性（time/os/sys/argv） | 中 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | pty sleep(100) 旧语义；popen ProcessError 矛盾；getTermSize/chmod/ppid/os.sleep 失实；`--` argv 规则过宽；argv[0] 绝对路径 | 2026-09-11 | reviews/spec_audit_20260911.md §E |
| 45 | SPEC 一致性（环境变量/logging） | 中低 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | getEnv 未设置返 void 非 ""；ALANG_DUMP_DIR 未记载；§12.4.1 私有注记否定 §7.10；根日志器默认未更新 | 2026-09-11 | reviews/spec_audit_20260911.md §E |
| 46 | SPEC 一致性（pty/debug） | 中 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | Windows 未注册 fileno/readBytes；read 上限 65535 非 65536；§12.3.13/14 编号倒置；占位引用 | 2026-09-11 | reviews/spec_audit_20260911.md §E |
| 47 | SPEC 一致性（协程） | 中 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | §13.3 与 §13.7 输入语义两说（实现=WAITING 事件驱动，非 SUSPENDED）；状态表漏 yield 来源 | 2026-09-11 | reviews/spec_audit_20260911.md §BC10 |
| 48 | SPEC 一致性（§18 内置函数） | 中 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | assert/input()/print sep-end/dict 奇参 TypeError/open 需 import/eval 不可捕获/any-all 缺失/yield 误称等 | 2026-09-11 | reviews/spec_audit_20260911.md §BC11 |
| 49 | SPEC 一致性（异常目录） | 中 | **resolved**（2026-09-12 修复闭环，见文末专项小节） | 除零消息 "should not div 0"；catch RuntimeError 迁移注记误导；strerror/.signal 无实现；§27.7 小写断言必失败 | 2026-09-11 | reviews/spec_audit_20260911.md §E |
| 50 | SPEC 一致性（架构文档） | 高（文档） | **resolved**（2026-09-12 修复闭环，见文末专项小节） | §22.3 Slot 标签表 4 值错位+缺 7 行；§21.3 strVal 注释诱导 double-free；§20.1 旧哈希描述；JIT 寄存器 8/10；约 15 处陈旧行号 | 2026-09-11 | reviews/spec_audit_20260911.md §BC9 |
| 51 | 编译器正确性（loop patching × 嵌套函数） | 高 | **resolved**（2026-09-15 蓝军验收通过） | 循环体内嵌套/匿名函数中的 break/continue 跨 code object 改写外层指令 offset → 运行期 `IndexError: constant pool index N out of bounds`（报错位置错位、任何调用前即崩）；期望编译期拒绝 | 2026-09-13 | tests/control_flow/test_break_in_nested_func.al、test_break_in_anon_func.al（守卫已转正） |
| 52 | 编译器/VM 正确性（loop jump × try handler） | 高 | **resolved**（2026-09-15 蓝军验收通过） | try 体内 break/continue 弹掉该 try 的 handler，循环后同 try 区域内 throw 逃逸 catch（continue 末轮同族）；handler 生命周期应限于循环体内部自开的 try | 2026-09-13 | tests/control_flow/test_break_in_try_body.al、test_continue_in_try_last_iter.al（守卫已转正） |
| 53 | 编译器正确性（隐式 return 判定） | 高 | **resolved**（2026-09-15 蓝军验收通过） | 全部 return 路径位于 if 内（无尾部 return）的函数缺隐式 void return → false 路径帧回收不压值，调用方 `RuntimeError: stack is empty`（§5.4.6 违反） | 2026-09-13 | tests/functions/test_implicit_void_return.al（守卫已转正） |
| 54 | 编译器正确性（range 特化 lowering） | 中 | **resolved**（2026-09-15 蓝军验收通过） | `for i : range(n)` 1 参特化每轮重估上界（活上界）且元素即计数器（体内赋值截断循环）——违反 §5.2.3 物化语义、与 2 参快照形态分叉 | 2026-09-13 | tests/control_flow/test_range_single_form_semantics.al（守卫已转正） |
| 55 | VM 正确性（条件真值 × NUL 字符串） | 低 | **resolved**（2026-09-15 蓝军验收通过） | 真值判断用 strlen，NUL 开头的非空字符串判 falsy（`"\x00"` len=1 → falsy）——违反非空即真；#12 strLen 已贯通，真值为遗漏站点 | 2026-09-13 | tests/control_flow/test_nul_string_truthiness.al（守卫已转正） |
| 56 | VM 正确性（协程异常传播契约）+ spec-ambiguous | 中 | **resolved**（2026-09-15 蓝军验收通过） | 故障协程三形态：① `.result` 非幂等（第二次返回原始异常值不重抛）② 无人观察的故障在调度点杀死进程、可捕性竞速 ③ 无故障态标识（done 混同）；§13.6 未定义 (b)(c) | 2026-09-13 | tests/coroutine/test_coro_fault_result_idempotency.al（FAIL）+ test_coro_fault_unobserved_fatal.al（现状钉，PASS）+ 2 SPEC 看护（已落盘） |
| 57 | 错误消息质量（#14 同族）× 解析器 | 低 | **resolved**（2026-09-15 蓝军验收通过） | 位置实参跟随关键字实参仅 `warning:` + 静默致命 rc=1（无错误消息）；SPEC §6.3.5 定性编译错误 | 2026-09-13 | tests/functions/test_positional_after_keyword.al（守卫已转正，消息去前缀） |
| 58 | 解析器语法覆盖（后缀调用 × 下标） | 低 | **resolved**（2026-09-15 蓝军验收通过） | `arr[0]()` / `d["k"](21)` 解析错误（`can not handle token: ( `），`(arr[0])()` 括号绕行可用——函数一等值链路在解析层断开 | 2026-09-13 | tests/functions/test_subscript_call.al（守卫已转正） |
| 59 | SPEC 歧义（作用域/函数语义四处） | 低 | **resolved**（2026-09-15 蓝军验收通过） | A1 块级作用域=函数级模型未声明；A2 容器参数引用语义未声明；A3 extern 未知名字=创建全局未定义；A4 for-in 元素复用既有绑定未声明——均已钉测 | 2026-09-13 | tests/control_flow/test_block_scope_visibility.al、test_shadowing_basics.al、tests/functions/test_container_param_semantics.al、test_extern_edges.al（全部 PASS） |
| 60 | VM 资源生命周期（退出路径 × 原生附属数据） | 低 | **resolved**（2026-09-15 蓝军例外授权合入析构器修复；LSan 终验 0 泄漏 + 基线对照闭环） | `Object` 无显式析构器，裸 `new WaitGroupData` 仅由 UnrefChildSlots/ClearChildSlots 释放；ReleaseAll（~VM）跳过二者 → 存活至退出的 waitGroup 泄漏 4×32B | 2026-09-15 | tests/coroutine/test_waitgroup.al（LSan 守卫） |
| 61 | 原生模块资源生命周期（socket 句柄无 finalize） | 低-中 | **resolved**（2026-09-15 红方修复 `96bd9247`（历史重写前 `799b03de`）：udpBind 容器化 + tcpListen 命名空间注册表关停扫除，fire-and-forget 语义保留；蓝军验收 0 泄漏） | `tcpListen`/`udpBind` 返回裸 PTR `SocketContext`（无 `__finalize`），持有至退出或丢弃未 close 即泄漏 128B/个 + fd | 2026-09-15 | tests/socket/test_hold_listener_exit.al、test_hold_udp_exit.al、test_handle_container_semantics.al |
| 62 | 原生模块资源生命周期（sys init strdup） | 低-中 | **resolved**（2026-09-15 红方修复 `1b4c5dcb`（历史重写前 `f82351a7`）：SysExecutablePath 返回 std::string，内部值不过 MakeString；纪律写入 SPEC §21.6，蓝军验收 0 泄漏） | `LangModuleInit → SysPath → SysExecutable → ApiMakeString`（strdup）返回字符串无所有权接管——每次 `import sys`（含经 stdlib 传递，如 logging）泄漏 39B；行为面无损（release rc=0） | 2026-09-15 | tests/functions/test_keyword_args.al（既有测试即复现，Linux ASan + 门禁） |
| 63 | 原生模块资源生命周期（MakeString/MakeBytes 孤儿 × 九类 + harness 缺口） | 低-中 | **resolved**（2026-09-15 红方五提交修复九类 + harness `ldd` 预载缺口（`1d72f0af`/`feb65c91`/`17486d4f`/`6e17c3e3`/`34d623a4` + `bcc1983b`/`d01d4a76`）；2026-09-16 蓝军验收：代码审核 + Linux 权威门禁独立复跑泄漏命中 0、843/845（2 项既有抖动独立复跑过）+ SPEC 357/357） | 两层根因：① MakeString/MakeBytes 堆副本未登记调用范围跟踪集合，未转换孤儿槽泄漏（ThrowTypedErrorEx 扩展属性 strdup、fs readBytes 中转等——即 SPEC §21.6 规则 7 异常豁口的实现缺口）；② 模块侧退出/异常竞态九类（pcre2 异常跳 free、http marshal/in-flight worker、fs 异步上下文孤儿、覆盖孤儿 ×2、errorType strdup 字面量） | 2026-09-15 | 泄漏门禁即回归面（Linux ASan 默认判定、无豁免）；九类逐栈归因见 `issue_63_makestring_makebytes_orphan_leak_20260915.md` 与 `tofix_issue_63_resolved.md` |
| 64 | 编译器正确性（AugAssign 下标目标） | 高 | **resolved**（2026-09-18 红方修复 `49d2b81f`；2026-09-19 蓝军验收通过，守卫转正） | `a[0] += 5` / `a[i] *= 10` / `d["x"] += 2` / `d[k] += 7` 全部编译运行成功但静默丢弃计算结果、目标不更新——CompileAugAssign 无 Subscript 分支落空返回 | 2026-09-17 | tests/operators/test_augassign_subscript.al（已转正） |
| 65 | VM 容器语义（InstStoreSubscript 写路径） | 高 | **resolved**（2026-09-18 红方修复 `ee50476e`；2026-09-19 蓝军验收通过，守卫转正） | 三缺陷同根：负越界下标写静默钳 0（读路径抛 IndexError，读写分叉）；正下标无上界自动扩容（`b[1000000]=7` 单语句撑百万元素）；扩容填充 `<invalid>` 槽进入用户数据（int 模式填 0，两模式不一致）——修复后负越界抛 IndexError、扩容填 0、加 1M 上限 | 2026-09-17 | tests/array/test_list_store_oob.al（已转正） |
| 66 | VM 容器方法（min/max × sort 排序矛盾） | 中 | **resolved**（2026-09-18 红方修复 `fc44d17f`；2026-09-19 蓝军验收通过，守卫转正） | 混合列表 min()/max() 用 SlotType 枚举 tag 序（bool<int<float<str），与 sort() 的 SPEC 规则 int<float<string<bool 矛盾：`[3,1.5,"b",true,"a",2].min()` → true、max() → "b"——修复为共享 typeRank 比较器 | 2026-09-17 | tests/array/test_list_minmax_typerank.al（已转正） |
| 67 | VM 迭代协议（for-in × dict） | 中 | **resolved**（2026-09-18 红方修复 `605aee73`；2026-09-19 蓝军验收通过，守卫转正 + SPEC §5.2.2 五形态同步） | `for k : d` 直接迭代被拒（TypeError），SPEC §10.4 明文按插入序产出键；`iter(d)` 可用证明协议已存在仅分发未覆盖——修复为游标直入插入序条目存储；set 维持拒绝（§5.2.2 封闭清单）；阶段 5 拒绝钉测按 tofix 流程同步 | 2026-09-17 | tests/dict/test_dict_for_in_direct.al（已转正）+ tests/control_flow/test_forin_dict_set_reject.al（同步） |
| 68 | 内置函数（str × float 渲染分叉） | 中 | **resolved**（2026-09-18 红方修复 `c1dba000`；首轮阻塞于 conv_int_str +555% 性能回归，`21a100d8` 恢复 int 快路径后 2026-09-19 蓝军验收通过） | str(float) 用 std::to_string（%f 定长 6 位），SPEC §18.6 明文用 ToString：`str(4.0)`="4.000000" 而 print/插值/fstr="4"、`str(1e20)` 定长 26 字符——统一走 ToString；两个 %f 旧断言按授权同步 | 2026-09-17 | tests/builtin/test_str_float_tostring.al（已转正） |
| 69 | VM 容器语义（dict/set 键合法性） | 中 | **resolved**（2026-09-18 红方修复 `2599f701`；2026-09-19 蓝军验收通过，守卫转正，mem_suite 连带同步 `2ad95e11`） | 嵌套 list 键/元素在 dict()/set()/字面量/下标写全部被接受（SPEC §18.6 明文 TypeError）；身份 hash 使内容相等查找 miss、变异键搁浅条目——统一合法性谓词覆盖全部五处分发点（含两条快路径 + BUILTIN_ADD 融合指令），bytes/type 键转正 | 2026-09-17 | tests/dict/test_dict_list_key_reject.al（已转正） |
| 70 | VM 语义一致性（not × 条件真值分叉） | 中低 | **resolved**（2026-09-18 红方修复 `8fde977a`；2026-09-19 蓝军验收通过，守卫转正） | `not ""` 抛 TypeError 而条件上下文空串为 falsy（InstUnaryNot 仅 bool/int/float，InstJumpFalse 另支持 str/bytes）——提取共享真值表驱动 JumpTrue/False/UnaryNot 三站点；SPEC §4.5.3 补真值域声明 | 2026-09-17 | tests/operators/test_not_truthiness.al（已转正） |
| 71 | 诊断质量（编译/VM 消息四项） | 低 | **resolved**（2026-09-18 红方修复 `45280d1b`；2026-09-19 蓝军验收通过，双守卫转正） | (a) 切片赋值拒绝走 LOG_E+exit 无源位置诊断；(b) 融合常量二元指令文案与普通路径分叉（"binary add const with unsupported type"）；(c) 字符串下标写报 "list subscript" 误导；(d) 字符串 `.len()` 缺 #4 式 property 提示——四项全修；切片赋值守卫 .expected 行号 5→6 按流程同步 | 2026-09-17 | tests/error/test_slice_assign_diagnostic.al+.expected（已转正）、tests/error/test_operator_msg_quality.al（已转正） |
| 72 | SPEC 文档同步（dict 奇参错误类型） | 低 | **resolved**（2026-09-18 SPEC 修订 `facde1e6`；2026-09-19 蓝军验收通过） | §18.6 内部矛盾：概览表 TypeError（与实现一致）vs 异常清单 ValueError——按实现修订为 TypeError | 2026-09-17 | tests/builtin/test_dict_ctor.al（既有，PASS） |
| 73 | 编译器优化 × 内建语义（id() 语句级 CSE） | 低 | **non-issue 确认**（2026-09-19 蓝军复核：字节码无 CSE + CPython 同为 True，归因勘误成立，无实现改动） | 字节码核实两套调用序列全部在场（无 CSE）；`id([1])==id([1])` true 系第一临时对象在第二次构造前已按引用计数释放、Slab 分配器重用同址所致（两 id 采样间对象从未共存），与 CPython 行为一致；命名变量/别名对照全部正常 | 2026-09-17 | tests/builtin/test_builtin_misc_battery.al（GREEN 钉命名变量契约）；归因详见 `tofix_issue_73.md` |
| 74 | 可移植性（Windows 构建断裂） | 高 | **resolved**（2026-09-18 红方修复 `21146039`；2026-09-19 Windows 实机构建 RC=0 + 红方套件 909/909 + 蓝军复验守卫全过） | `f935e324` 在 CompleteParkedStdoutWrites 无条件使用 POSIX `STDOUT_FILENO`/`::write` → MSVC error C2065，master 在 Windows 无法编译——drain 写平台分流（_write/_fileno），park 路径本就 POSIX 专属、Windows 语义不变 | 2026-09-18 | Windows MSVC 构建即守卫（error C2065）；详见 `issue_74_windows_build_stdout_fileno_20260918.md` 与 `tofix_issue_74.md` |
| 75 | VM 异常类型过滤 | 中 | **resolved**（2026-09-27 蓝军验收通过，守卫转正；双轮 1012/1012） | `catch e : list/dict/set/<类名>` 全部 miss（InstTypeCheck 用 GetSlotTypeStr，SlotObject 一律 "object"；与 type().name 解析链分叉）——容器/类实例抛出值的类型过滤不可用 | 2026-09-23 | tests/exception/test_typed_catch_container.al（RED） |
| 76 | 解析器（throw 语句边界） | 低-中 | **resolved**（2026-09-27 蓝军验收通过，守卫转正；双轮 1012/1012） | `throw [1,2]` 编译为裸 rethrow（静默重抛在途异常/无在途时报 rethrow no active）；`throw {"k":1}` 误报 invalid type annotation——§18.1.1 任意值缺口 | 2026-09-23 | tests/exception/test_throw_container_literal.al（RED）+ tests/error/test_throw_dict_literal_compile.al（现状钉） |
| 77 | 解析器 / SPEC-实现差距 | 低 | **resolved**（2026-09-27 蓝军验收通过，守卫转正；双轮 1012/1012） | `catch e : function` 解析拒绝（§18.1.5 值类型清单明文含 function） | 2026-09-23 | tests/exception/test_catch_function_filter.al（RED） |
| 78 | SPEC 文档同步 | 低 | **resolved**（2026-09-27 蓝军验收通过，守卫转正；双轮 1012/1012） | SPEC §18.1.5 规则 6 称「finally 内 return 吞异常未实现」，实现已实现且有测试钉住——文档与实现相反；test_exception_types.al:4 注释同过期 | 2026-09-23 | tests/exception/test_finally_edge_cases.al case 5（既有 PASS，即证据） |
| 79 | VM 诊断 / SPEC 一致性 | 低-中 | **resolved**（2026-09-27 蓝军验收通过，守卫转正；双轮 1012/1012） | 未捕获报告格式漂移：Exception 根实例带 RuntimeError 前缀 + 位置重复两次；裸值类名统一 laundering 为 RuntimeError；test_throw_error.expected 原始裸值 pin 因子串匹配弱化失效 | 2026-09-23 | tests/error/test_uncaught_exc_instance_format.al（现状钉） |
| 80 | 字节码缓存健壮性 | 中 | **resolved**（2026-09-27 蓝军验收通过，守卫转正；双轮 1012/1012） | .alc 载荷无完整性校验（IsValid 只校验源文件）：截断→SIGABRT（no executable code 逃逸 terminate）；位翻转→垃圾字节码执行/误导归因；ReadString/count 无上限（DoS 面） | 2026-09-23 | tests/cache/test_alc_corruption_robustness.al（RED，场景 2） |
| 81 | 诊断输出 | 低 | **resolved**（2026-09-27 蓝军验收通过，守卫转正；双轮 1012/1012） | 字节码 dump 以旧 `<<20` 布局解码 Inst_TryEnter（catchPc=24576 应为 6）——cosmetic，缓存往返不受影响 | 2026-09-23 | tests/cache/test_tryenter_dump_decode.al（RED） |
| 82 | VM 访问控制 | **高** | **resolved**（2026-09-27 蓝军验收通过，守卫转正；双轮 1012/1012） | 反射四件套绕过私有成员保护：getattr/setattr/hasattr/vars/dir 无 CheckPrivateAccess——setattr 可从外部改写模块/类私有状态（§12.1.10 运行时错误承诺失守） | 2026-09-23 | tests/module/test_reflection_private_bypass.al（RED） |
| 83 | 解析器诊断质量 | 低 | **resolved**（2026-09-27 蓝军验收通过，守卫转正；双轮 1012/1012） | `and`/`or` 非运算符（SPEC §15 用 &&/||）但报错无引导（`if a and b {}` → "expected '{': [Identifier: and]"）——`not` 是关键字而 and/or 不是，不对称易踩坑 | 2026-09-23 | tests/parser/test_and_or_guiding_error.al（RED） |
| 84 | 内置函数（eval） | 中 | **resolved**（2026-09-27 蓝军验收通过，守卫转正；双轮 1012/1012） | eval() 编译失败静默返回 void（SPEC §18.6 明文「致命编译诊断不可捕获」；静默比两种声明形态都差，exec 同路径受影响） | 2026-09-23 | tests/builtin/test_eval_syntax_error_silent.al（RED） |
| 85 | 内置模块（json）诊断 | 低 | **resolved**（2026-09-27 蓝军验收通过，守卫转正；双轮 1012/1012） | 三合一：JSONDecodeError 无位置信息（Python 有 line/column）；`loads("[] extra")` 尾随内容静默容忍；`stringify(module)`→`{}`、`stringify(fn)`→`null` 静默降级（Python 抛 TypeError） | 2026-09-23 | tests/json/test_diag_fidelity.al（RED） |
| 86 | 设计评审（int()） | 低 | **resolved**（2026-09-27 验收：定案 (b) 严格解析，守卫转正） | str→int atoi 族宽松解析 + 隐式八进制：`"12abc"`→12、`"0o17"`→0 静默错值、`"0755"`→493 权限脚枪——Python/Go 严格解析为业界惯例，三选一定案 | 2026-09-23 | tests/builtin/test_str_to_int_lenient_parse.al（现状钉） |
| 87 | 设计评审（json） | 低-中 | **resolved**（2026-09-27 验收：int64 文本级保真，json 守卫转正） | json 整数 `fabs(d)<1e15` 阈值致 int64 保真缺口（9007199254740993→...992 double 舍入；雪花 ID/微秒时间戳 round-trip 失真；Python 任意精度 / Go json.Number，ALang 无无损路径） | 2026-09-23 | 探针记录，随修复落盘 GREEN |
| 88 | 设计评审（open 归属） | 低 | **resolved**（2026-09-27 验收：open 别名移除+引导性 NameError） | `open` 列于 §18.6 内建表却需先 import fs——内建契约自洽矛盾（Python 真内建 / Go 无别名两头不靠），二选一定案 | 2026-09-23 | 探针记录（未 import 时 RuntimeError） |
| 89 | 设计评审（原生错误通道） | 低-中 | **resolved**（2026-10-01 三阶段全部闭环：阶段 1 文档化 + 中期 status 形态 `SetPendingError`（VM 调用边界内抛出，无异常跨界）+ 长期 ABI 稳定窗口成文；throw 通道保留为 C++ 便利层） | LangModuleApi Throw* 以 C++ 异常跨 dlopen 边界（业界全为返回码+pending error）——工具链 ABI 约束未文档化 + 排除纯 C 模块；三阶段修订提案 | 2026-09-23 | tests/native_module/test_api_probe_status_error.al（status 三函数五断言）+ test_api_probe_throw_attrs.al（throw 通道） |
| 90 | 安全默认（http） | **高** | **resolved**（2026-09-27 蓝军验收通过，守卫转正；双轮 1012/1012） | HTTPS 证书校验默认关闭且 API 无开启途径：libhv 全后端默认 VERIFY_NONE + ALang 零设置零选项——https 可被 MITM（业界全为默认校验+显式 opt-out）；SPEC 仅记「透明支持（含 TLS）」 | 2026-09-23 | 静态证据链见 issue 单；修复后落盘自签证书 RED 守卫 |

### 阶段 7 修复蓝军验收通过（2026-09-27，#75–#90 全部闭环）

- **修复响应**：红方 `6b8873e1..e63c705d` 共 60 提交——15 张单全数处置（含并行运行时停车族/JIT/sysmon 大规模修复与 `17e6b963` MSVC 构建恢复）。
- **功能验收**：15 个守卫/钉全部转正复验（typed-catch 容器+类实例、throw 容器字面量、catch function、.alc 完整性、dump 64 位解码、反射私有保护、and/or 引导、eval/exec 可捕获诊断、json 位置+严格 stringify+int64、严格 int、uncaught 格式、throw dict 字面量）；**#90 TLS 三态运行时实测**（自签证书：默认 VerifyError / caBundle 信任后 200 / verify=false 豁免）并落盘永久守卫 `tests/http/test_tls_verify.al`（十年期自签证书 + 自管生命周期服务器）。
- **回归**：主套件双轮 **1012/1012 ×2 全绿**（阶段 7 前基线 970/970 → 修复后 1012/1012，抖动族随停车修复清零）；SPEC/Cache 套件全 PASS。
- **状态台账**：#75–#85、#90 resolved；#86–#88 定案实现+验收 resolved；**#89 部分 resolved**（阶段 1 工具链约束文档化闭环；status 形态与 ABI 冻结中/长期保持 open）。
- **协议注记**：红方以 summary.md 状态列承载 tofix 状态、未另建 `tofix_issue_N.md` 文件（§3.2.1 文件层缺口，状态权威无歧义，验收不受阻）；守卫/钉的同步（eval 重写、strict-int 重写、uncaught 格式钉、json edge cases）均在 tofix 流程授权内。

### 阶段 7B 蓝军审计（2026-09-23，HEAD 1aee98ef）

- **范围**：§18.6 内置函数（~69 intrinsics 七分类）+ 15 内置模块（~296 API）+ logging.al；错误路径/异常类型化探针 40+ 形态 + F2 设计评审（8 维度矩阵 + 逐模块对标，详见 `../stage7b_report.md`）。
- **新增测试**：6 文件（fs 错误族 G / socket+http 错误族 G / builtin 转换路径 G / builtin eval R / builtin 宽松解析钉 / json 诊断 R）。
- **设计评审结论（补强版）**：更优 4（错误模型全类型化、双模式 I/O、调用末扫除、指针身份防御）；持平 9（fs/http/time 偏优、array= numpy 式数值栈勘误）；**更差 4（#90 TLS 校验默认关闭【最重要】/ #89 异常通道 / #86 int 宽松 / #87 json 保真）**。json 命名双套冗余、math 域策略不一致、URL scheme 校验缺口记录于报告观察项。
- **合规面**：fs/socket/http/re/time/os/sys/math 全错误族类型化（40+ 形态零返回码混合）；NaN/Infinity JSON 严格拒绝；monotonic 三精度；min/max/sum/iter/next 错误契约全对齐 §18.6/§27。
- **回归**：全量终轮 **993/980/13 = 9 张 RED 守卫（7A 的 7 + 7B 的 2）+ 4 项既有环境抖动**（park_registry_dedup/stdout_park 族/http 流媒体/gc 负载，均为既有族，7A 已确证纯净树复现），零意外失败；SPEC 与 Cache 套件 PASS。

### 阶段 7A 蓝军审计（2026-09-23，HEAD 33c2e82e）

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
| 7 | trace recorder 按录制期分支方向生成比较 guard（含 false-path 反转） | 26c7c1c2 | 三平台 7 个 guard 测试全 PASS（含蓝军新增 M=1000 录制期翻转守卫）；注释 `startPc_` 已修正 |
| 8 | x86 div/mod 寄存器保护、runtime fallback inlineSkipDepth、global typing、ARM64 status 32-bit LDR | 36d4d79a, 116eb75 | 三平台 33/33 JIT 全过；ARM64 3 个之前失败测试全部恢复（test_runtime_method_once=1500, test_jit_oop_basic=1125750, test_jit_oop_multi_call=4500）；benchmark 正确性全过 |
| 9 | Unicode 标识符：XID 全表（Unicode 16.0.0，ALang 生成器 + 二分查找）、严格 RFC 3629 解码、关键字边界吃 XID_Continue（`ifπ` 整体标识符）、Tier-2 caret 宽度（line:col 保持字节偏移） | da981c8（配套 fb1eed5/bf51ca5/369916e UTF-8 语义与 fstr 行列修正） | `test_unicode_identifier.al` 转正；4 个新守卫全过（keyword_utf8_boundary/disallowed_symbol/invalid_utf8/error_caret）；ut/unicode 表边界 25+ 断言全过 |
| 10 | 源文件首行 UTF-8 BOM 剥离（文件/字符串双来源；`common.h` 重读源行同步剥离保证 caret 对齐） | 93777da | `test_utf8_bom.al` 转正（BOM+`#!al` 共存）；正文 BOM 行为不变 |
| 11 | 解析器递归深度上限 1000（4 收口点 DepthGuard，ParseUnary 双计已修正）+ `AL_PARSE_DEPTH` 严格校验可调 + MSVC `/STACK` 8MB | 9dd1ed4 | `test_deep_nesting_graceful.al` 转正（exit 1 + `nesting too deep (limit 1000)`）；`test_deep_nesting_ok.al` 保持通过；env 三形态实测（100 报错/2000 生效/非法回退，fresh 缓存下）；守卫 `.env` 钉限防污染 |
| 12 | 常量携带长度（strLen 扩展 str/fstr，`ConstantString()` 贯通编译/缓存/VM）+ 比较全字节化（CompareSlots/COMPARE_OP/fused/contains/sort 全部脱离 strcmp，语义对齐 SlotEqual） | 8916536 | `test_nul_byte_string.al` 6 断言转正；`test_chr_nul_byte.al` 无回归；.alc 序列化往返在双轮套件验证（kCacheVersion 保持 1，双向兼容）；≥0x80 排序变更有记录且无回归 |
| 13 | 尾点浮点词法期拒绝（`NumericLitError` 带外通道；覆盖 `5.`/`1.2.3`/`5.e3`/`5.toString()`） | af4edb1 | `test_trailing_dot_float_reject.al` 转正（exit 1 + `invalid float literal '5.'`）；UT 按 tofix 授权同步；`5.0`/`0.5`/方法链无回归 |
| 14 | 消息质量批次：`unexcepted`→`unexpected`、致命路径去 `warning:` 前缀（点名 5 处 + 同类 3 处）、`1_000` 指引错误（NumericSeparator 通道）、`.5` 具体消息 | f681fc0 | 四项抽查全过（无前缀、新消息）；`test_dot_leading_float_reject.expected` 按 issue 预授权同步；`test_numeric_separator_reject.al` 新守卫通过 |
| 15 | SPEC 三处「4096 单行上限」改为「无显式限制（getline 动态缓冲）」，实现不动，`test_long_string_line.al` 保留为绊线 | 633fb1a | SPEC §22/概述/§28.1 已核实；绊线测试通过 |
| 16 | 混合 str 算术 TypeError：InstBinaryAdd/热路径副本/InstBinaryAddConst/IncLocal 四站点统一「双方皆 str 才拼接」，混合抛指引错误；stdlib+测试生态迁移 str(x)/f-string | 037a5959 | `test_str_concat_error.al` 转正；蓝军探针证四路径全覆盖（str+int/bool+str/float+str/`+=`/local+const 融合）且 str+str、list+list、int+float 无回归 |
| 17 | 变量注解约束每条赋值路径：普通重赋值校验存量注解；后缀注解=重注解（值先过新注解再切换）；fstr/str 侧 `+` 推断为 str；ResolveTypeAnnotation 收口 | 711a0423 | `test_annot_reassign/postfix/fstr_bypass.al` ×3 转正；后缀注解后后续赋值受新注解约束实测确认；3 个 JIT guard 测试改形后复过 |
| 18 | `set[T]` 逐元素推断与校验（镜像 List），空字面量放行 | 53ed2afb | `test_set_elem_validation.al` 转正（`set[str]` 推断形态实测） |
| 19 | 注解类型名合法性清单（int/float/bool/str/string/bytes/list/set/dict/tensor/void），变量 3 站点+返回 2 形态编译期报错 | f81ff641 | `test_unknown_type_name.al`、`test_class_type_annot.al` 转正（含变量形态蓝军补测）；GetSlotTypeFromName 调用面仅 InstReturnVal，无隐藏破坏 |
| 20 | bytes 注解/推断全链路接线（变量约束、字面量/Name 推断、matches、消息渲染） | 0906f870 | `test_bytes_annotation.al`（负）+ `test_bytes_annotation_ok.al`（正）转正；`x : bytes = "s"`、`list[bytes]` 元素、返回路径蓝军探针全过 |
| 21 | 大写变体统一拒绝并指引（`'Int' is incorrect, use 'int'`）；vm.h 移除大写别名恢复单一事实源 | 599e1f03 | `test_capitalized_var/ret_annot.al` ×2 转正；`String` 变量形态探针过 |
| 22 | 混合列表按逐元素类型校验（不再坍缩通配），通配推断仅配 `[*]` | 53ed2afb | `test_mixed_list_wildcard.al` 转正（`inferred 'list[int, str]'`）；`list[*]` 混合、空列表探针过 |
| 23 | `dict[K,V]` 键/值推断与按位校验，单参仅校验键 | 53ed2afb | `test_dict_param_validation.al` 转正（`inferred 'dict[int, str]'`）；`dict[str]` 键校验+值放行探针过 |
| 24 | stdin EOF 挂起四路径修复：S_ISREG 同步读前置（POSIX）+ 四读路径统一（7725a4a7）、readLine keep-terminator 统一（5ea6a4c5）、.input 夹具 -text + run.ps1 原始字节（901afd21/1d053126）、sync-path parity（c9e8bb7a）、非协程阻塞尾（78cdcb41）；EOF 三态定案（readRaw/readLine/input→void、`>:x`→EOFError、feedInput(void) 关流/`""` 不可见） | 1d053126..78cdcb41 | 原 6 挂起/失败测试全转正（rc=0 无停车，issue 内手动复现命令 35s 超时→6ms）；EOF 三态探针 + `catch e : EOFError` 实测；keep-terminator/BOM/CR/FIFO/queue-file-mix 5 新钉全过；SPEC §9.2.6/§12.3/§27.5.14 修订与实现一致 |

## 阶段 3 新增（2026-09-09 立单；2026-09-10 红方修复 + 蓝军验收闭环）

- 阶段 3（词法/解析专项）新增 issue #9–#15：1 高（解析器深度嵌套 SIGSEGV）、4 中（Unicode 标识符、BOM、NUL 截断、尾点浮点误收）、2 低（消息质量、SPEC 4096 行上限）。全部附守卫用例与修复方案，完整清单见 `../stage3_report.md`。
- **红方修复完成（2026-09-10）**：#9–#15 全部合入，5 个 RED 守卫全部转正，每单一提交：`93777da` #10 BOM、`da981c8` #9 Unicode/XID+Tier2 caret、`9dd1ed4` #11 深度上限(AL_PARSE_DEPTH)、`af4edb1` #13 尾点浮点、`f681fc0` #14 消息质量、`8916536` #12 NUL 字节（kCacheVersion 保持 1）、`633fb1a` #15 SPEC。各单详见 tofix_issue_9..15_resolved.md。
- **蓝军验收通过（2026-09-10）**：#9–#15 全部 resolved。验收执行：增量构建 → 5 个 RED 守卫转正 + 5 个 tofix 新守卫 + 2 项专项抽查全过 → 全套件双轮 752/735/17（17 = 阶段 4 的 11 个 RED + issue #24 的 6 个 macOS stdin，与台账精确一致，无意外失败）→ SPEC 349/349 → benchmark `--al-only --c-only` 全部正确性 PASS 且对照 2026-09-07 基线无回归（string/find、reverse、concat 与基线一致，memcmp 化的比较路径无代价）→ 代码审核 7 份 diff 通过（含 #12 缓存双向兼容论证、#11 四收口点与 ParseUnary 双计修正、#13 带外错误通道设计）。`AL_PARSE_DEPTH` 对 `.alc` 缓存命中模块不生效为编译缓存本质语义（缓存存在 ⇔ 源曾通过当时上限的编译；无解析即无递归可守卫），蓝军复核为自洽，非缺陷。
- **终态重验（2026-09-10，基线 cfe3b18）**：VM 函数递归上限合入后全量重验——阶段 3 守卫全数复过（含 `AL_PARSE_DEPTH` 三形态 fresh 缓存探针与 `test_nesting_env_override` 生效值钉限）；双轮 **757/740/17** 台账精确不变（+5 = 4 新守卫 + ut/parser）；benchmark 无回归；阶段 3 验收结论不变。
- **解析器与运行时递归守卫（2026-09-10）**：解析器嵌套深度上限 `AL_PARSE_DEPTH`（默认 1000）；新增 VM 帧深上限 `AL_RECURSION_LIMIT`（默认 10000，可捕获 RuntimeError，自递归快路径帧复用层级计入），env 严格解析抽至 `lang/common/env_limits.h` 共用。守卫：递归 ok/limit/catch ×3 + 解析 env override ×1 + graceful 消息钉满 + `tests/ut/parser`（边界/策略/Resolver）。SPEC §22 + §24.7 同步。
- **新立 issue #24（2026-09-10）**：上游 `bf51ca5`/`fb1eed5`/`369916e` 引入的 readRaw/readLine stdin 路径问题——macOS 上 4 个 readraw 测试 EOF 挂起（kqueue 对常规文件 WatchFd 成功、无 EOF 感知；Linux 同步回退故全绿）+ readLine 含原始字节行码位视图错位（len 4 vs 3）。见 `issue_24_stdin_eof_hang_readline_rawbytes_20260910.md`，open 待红方，不属阶段 3 范围（编号 #24：#16–#23 已被阶段 4 占用）。
- 配套 SPEC 刷新（2026-09-09 提交）：概述/§28.1 标识符 Unicode 支持声明、§17.5 源文件编码（新增）、§16.1.4+§9.3 `\xNN` 转义补文档。
- 测试布局：`tests/lexer/`（纯 token 层，20 用例）+ `tests/parser/`（块结构/语句形态/畸形输入/深度嵌套，23 用例）+ 优先级矩阵（operators）+ SPEC §17.5；两目录均已登记进 run.sh/run.ps1 类别表。

## 阶段 4 新增（2026-09-10，均 open 待红方合入；执行于 <checkout> 隔离仓）

- 阶段 4（类型系统与语义专项）新增 issue #16–#23：中 6（str 拼接、注解三口子、set 元素、类型名合法性、dict 参数、混合通配）、中低 1（bytes 接线，无守卫）、低 1（大写变体）。阶段 4 原歧义项全部定案并写入 SPEC（§3.3.5/§18.4/§18.5），无 spec-ambiguous 遗留，见 `../stage4_report.md`。
- 新增 `tests/type_annot/`（23 文件：11 RED 守卫 + 12 正向）+ SPEC 同步 2 + void 排序补齐；类别表已登记。
- 主套件现状：752 项 / 735 过 / 17 失败 = 阶段 4 的 11 个 RED 守卫 + issue #24 的 6 个 macOS stdin 问题（阶段 3 的 5 个 RED 已全部转正）；SPEC 349/349。

- **蓝军验收通过（2026-09-11）**：#16–#23 全部 resolved，`tofix_issue_16..23.md` 已 rename 为 `_resolved`。验收执行（HEAD 7725a4a7，含树内 #24 修复 4 提交）：
  - **守卫转正**：11 个 RED 守卫 + #20 新守卫对共 13 文件逐个运行全过，消息与 tofix 单一致（#16 四路径 TypeError 带操作数类型名与 str(x) 指引、#19 supported 清单、#21 guiding form）。#19 类名守卫的变量形态（`c : Circle`）由蓝军补测覆盖（单文件首错即停，守卫本体只钉函数形态）。
  - **正向探针**：str+str/list+list/int+float/同型 `+=`、合法重赋值、void/string 别名/tensor 注解、fstr 与 str 侧 `+` 推断、`list[*]` 混合、空 list/dict 字面量、`dict[str]` 单参、bytes 正向（字面量/`.len`/`list[bytes]`/返回路径）、`list[bool,str,int]` 位置形态全部通过；后缀注解后变量确受新注解约束（`x = 1; x : int = 2; x = "s"` 编译报错）。
  - **全量回归**：主套件双轮 **763/763，0 失败**（11 个阶段 4 RED 全部转正；6 个 io stdin 项已随树内 #24 修复转正，套件 759→763 为 #24 修复新增用例）；SPEC 349/349；cache 一致性 29/29。
  - **Benchmark**：`--al-only --c-only` 53 项正确性全匹配 C。同负载交替 A/B（7b2830c8 预修复 vs HEAD，5-9 轮中位数）：除 #16 固有代价外全部持平——混合加法融合路径的非串快路径从 1 次 tag 检查变为必要的 2 次（证明「双方非串」数学下限即 2 次 tag 读取），char_at +3.1%（885→912ms，分布重叠）、binop_int +2%、其余持平或更好；str+str 路径持平（concat 5→4ms）；str+str/type_call/arithmetic/heavy 等无变化。判定为 SPEC §4.2 强制规则下可接受的最小实现代价，非回归缺陷。
  - **代码审核**：7 份 diff 逐一通过。要点：#16 四站点（InstBinaryAdd/RunCoroSlice 热副本/InstBinaryAddConst/IncLocal）分区完整对称、错误消息按操作数实际类型构造；#17 ResolveTypeAnnotation 收口消除双份映射、口子①先于口子②（已注解变量的重注解需先过旧注解，为「注解约束每条赋值路径」的最严自洽读法）；#18/22/23 matches() 统一块（单参逐元素/多参按位/通配推断仅配 `[*]`/空字面量放行）；#19 合法性清单 5 站点编译期收口使 GetSlotTypeFromName 的 SlotInvalid 路径不可达（其调用面仅 InstReturnVal，typed catch 不经过，无隐藏破坏）；#21 IsCanonical/Legal 双层+guide 出参，vm.h 大写别名移除恢复单一事实源；#20 bytes 五处接线完整；7 条提交信息自包含无代号。
  - **观察项（非阻塞，记录在案）**：① SPEC §18.5「`[1, "a"]` → `list[*]`（混合类型）」一行未随 #22 的逐元素推断实现更新（实测消息形态为 `list[int, str]`）；② SPEC §18.5 重注解句「值须先满足新注解」未覆盖「已有注解变量先受旧注解校验」的实测语义（`x : int = 1; x : float = 1.5` 实测报 expected 'int'）——两处建议红方随下次 SPEC 刷新修订；③ tofix_18 文档两处笔误（推断形态写作 `set[str, int]` 实测 `set[str]`；`{}` 在 ALang 为空 dict 字面量，`set[int] = {}` 实测报基础类型不匹配）；④ 参数化注解的参数名（如 `list[foo]` 的 foo）不做合法性检查——非空字面量时经 mismatch 报错、空字面量静默放行，建议后续纳入清单检查；⑤ 多参位置形态下超出 paramTypes 数量的推断元素不校验（min 截断），属宽松边角。

- **issue #24 蓝军验收通过（2026-09-11）**：**resolved**，`tofix_issue_24.md` rename `_resolved`（范围含 pull 后新增的 `c9e8bb7a` sync-path parity 与 `78cdcb41` 非协程阻塞尾两提交）。验证：原 6 个挂起/失败 io 测试逐个转正（11 项 .input 测试输出与 .expected 逐字节一致，rc=0 无停车）；issue 单内手动复现命令从 35s 超时（rc=124）变为 6ms（rc=0）；EOF 三态探针全过（feedInput(void) 关流后 readLine/readRaw→void、`>:int`→可捕获 EOFError、feedInput("") 不可见、keep-terminator len=3）；`SyncReadLineKeepTerminator` 设计审读通过（FIFO 先排水/终止符对/pushback/BOM 仅流侧）。全量：主套件双轮 **769/769，0 失败**（763 + 3 io 新钉 + 3 type_annot 新测试精确对账）、SPEC 349/349、bench 53/53 关键行持平。**发现并立 issue #26**：`< /dev/null` 字符设备四读路径仍挂起——静态核实修复前后行为一致，属既有限缺口非本系列回归，open 待红方（`issue_26_devnull_stdin_eof_hang_20260911.md`）。注：`78cdcb41` 的 Windows 新分支编译/运行验证由红方声明待远程执行。
- **issue #25 蓝军验收（2026-09-11）**：**部分修复，保持 tofix 不 rename**。已修并转正：`list[foo]`/`list[Int]`/`dict[foo, int]` 参数名合法性（含 guide 指引）+ 位置形态溢出拒绝（`test_positional_overflow.al` 消息 `list[int, str, float]`）+ 正向伴随（`dict[str,int]` 三键值列式不受溢出规则、少元素放行、`list[*]`/`set[*]`/`dict[str,*]` 通配参数合法）。**嵌套缺口未修**：`list[list[foo]]`、`list[list[Int]]` 实测仍 exit 0 静默放行——`ResolveTypeAnnotation` 的 TypeAnnotated 参数分支只校验一层 base，未递归校验内层参数，与 tofix_25 现象栏「嵌套形态同漏」的修复声明不符（其验证记录仅覆盖扁平）。待红方补递归校验 + 嵌套守卫。
- **阶段 4 验收观察项关单核验（2026-09-11，627db8b3）**：5/5 落实——SPEC §18.5 逐元素推断行与重注解「旧注解先校验」句已按实测行为改写；tofix_18 两处笔误勘误到位（`set[str]`、`{}` 是空 dict 无空集字面量）；tofix_19 补参数名缺口溯源；IncLocal 冗余 re-check 移除；`tests/io/test_readraw_feedinput_path.al` 新增 FIFO 断言有 `assert(buf3 == "Q1Q2")` 自钉（.expected 未同步仅外观性，harness 为模式包含式比对）。
- **issue #25 补修 + #26 蓝军验收通过（2026-09-11，a286ee88）**：**两项均 resolved**，`tofix_issue_25.md`/`tofix_issue_26.md` rename `_resolved`。#25：递归校验实测覆盖任意深度（`list[list[list[Int]]]` 三层 guide、`list[dict[foo,int]]`/`dict[list[foo],str]`/`list[list[dict[Int,foo]]]` 混合容器全拒绝）；嵌套匹配生效（`list[list[str]] = [["a", 5]]` → `expected 'list[list[str]]' but inferred 'list[list[str, int]]'`，dict 值位嵌套 `dict[str, list[str]] = {"k": [1]}` 同样捕获）；multi-assign 路径：`a : bytes` 映射生效、`a : foo` 拒绝、嵌套参数合法性生效；`list[list[*]]` 通配放行、深嵌套/`list[dict[str,int]]`/`list[set[int]]` 正向全过。#26：四条复现探针全部转正（readRaw/readLine/input → void=true rc=0，`>:int` → 可捕获 EOFError）；常规文件重定向不回归（readLine 仍返回行内容）；守卫 `test_stdin_devnull_eof.al` 自含 os.popen（需 harness 注入 ALANG_BIN，手动跑须 export）。全量：主套件 **774/774，0 失败**（769 + 4 type_annot 新守卫 + 1 devnull 守卫精确对账）、SPEC 349/349、cache 29/29、bench 53/53 关键行持平（char_at 924ms/binop_int 98ms/fibonacci 5ms）。clang-format 全量重排已回滚、手工重放，diff 仅含修复（15 文件 +347/−160，核实一致）。**发现并立 issue #27**：multi-assign 带注解目标完全跳过 mismatch 校验（flat `a : int, b : str = ["x", "y"]` rc=0；嵌套同漏）——静态核实 a286ee88 前后行为一致（史前缺口，store 发射绕过普通赋值校验分支），单变量对照 `a : int` 后 `a = "x"` 能捕获，分叉确凿；open 待红方（`issue_27_multiassign_annot_mismatch_20260911.md`）。
- **issue #27 + 语句边界注释缺口蓝军验收通过（2026-09-11，cfcef58c + 0ce2dc0d）**：**均 resolved**，`tofix_issue_27.md` rename `_resolved`。#27：flat/嵌套/重赋值/第二元素四负向全过且 caret 精确指向违规元素（`1:21`/`2:9` 实测），调用元素豁免、通配/深嵌套正向全过、外层作用域守卫无误报（影子行为与普通赋值一致，SPEC §6.5 定案非缺口）；语句边界：注释/shebang 后裸声明、return、extern（裸名）、if、while、function、class 全转正，修饰符循环（inline/const）内注释跳过实测过；验收探针中两条 rc=1 经对照与 SPEC 定性为**非缺口**（§4.6.4 明文不支持 `++`/`--` 报错即符合、§6.7 extern 仅裸名形态——`extern gg : int`/`while{++i}` 为无效探针语法）。全量：主套件 **778/778，0 失败**（774 + 4 multi-assign 守卫精确对账，comment battery 为既有测试扩展）、SPEC 349/349、cache 29/29、bench 53/53 关键行持平。#26/#25 复验无回归（devnull 探针 rc=0、`list[list[foo]]` 仍拒绝）。

## SPEC 一致性专项闭环（2026-09-11 立单 #28–#50；2026-09-12 修复 + 回归闭环）

- **实现修复**：#28 类继承原生类编译期 SEGFAULT → 编译期拒绝并指引（91fba75c）；#29 fs.walk 根级 EACCES abort/子级静默截断 → walk 错误契约（66092163）；#30 模块顶层裸 `throw` 重抛丢失 → 保留异常类型/消息/退出码（d746314e）；#43 实现侧 readFile BOM 剥离/touch mtime/open mode 校验（66092163）。

## 阶段 5 新增（2026-09-13 立单 #51–#59；作用域/函数/控制流专项）

- 阶段 5（作用域、函数、控制流专项）新增 issue #51–#59：高 3（循环内嵌套函数 break 跨 code 破坏、try 体内 break 弹 handler、全尾 if-return 缺隐式 void return）、中 2（range 1 参特化活上界、协程故障可见性三形态）、低 4（NUL 真值、pos-after-kw 消息质量、下标后调用解析缺口、作用域语义歧义四项打包）。全部附守卫用例与修复方案建议，完整清单见 `../stage5_report.md`。
- 新增测试：`tests/control_flow/` 17 用例（+3 .expected）、`tests/functions/` 12 用例（+3 .expected）、`tests/coroutine/` 8 用例（+1 .expected）。正向钉测覆盖：短路求值副作用计数、range 三形式+负步长+step=0、dict/set 直迭代拒绝、真值矩阵、块级可见性、遮蔽/重注解、前向引用可捕 NameError、深层嵌套 break/continue patching、迭代器改绑活视图、kwargs 负向全套、多返回值边界、默认参数负向（既有文档行为钉测）、晚绑定+闭包 upvalue 帧后存活、返回类型多样性、extern 边角、const/static/inline 静默忽略、协程状态矩阵、yield×try、协程×闭包 upvalue 跨切片、waitGroup 误用、嵌套协程确定性、异常传播消息格式。
- 期间红方先行合入 `d47e18054`（外层作用域写入统一为 extern 规则），覆盖蓝军独立发现的「读后赋值写穿 global」假设——该项转为验证红方随行守卫 `tests/functions/test_extern_write_semantics.al`（通过，不再立单）。

- **SPEC 文档刷新**（每条均对照运行中解释器验证）：#31–#43 语法/语义/原生模块章整批（531f5134）；#44–#46 time/os/sys/env/pty/debug 契约 + §12.3.13/14 重编号 + dump/sched 环境变量（f1c9086f）；#47 协程状态/输入语义 + §13 看护测试（3ea80fe6；协程模块变量同步另见 9343ce96、617e0e3c）；#48–#49 内置函数/异常目录 + 除零消息统一为 "division by zero"（5f62e082）；#50 §20–§22 架构章（91c50026：Slot 标签表按 vm.h TagValue 整表重写、strVal 所有权改 VM 释放、缓存格式 FNV-1a/varint/依赖列表、Frame 结构体对齐 vm.h、GC/JIT 数字与清单、原生 API 计数 67、陈旧行号改函数名引用）。
- **看护测试**：`tests/SPEC/13_coroutine` 状态断言（yield→suspended、stdin→waiting）、`18_other/6_builtin_functions` assert/any-all/print 契约重写、`27_exceptions` 异常属性钉测、`tests/fs` walk/BOM/mtime 守卫等随上述提交合入。
- **测试目录对齐**：`tests/SPEC/` 目录树与 SPEC 章节编号一致——清理 §12.3 重编号（57d6574e）与 §2 遗留的空目录壳（`2_basic_syntax`、`12_modules`、`12_module/3_native/` 下 9 个旧编号目录；均无文件，git 无跟踪）。
- **回归**：全量 `bash tests/run.sh` 双轮 **783/783，0 失败**（主套件含 ut；SPEC **351/351**，349→351 为本系列新增看护）。

### 阶段 5 红方修复（2026-09-14，9 张全部 tofix，待蓝军验收）

- **实现修复 9 项（含 SPEC 文档 + 4 项 SPEC 钉测 + 2 项 SPEC 协程钉测）**：#51 循环内嵌套函数 break/continue 拒绝（`pendingLoopCodeIndices_` 跟踪代码对象归属，跨函数 break/continue 编译期报错）；#52 try 体内 break/continue 仅弹循环内 handler（`pendingLoopEntryTryDepths_` 循环入口记录，防弹穿循环外 handler 造成逃逸）；#53 全尾 if-return 依语句结构补隐式 void return（3 处：函数/类方法/图），移除 `IsReturnLikeInst`；#54 `CompileForRangeSingle` 重写——上界快照 `__for_iter_<seq>_<elem>`、隐藏计数器 `__for_idx_`、元素每轮由计数器回存，修复「元素即计数器」活上界违反 §5.2.3；#55 `bool()`/`InstJumpTrue/False` 字符串真值 `strlen` → `ByteLen()`（NUL 开头串转正）；#56 `HeapFrame.faulted/faultMessage/faultClassName` 字段 + `.result`/`RunCoroUntilDone` 幂等重抛（`ThrowCoroFault`），SPEC §13.2.1/§13.2.3/§13.6 文档 + 2 钉测；#57 parser pos-after-kw 致命错误去掉 `warning: ` 前缀；#58 suffix 循环改为进度续推 + `ParseCallArgs` 换行守卫（prev-meaningful-token 行比较）；#59 SPEC A1–A4 定案文档（块作用域模型/容器参数引用/extern 建全局/for-in 元素复用绑定）+ 4 项 SPEC 钉测。
- **验收数据（2026-09-14，output/bin/al，全量单轮 `bash tests/run.sh` + 独立 SPEC 全量）**：**831/834**（主套件含 ut 全部单项 PASS，含 cli 自解压 e2e；bytecode/cache/一致性套件 PASS），**SPEC 357/357**。3 项失败均为既有环境性抖动，与本次修复无关且单测独立复跑通过：`http/test_http_post_streaming_large`（网络流媒体端口抖动）、`gc/test_gc_bigstring_container_churn`（负载敏感峰值）、`gc/mem_suite` 3 项 FAIL_LEAK（-A ASan 验证 0 泄漏，macOS VmRSS 峰值监控误判，与既有结论一致）。
- **期间连带修复（红方并行合入上游后的回归收口）**：#54 钉测同步 `tests/functions/test_late_binding_pin.al`（range 语义修正后元素终值 3→2）；`stdlib/logging.al` 手工 record（测试/用户代码最小 record）缺 pid/tid/coroid 时 `format()` 容错（`record.get` 带 0 默认）；`tests/re/test_re_split_large.al` 夹具构建改线性 list+join（原 20k 行串拼接 O(n²) 拖垮线性性断言）；`tests/run.sh` 超时上限放宽——cli UT 10s→60s（打包重跑完整 runtime 需 ~16s）、SPEC 整套 600s→1800s（套件增长后 600s 内仅完成 186/326，属超时斩断而非用例失败）。
- 逐条修复记录见 `tofix_issue_51.md` … `tofix_issue_59.md`；issue 单状态均置 **tofix**。

### 阶段 5 修复蓝军验收通过（2026-09-15，#51–#59 全部 resolved）

- **rebase 冲突解决**：验收前 `git pull --rebase` 与上游 `14c90117`（try 退出路径运行 finally）、`78433728`（OrderedHashMap）、`925a19ec` 同域冲突，14 个本地提交全部重放。合并原则为**消除冗余机制**：#51 保留本地 code-object 归属校验（`pendingLoopCodeIndices_`，上游空栈检查防不住嵌套函数跨 code 场景）+ 上游 finally 机制（`enclosingTries_`/`loopTryDepths_`）；#52 本地 tryDepth_ 差值实现被上游同语义超集机制取代（其最终提交即上游独立修复）；被取代的 `pendingLoopEntryTryDepths_` 声明与 6 处压弹全数移除，3 处循环入口 push/pop 对称审计通过，`IsReturnLikeInst`/`savedEnclosingTries` 等 merge 残留逐项核实闭环。
- **守卫转正（rebase 后重建复验）**：#51 两守卫 rc=1 + `break statement not inside a loop`；#52 两守卫 rc=0；#53 rc=0；#54 rc=0 + `test_late_binding_pin` 同步钉过；#55 rc=0；#56 rc=0 + unobserved-fatal 现状钉 rc=1 + 2 SPEC 看护过；#57 rc=1 无 `warning:` 前缀；#58 rc=0 + `test_expr_statement` 过；#59 四 SPEC 看护 + 原 4 钉测全过。
- **正交探针（25 项，全部 ALang 落盘 /var 私有目录）**：#51 拒绝通道 6 形态（顶层/函数体/匿名/双层嵌套/在环外）+ 循环体 break 计数；#52 内层 try break 无 stale-handler 泄漏（外层 try 钉死截胡路径）、嵌套循环×try、外内 try 双捕、continue/break 混合 4 项；#53 类方法落空 void、if/else 双 return、空体/bare return/fused、守卫早退+while 兜底+try/catch 双路、尾 return + 一等值返回链 4 文件；#54 求和/空负上界/循环后元素=n-1、break/continue 组合+嵌套 1 参、2/3 参快照对照+`~` 旁路、闭包共享 upvalue、JIT 开/关 3000 次一致；#55 bool() 五态+短路路由+while；#56 三次 .result 幂等重抛 + 正常协程值幂等；#58 九种链式形态 + 换行守卫双形态 + 同行括号多行实参；合并区 finally×break/continue 顺序探针。
- **全量回归（单轮，用户裁定免双轮）**：主套件 **838/838，0 失败**（含 UT/cache/bytecode-dump 套件；831→838 为上游 finally/OrderedHashMap 新增用例），SPEC **357/357**。既有 3 项环境性抖动本轮亦全过。
- **Benchmark**：`--al-only --c-only` 53 项正确性全匹配 C、无 mismatch；`loop/for_range_n` 1.00x（#54 重写零开销），char_at 939ms/binop_int 105ms/fibonacci 6ms 与基线一致，无回归。
- **ASan**：macOS（-A）闭包/协程/extern/守卫 21 项 + 4 探针 0 Sanitizer 报告；Linux（Deepin，LSan 泄漏检测）20/21 干净——`tests/coroutine/test_waitgroup.al` 报 4×32B `WaitGroupData` 退出泄漏，静态核实（`git diff 3329d1f9..HEAD`：gc.cc 零改动、vm.cc waitGroup 路径零改动）为**既有缺口**，非本批修复引入 → 新立 **#60**（open，附修复建议：VM 退出终局 GC/终化扫除）。
- **Linux 环境备忘**：该机 CMake 经交互 PATH（miniconda）解析 OpenSSL，非交互 SSH 需补 `PATH=$HOME/miniconda3/bin:$PATH` 与 sbin（build.sh 库自检依赖 ldconfig）；验收中曾误用自建 OPENSSL_ROOT_DIR 路线，已全部清理（`.asan-openssl`、bundle、污染的 build/ 均删除，干净重建通过）。
- 9 张 tofix 单 rename `_resolved`；issue 单状态行同步 resolved；逐单终态见 `tofix_issue_51_resolved.md` … `tofix_issue_59_resolved.md`。

## 阶段 5.5 GC 收口专项（2026-09-15，阶段 6 前置；起因：#60 LSan 发现暴露验证盲区）

- **盲区定案（为何历次审计遗漏泄漏类缺陷）**：① 阶段 1 在 macOS 执行无泄漏检测能力（`leaks` 工具受限假阴性、VmRSS 监控 Linux 专属）；② `build.sh:185 LSAN_OPTIONS=exitcode=0` 使 Linux ASan 全量跑的泄漏报告永不判失败（#60 泄漏源测试 2026-06-25 即存在）；③ 阶段 1 测试目标均为运行中 GC 行为，进程退出终化不在清单。
- **#60 根因勘误 + 修复（resolved，蓝军例外授权，`a82627e4`（历史重写前 `04394fae`））**：精确根因非「无退出收尾」而是路径缝隙——常规回收走 UnrefChildSlots/ClearChildSlots（有 delete），~VM → ReleaseAll 有意跳过 ClearChildSlots，而 `Object` 无显式析构器，裸 `new WaitGroupData` 落缝。修复：`~Object()` delete waitData（早删路径先置空，无双释）。验证：全量回归 0 失败；Linux LSan 守卫 0 泄漏；3329d1f9 基线工作树同栈复现 4×32B（既有性闭环）。
- **管线加固（初版 `e937bfb`，复验后按验收裁决重写为默认门禁）**：泄漏暴露不是可选旁路而是默认判定——`tests/run.sh` 启动时探测「ASan 构建 + LSan 可用（Linux）」，满足则所有测试的捕获输出默认做 Sanitizer 报告匹配（命中即失败并打印泄漏栈），release/macOS 一行提示后零行为变化；**门禁无豁免**（所有者裁决：白名单机制移除——已知未修泄漏以失败形式留在套件里红到修复为止，不做任何隐藏）；SPEC 调用注入 `LSAN_OPTIONS=exitcode=23`（泄漏可辨识），mem_suite/UT 保持自身分类不受影响。设计复核：698 项语料（含 jit）0 泄漏。
- **新立 #61（open）**：socket `tcpListen`/`udpBind` 返回裸 PTR `SocketContext`（无 `__finalize`），持有至退出实测泄漏 128B/个（守卫 ×2 已落盘，门禁下红至修复）；对照 `tcpConnect` 容器路径与 fs/array/pty/http 的 finalize 链实测有效。修复建议两案已附（统一容器路径 / 关停兜底）。
- **连带发现并修复**：#58 换行守卫的 size_t vs int 触发 GCC `-Werror=sign-compare`，**GCC Release 配置编不过**（clang/Debug 均不告警——跨编译器验证缺口的又一实证），修复（`130dcd2f`，int 对齐）后远端 GCC Release 复验通过，tofix_58_resolved 补记。
- **门禁无豁免重写 + 首轮全量暴露（2026-09-15，所有者裁决）**：白名单机制整体移除（已知未修泄漏以失败形式留在套件里红到修复为止，不做隐藏）；assert 路径的门禁改为失败时也打印泄漏报告。门禁下全量首跑 845+357 中 131+13 红 → 逐站归因见 #62/#63。
- **#61/#62 红方修复 + 蓝军验收通过（2026-09-15，resolved）**：#61 `96bd9247`——udpBind 容器化（`SocketUdpFinalize`）+ tcpListen 命名空间注册表关停扫除（fire-and-forget 语义保留，注册表为 GC root、命名空间 `__finalize` 幂等清扫、无进程静态数据），SPEC §12.3 同步，新增 `test_handle_container_semantics.al` 语义钉测，两守卫转期望 0 泄漏；#62 `f82351a7`——`SysExecutablePath()` 返回 `std::string`，`SysPath` 内部值不过 MakeString，`SysExecutable` 边界处 owned 包装。两单验证：门禁全量下各自族 0 泄漏。
- **所有权纪律契约化**：SPEC §21.6 增补调用作用域追踪（三条消化路径：转换移交 / 调用末扫除兜底 / **异常抛出豁口**）+ 纪律段「不交给 VM 的值不过 MakeString」（native 内部值用 std::string）；AGENTS.md 新增 Native Module API Ownership 节指引。
- **新立 #63（open）**：#62 修复后门禁残余失败（主套件 46 + SPEC 7）逐站归因——`ThrowTypedError` 异常长跳绕过扫除，fs/json 错误辅助函数与 http 后台任务的 MakeString 消息缓冲区泄漏（10-43B/条）；红至修复。
- **#63 红方修复——六类泄漏收口（2026-09-15 修复，2026-09-16 蓝军验收通过）**：门禁残余失败逐栈归因为六类并全部修复。① `ThrowTypedErrorEx` 字符串扩展属性 strdup（`FromStr` 按值拷贝无释放，fs `.path` 39B/条实测）；② `ApiMakeBytes` 缓冲孤儿（fs readBytes/readFile）——①②同根为 Make* 不登记调用范围跟踪集合，修复：`ApiMakeString`/`ApiMakeBytes` 登记 `s_langSlotOwnedStrings`、转换/参数清理路径补 erase、范围末 `CleanupUnconsumedArgs` 三退出路径统一释放（SPEC §21.6 契约的机械落地，`s_freedLangResources` 防双释、集合语义防重复槽）；③ `DoSubstitute` 抛 `RegexRuntimeError` 跳过 `pcre2_code_free`（ReSub/ReSubN/RegexObj.sub 三站点）→ RAII `Pcre2CodeGuard`；④ http marshal 退出竞态（post 后未消费）→ 未消费 marshal 注册表 + 模块命名空间 `__finalize` 扫除；⑤ fs `FsAsyncContext` 孤儿（`CoroUnblock` 解包后恢复处理器未及执行 / worker 仍飞行两窗口）→ 活上下文注册表 + `FsAsyncShutdownSweep`；⑥ http in-flight worker 退出（errHost strdup 后进 getaddrinfo 期间退出）→ `HttpHvDoAsync` 去 detach + worker 句柄注册表，扫除时先 join（libhv 请求超时上界保证有界）再扫 marshal。既定接受面：fs 阻塞队列 worker（FIFO 可能永久等待，不可 join）与 http join 后才完成的 post，其泄漏保留（同 dlopen 不释放的既定立场）。
- **#63 验证**：macOS 全量 `bash tests/run.sh` 双轮 **845/845 + SPEC 357/357，0 失败**（re/http/fs 分类独立复跑全过）；Windows（WSA 路径）全量构建 + re/http/socket 全分类 0 失败；Linux（Deepin 8C，ASan+LSan）权威门禁全量（上游 `baeaafc9` 树 + 全修复，mem_suite RSS 类经上游 `baeaafc9` 跳过 ASan 构建）：**泄漏命中 0**（首轮 16 → 逐类修复递减至 0）；主套件 **843/845**，仅余 2 项既有环境抖动（http_post_streaming_large 网络抖动、gc_bigstring_container_churn 负载敏感，单测独立复跑 PASS）；**SPEC 357/357 PASS**；ut/http_serve 经 harness 预载修复转正。
- **#63 连带修复——harness ASan-UT 预载缺口**：`ut/http_serve` 传递依赖 ASan libhv.so，loader 将 libasan 排在 libstdc++ 后启动即弃（rc=1），每轮 Linux ASan 门禁必红；`tests/run.sh` 对每_UT `ldd` 检测、ASan 链接者预载运行时（非 ASan UT 不预载，防误开泄漏判定；Linux 专属——Windows 侧同族缺口已由上游 `f8701a2f` 关闭）。另修 readBytes worker 把静态字面量 strdup 进 `errorType` 的不一致（其余站点皆字面量直赋且 free 不含该字段）。
- **审计结论**：698 项 LSan 语料 0 泄漏 + 静态枚举（Object 四 payload 仅 waitData 裸指针；HeapFrame std::string 隐式析构覆盖；coroNativeContext 有专门清理）——「还有没有其它 GC 遗漏」在可离线运行面内已排除；未覆盖面（http/pty 网络类、native 插件类、ut）由 T3 finalize 链实测对照覆盖。

## 阶段 6 新增（2026-09-17 立单 #64–#73；2026-09-18 补立 #74；运算符/内置函数/容器专项）

- 阶段 6 新增 issue #64–#73：高 2（#64 AugAssign 下标目标静默无操作、#65 InstStoreSubscript 写路径负越界钳 0+无上界扩容+`<invalid>` 填充）、中 5（#66 min/max×sort 排序矛盾、#67 for-in×dict、#68 str(float) 渲染分叉、#69 dict/set 嵌套 list 键未拒绝、#70 not 真值分叉）、低 3（#71 诊断质量四项、#72 SPEC 奇参矛盾、#73 id() 语句级 CSE）。全部附守卫用例与修复方案，完整清单见 `../stage6_report.md`。
- **#74（2026-09-18，高）**：多平台验证中发现 `f935e324` 使 Windows/MSVC 构建断裂（STDOUT_FILENO）——Linux 补验全绿的同时 Windows master 不可编译，验于临时分支（cb2aa20d + 测试 cherry-pick）。
- 测试落盘：RED 守卫 9 个（#64–#71 各自守卫 + 消息质量电池）+ 绿色钉测 13 个（operators 强制矩阵/增强赋值目标/链式比较与逻辑返回值/整数边界、array 方法全集/切片电池、string 方法/下标越界、dict 方法全集、set 运算、builtin 转换/迭代/杂项电池）+ JIT 等价 3 个（位运算/容器/比较逻辑，`.jitoff` 双模式）。
- **多平台验证（2026-09-18）**：Linux（Deepin 8C）双轮 901/910 精确对账 9 RED、SPEC 双轮 PASS；Windows 9 RED 两轮一致、SPEC 全过；另发现 5 个测试 POSIX 写法（os.popen）在 Windows 的可移植性缺口（stage 5 时代测试，附修复建议，记录于 stage6_report §5）。

### 阶段 6 红方修复（2026-09-18，10 项修复合入 + 1 项归因勘误）

- **#64–#72、#74 全部修复置 tofix**（每单一提交，守卫随修复转正）：
  `49d2b81f` #64 AugAssign 下标目标补 StoreSubscript（compiler.cc）；
  `ee50476e` #65 列表写路径对齐读路径（负越界 IndexError + 扩容填 0 + 1M 上限）；
  `fc44d17f` #66 min/max 与 sort 共享 typeRank 比较器；
  `605aee73` #67 for-in 直迭代 dict（游标直入插入序条目存储；set 维持拒绝；SPEC §5.2.2 扩为五形态 + 阶段 5 拒绝钉测按流程同步）；
  `c1dba000` #68 str(float) 统一走 ToString（两个 %f 旧断言按 issue 授权同步）；
  `2599f701` #69 dict/set 键合法性统一谓词（五分发点 + 两条指针比较快路径 + BUILTIN_ADD 融合指令全路径覆盖；bytes/type 键转正）；
  `8fde977a` #70 not/! 与条件真值同表（内联 SlotConditionTruth 驱动 JumpTrue/False/UnaryNot 三站点；SPEC §4.5.3 同步）；
  `45280d1b` #71 诊断四项（切片赋值 ReportError 位置诊断 + 融合文案统一 + string 写目标指认 + 字符串 .len() 提示；守卫 .expected 行号 5→6 按流程同步）；
  `facde1e6` #72 SPEC 奇参 ValueError→TypeError（实现不动）；
  `21146039` #74 MSVC 构建断裂修复（parked stdout drain 写平台分流；Windows 实机构建为验收门槛）。
- **#73 non-issue（归因勘误）**：`-c` 字节码核实两套 id 调用序列全部在场，无任何 CSE pass 干预——`id([1])==id([1])` true 系第一临时对象引用计数归零立即释放、Slab 分配器同址重用（两次采样间对象从不共存），与 CPython 语义一致；命名变量/别名对照正常。处置记录见 `tofix_issue_73.md`，待蓝军复核。
- **红方验证（macOS，Apple M4，release）**：主套件**双轮 909/910**（唯一失败 `gc/mem_suite` = 既有 macOS VmRSS 误判族：dict_str_leak / intern_key_escape / cycle_string_leaves 等 6 项斜率递减假阳性，历史 ASan 已验 0 泄漏，与阶段 1–5 结论一致；两轮失败集合完全一致）；SPEC **371/371**；benchmark `--al-only --c-only` **53/53 正确性全匹配**、热点计时在族（cmp_jump 70ms / binop_int 120ms / str_truth 30ms / fibonacci 5ms——JumpTrue/False 共表重构与 store 下标边界检查无可测回归）。
- 9 个阶段 6 RED 守卫全部转正；两处既有钉测/期望按 tofix 流程同步（`test_forin_dict_set_reject.al` 的 dict 段、`test_slice_assign_diagnostic.expected` 行号、`test_builtin_edge_cases.al` 与 `test_scientific_notation.al` 的 %f 断言）——均已记录于对应 tofix 单。

### 阶段 6 修复蓝军验收通过（2026-09-19，#64–#74 全部 resolved / non-issue 确认）

- **首轮验收（2026-09-18）阻塞两项**：conv_int_str 性能回归（80→530ms，#68 删除 str() int 快路径）+ 系统性微漂移（binop_int/char_at 等 +2~8%，疑似 always_inline 融合处理器内联 ToString 致分发器布局膨胀）；#74 Windows 实机门槛待执行。
- **红方补齐（`21a100d8` + Windows 门禁执行）**：恢复 str() int 快路径（与 ToString 渲染逐字一致，性能零损失）+ 融合诊断文本下沉 noinline `BuildBinopConstTypeMessage` 消除布局膨胀；Windows 实机（x64/VS2022）全量构建 RC=0 + 套件 **909/909 全绿**；连带修复 `00035e88`（LLP64 %llx 拓宽：hex/oct/format 负 int64 截断）、`55c54ba8`（pty.poll() 僵尸进程探活 bug，waitid WNOWAIT）、`512beb47`（5 项 os.popen 测试可移植化——即阶段 6 报告 §5 的建议项）、`2ade9a0e`（run.ps1 .expected 合并 stderr 对齐 run.sh）、`6f75ca61`（两个 stdout-park pty 套件 Windows SKIP 约定）、`2ad95e11`（mem_suite 键成员环测试对齐封闭键契约）。
- **蓝军第二轮验收（2026-09-19，HEAD 13610ce7）**：9/9 守卫转正复验、13 电池 + 验收探针 + JIT 双模式探针全过；全量双轮 **910/910 全绿** + SPEC **371/371**（红方 macOS 复验一致）；**A/B 复验（b7c4dbe4 vs 13610ce7 ×2 轮均值）**：conv_int_str 79.5→80.5ms（回归消除）、binop_int +1.4%、char_at −0.9%、dict_get_set −0.1%、list_append_pop −0.5%——首轮微漂移全部消除，无新增确定性回归（set_member 单轮 +9.5% 为离群，复跑 423ms 回族内）；baselines.md Machine-3 表已随 21a100d8 刷新。
- **蓝军 Windows 复验（bundle 同步 13610ce7）**：build RC=0，套件 906/909——3 失败（extern_shadow/extern_warning/http_fsread）为会话级环境项（standalone/Process 管道/全类别扫描均复现失败=0，红方同机 909/909），**9 守卫全过**；详见 `../stage6_report.md` §7.4。
- 11 张 tofix 单 rename `_resolved`（#73 为 non-issue 确认）；issue 状态行与本表同步。

### 阶段 7 修复验收（2026-09-27，#75–#90）

| 75 | typed catch 容器/类实例过滤：ObjectTypeMatchesCatchFilter 镜像 type() 链 + 基类链 | 642a0ded | test_typed_catch_container.al 转正（4 场景）；双轮 1012/1012 |
| 76 | throw 容器字面量按值解析 + 悬尾二元运算符硬语法错误（根修） | 75fe50a5、3bac1d5f | test_throw_container_literal.al 转正；dict 字面量钉改正向 PASS |
| 77 | catch 过滤类型名接受 function 关键字 | 28ea6fe6 | test_catch_function_filter.al 转正（编译+匹配+可调用） |
| 78 | SPEC §18.1.5 规则 6 定案为已实现语义（实现不动） | 4c60939e | test_finally_edge_cases case 5 维持 PASS；SPEC 已刷新 |
| 79 | 未捕获报告保留原始 ExceptionInfo 形态（去 RuntimeError laundering/位置重复） | d1e84ae0、1d790b99 | test_uncaught_exc_instance_format 按新契约匹配（无前缀+位置单次）；test_throw_error 锚点收紧 |
| 80 | .alc 载荷校验和 + fail-fast 反序列化 + 计数上限（kCacheVersion 保持 1） | fbb164ae | test_alc_corruption_robustness.al 全场景转正 |
| 81 | 字节码 dump TryEnter 按 64 位布局解码 | 72572ba7 | test_tryenter_dump_decode.al 转正（catchPc=6） |
| 82 | 反射内建统一过 CheckPrivateAccess（vars/dir 剔除私有名） | 0d1b50d6 | test_reflection_private_bypass.al 转正（四态拒绝） |
| 83 | and/or 引导性错误 'and' is not an operator; use '&&' | 490ec28a | test_and_or_guiding_error 按 .expected 精确命中 |
| 84 | 悬尾运算符硬错误（真根因）+ eval/exec 编译失败抛可捕获 RuntimeError + SPEC §18.6 同步 | 3bac1d5f、4c60939e | test_eval_syntax_error_silent 重写后三段全 PASS |
| 85 | json decode 错误带位置 + 顶层 stringify 严格 | 023bcac1 | test_diag_fidelity.al 转正（三段断言） |
| 86 | int()/float() 双侧严格解析（Owner 定案方案 b） | 3637ac4a、e63c705d | strict 守卫转正；conversion_error_paths 维持 PASS |
| 87 | json 原始数字文本保真（marker 替换 + 位置映射，结构性修复） | ccad1262 | test_json_edge_cases 按新契约同步全过 |
| 88 | open 内建别名移除 + 引导性 NameError 指向 fs.open | e63c705d | 引导性报错实测；套件 open 面全过 |
| 89 | §21.1 模块工具链一致性约束文档化（三阶段提案的阶段 1） | eb6d7b6f、4c60939e | SPEC 行核实；status 形态/ABI 冻结保持 open 跟踪 |
| 90 | 客户端默认 TLS 校验 + verify/caBundle 七动词 + VerifyError + 服务端 TLS | 1a44a7a0 | test_tls_verify.al 运行时三态实测（新增永久守卫）；双轮 1012/1012 |

## 阶段 7.5 新增（2026-09-28 立单 #91–#100；协程全流程专项审计）

- 插入于阶段 8 之前的紧急专项：协程（Coro）是底层运行基础，全面梳理 + 守卫落盘 + 缺陷暴露。报告见 `../stage75_coro_report.md`。
- 新增 issue #91–#100：**高 2**（#91 主协程阻塞守卫四站点死代码→争用 mutex 永久死锁，SPEC 13.13.1 违反；#92 并行互查 .result 永久忙等——assist 循环 RUNNING 分支缺失，环检测结构性不可达）、**中 4**（#93 waitAll/waitAny intMode 盲区跳过句柄校验、#94 channelSelect 空/非法 cases 永久停车、#95 单 worker×并行运行时行为分歧〔故障类形态/waitAny 拦截/致死时机〕、#96 单 worker 故障投递位置敏感可致死）、**低 4**（#97 wg.add 负值跌破 0 静默、#98 生成器 type 名+终态重抛类退化、#99 coroutines() 不含停车协程〔规格澄清提案〕、#100 recover() finally 外静默 void〔规格澄清提案〕）。
- 测试落盘：`tests/coroutine/test_audit_*.al` 11 个文件 ~120 断言（wait 组合子/channel 边界/select 边界/mutex·atomic/waitGroup/cancel 矩阵/生成器/panic·recover/状态/变体/主协程双模式），6 运行时模式矩阵（默认并行/单 worker/stress/jitoff/两种组合）× 多轮全绿；探针 19 个（/tmp/opencode/probe_*）。
- 正向面结论：句柄契约、cancel 全矩阵（含四类停车剥离）、channel/select/mutex/atomic/coScope/waitGroup 边界、panic 单层语义、生成器全特性、主协程合法双模式 I/O 全部合规；全量套件双轮 1025/1025。

### 阶段 7.5 修复验收（2026-09-29，#91–#100）

| 91 | 主协程争用锁守卫 `self == mainCoro_`（SPEC 13.13.1）；all-asleep 检测实现后撤回（假阳性风险，挂死诊断留给 watchdog） | cdb232d4、f626a95a | probe91 双运行时 ✓；合法双模式不受影响 ✓ |
| 92 | assist 循环 RUNNING 并入停车分支，环检测注册点必达 | 91ac9d8c | 审计期挂死探针现 rc=0，双观察均 RuntimeError ✓ |
| 93 | waitAll/waitAny 校验前 FlushIntElements | 3d9d1c1c | 纯 int 列表 → TypeError ✓ |
| 94 | channelSelect 入口空/项校验 | 85478d26 | 空 cases/int 项/非法 kind → TypeError ✓ |
| 95 | 故障投递统一（并行形态为权威）+ 内建异常类放开用户构造 | 88110ea0、6bc2317e、f10f8cb4 | 双运行时四形态逐字一致 ✓ |
| 96 | observerDriveTarget_ 泵包含 + 嵌套切片 coro 跟踪恢复 | 88110ea0、c4897bb1 | 平态单 worker 可捕获 ✓；**残留 #108**（单 worker+stress 组合；已随其修复闭环，2026-09-30 验收） |
| 97 | wg.add 负值跌破 0 拒绝 | 85478d26 | add(-1) → ValueError；跨零唤醒 ✓ |
| 98 | 生成器 type 名 + 终态重抛类保留 | 3edf231f | generator 六类型名 + repeat-next 逐字一致 ✓ |
| 99 | coroutines() 快照合并停车/结果等待者 | f0dd60c8 | 停车可见（len=2）+ 排空 ✓ |
| 100 | recover() finally 外编译期拒绝 | 18f696d9 | 引导性编译错误；SPEC 13.6.1 同步 ✓ |

- 验收记录：`../stage75_coro_report.md` §9（含 Windows 实机三模式全绿、#108 跨平台复现、守卫转正清单）；`tofix_issue_91..100_resolved.md` ×10。
- 红方修复批次连带交付（自 filed issue #101–#107，均带修复验证）：内建异常类可构造、`coro` 裸匿名函数、wg.wait 超时形态、退出期 result join、单 worker stress 加固、合成 SIGWINCH。
- 验收期基建：套件断点续跑（`f5da2fd0`，run.sh+run.ps1，规则入 AGENTS.md）。
- **Windows 实机全轮验收（2026-09-29，直连通道 ssh <windows-host>）**：并行全轮 1046/1047（唯一失败 gc/mem_suite = RSS 记账噪声——同一二进制不同轮失败项漂移〔exception_churn FAIL↔PASS plateau〕，历史 ASan 零实漏，权威门禁为 Linux LSan）；http×6/pty×2 首跑抖动复跑全绿。**单 worker 全轮 1045/1047**：发现两项 Windows 平台缺陷——**#109** 单 worker 让出重派发顺序与 POSIX 分歧（state 观察 ready/done 而非 suspended，test_co_block 确定性红）、**#110** 停车协程在场时主协程 exit(0) 以致命 SystemExit 渲染（退出码 1）。stress 轮：24 测试协程语料全绿（完整全轮待续跑，断点基建就位）。Windows 验收结论：**协程功能面在三模式下正确，两项平台调度/退出缺陷待修（#109/#110），mem_suite RSS 判定为咨询性噪声**。

### #108/#109/#110 红方修复（2026-09-29 合入；2026-09-30 蓝军验收通过）

| 108 | 故障分类标记（observerDriveTarget_/sliceNoObserver_）异常路径泄漏 → `SliceFaultClassifyGuard` RAII 化四个驱动点；MnWorkerTopLevel() 隐性 no-op 恢复移除；新增 AL_CO_TRACE 故障路由/处理器搜索/泵结构诊断 | 59e4a74a | macOS 复现组合 5/5 致死 → 10/10 PASS；三模式 + audit 守卫×11 全绿；Windows 10/10 |
| 109 | 裸 yield 停泊与抢占停泊轮转资格不分 → `HeapFrame::yieldParked`（仅 InstYield 置位）+ main-yield 后单轮 pass 跳过；其余 pass 照常派发（保 waitgroup 推进/废弃帧可回收/抢占公平） | 35aa2918 | Windows test_co_block 3/3 红 → 10/10 绿；state_matrix/waitgroup 转绿；两版中间方案经基线对照否决回退 |
| 110 | #108 同根因：泄漏标记使 main 的 SystemExit 判入泵包含 → deferred fatal（rc=1） | 59e4a74a（随 108 闭环） | Windows https SKIP exit(0) rc=1+致命渲染 → rc=0 干净退出，多次复跑稳定 |

- 全量回归（macOS，59e4a74a+35aa2918）：主套件 **1053/1053**、stress 轮 **1039/1039**、SPEC **379/379 ×2**、
  ut 203/203、`tests/gc/mem_suite` 29/29（中途两版方案曾引入 mem_coro_abandon 真实回归，基线对照捕获后回退收敛）。
- Windows 实机（<checkout>，MSVC）：#108 组合 10/10、#110 SKIP exit(0) rc=0、#109 三守卫转绿；
  协程类目裸跑仅余 5 项与 macOS 相同的 harness 依赖项（stdin/.expected/interactive），非回归。

### #111/#112 红方修复（2026-09-30，蓝军验收通过）

| 111 | #109 回归（yieldParked 按轮排除 → main 连续 yield 时永久饿死 → 观察链楔死）改为**所有权规则**：readyQueue_ 持 1 引用，refcount==1（句柄已丢）照常轮转（fire-and-forget / 废弃回收），refcount>=2（句柄持有）冻结至观察驱动；kYieldParkFreezeMs 阀门 + 阻塞泵目标两类释放 | c094e749 | 全量套件 3 连跑（27 调度轮）零楔死全绿；8 victim × 4 模式 × 3 轮 96/96；**验收期新发现回归面 → #114 open**（冻结阀门释放 × 观察者驱动竞窗 → double-run abort，default ~12%，parent 0/30 对照） |
| 112 | 自引用闭包（`name = function(){...uses name...}`）错误绑定模块符号：① CompileAssign 预绑定（全作用域链未绑定才登记局部，类属性/extern/const/先读跳过）② 调用路径 LEGB 修正（scope-chain 提升到模块 global 前）③ 直接读守卫（spec 6.7 先读后写编译错误存活） | ed49509 + affa2c65 | 三变体（NameError/静默错绑/定时器重武装）全修复；语义保持探针全过；test_class_barename_* ×6 + test_anonymous_func 全过；全量套件 3 轮全绿 |

- 同期 GC 批次（原编号 #108 与 fault-escape 单冲突，**改号 #113**）：堆损坏两排序危害（stats 走查 × SweepPhase 无锁摘链；ReleaseAll 子槽次序）+ slab 线程缓存单向囤积（RSS 随跨线程交接累积）修复（`3dc4f44b`+`59036c70`，判定工件 `3ef57319`）→ **蓝军验收通过**（复现协议 8/8 干净，修复前 2/8 SIGSEGV；mem_suite RSS 噪声咨询项一并收敛）。详见 `tofix_issue_113_resolved.md`。
- **验收期新开**：#114（#111 修复回归面，double-run abort）、#115（mn_chaos 单 worker+stress worker 组饥饿，**长期既有**——804e19fb 审计基线即 2/5，四代构建同量级，非批次引入）。#107（stress double-run）行为未变（守卫触发钉住，进程不亡）。
- **状态行闭环**：#108/#109/#110（上批）/ #111 / #112 / #113 → resolved；`tofix_issue_108..113_resolved.md` ×6（#113 为补录）。

### #114–#116 修复与复核（2026-10-01）

- **#114（#111 回归面，double-run abort）**：open 待红方修复；复现驱动已落盘
  （`tests/coroutine/scheduler_probes/probe_double_run_hunt.al`，四模式参数，命中即 FAIL）。
- **#115（mn_chaos 单worker+stress 饥饿，长期既有）**：open 随单 worker 专项；复现驱动已落盘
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

## 未决问题收口专项（2026-10-01 起）

> 立项：清点 reviews/issues/ 全部 open 单并依次闭环。范围：#102/#103/#104/#105（修复已入树待验收）、#107/#114（高·调度器 double-run）、#115（低·单worker+stress 饥饿）、#89（设计·status 形态+ABI 冻结）。执行者兼任红蓝（用户指示）。
> **2026-10-02 收口完成**：范围内除 #115（维持 open，深挖归单 worker 专项）外全部闭环；同日完成红方批次（2026-10-01/02 六提交）蓝军审计——`50045312`/`08c18fa9`/`f0f97dbb`/`bb81041e`/`df2a5115` 通过，`c7d32c3f` 本体通过但新立 **#118**（静态解析分叉三形态 + spawn 缺参既有缺口，3 RED 守卫落盘，主套件预期 +3 失败记账）。全量双轮 1059/1059 ×2 + SPEC 379/379 ×2（守卫落盘前基线）。

| # | 分类 | 风险 | 状态 | 标题 | 日期 | 测试用例路径 |
|---|------|------|------|------|------|--------------|
| 101 | 异常系统（内建类构造） | 低 | **resolved**（2026-09-29 随 #95 批次修复合入 `f10f8cb4`，蓝军验证通过；tofix 补录档案） | 内建异常类放开用户构造（typed catch/MRO/重抛全链验证） | 2026-09-28 | tests/exception/test_typed_exception_constructors.al + tests/coroutine/test_generator_type_and_refire.al 子类段 |
| 102 | 协程创建/解析器 | 低 | **resolved**（2026-10-01 验收通过） | 裸匿名协程调用尾参数被静默丢弃 | 2026-09-28 | tests/coroutine/test_co_anonymous_forms.al（调用尾场景转正） |
| 103 | 协程同步原语 | 中 | **resolved**（2026-10-01 验收通过，守卫补强两场景） | wg.wait(ms) 静默吞参数 → 永久挂死；修复为 wait([timeoutMs]) 超时形态 | 2026-09-28 | tests/coroutine/test_co_wg_wait_timeout.al（3 模式全绿；+并发等待者隔离/复用探测） |
| 104 | 协程运行时（M:N 退出协议） | 高 | **resolved**（2026-10-01 验收通过，守卫补强断言阶段） | 退出期死锁：worker 停在结果等待 cv 上时 MnShutdownWorkers join 永久阻塞 | 2026-09-28 | tests/coroutine/test_co_shutdown_result_wedge.al（3+1 模式全绿） |
| 105 | 协程运行时（单 worker 遗留路径） | 中 | **resolved**（2026-10-01 验收通过；新增缩放守卫补单 worker select 覆盖） | 并行设计的压力复现用例在单 worker 模式崩溃/挂死（select 撕除 SIGSEGV/挂死 + spawn 链挂死） | 2026-09-28 | tests/coroutine/test_co_mn_spawn_chain.al + test_co_channel_select_churn_scaled.al（新守卫 4 模式全绿） |
| 106 | 协程运行时（stress × 原生结果） | — | **non-issue（撤销）**（2026-09-28 定性：进程 CWD 伪影，相对路径断言非解释器缺陷） | stress 调度下 co 原生模块函数结果偶发错误 | 2026-09-28 | 现状钉 tests/coroutine/test_audit_variants.al（CWD 修正后全绿） |
| 107 | 协程运行时（M:N 调度器/所有权） | 高 | **resolved**（2026-10-01 修复：入队握手集中化 EnqueueRunnable；3/3 复现 → 5/5 绿 + 守卫恢复 stress 模式） | stress 调度下 park-registry ping-pong 触发 double-run 守卫 SIGABRT | 2026-09-28 | tests/coroutine/test_co_park_registry_dedup.al（stress SKIP 门禁移除，3 模式全绿） |
| 114 | 协程运行时（M:N 调度器/所有权） | 高 | **resolved**（2026-10-01 修复：与 #107 同根因；四模式 × 40 轮探针 0 命中） | yieldParked 冻结阀门释放 × 观察者驱动竞态 → double-run abort（default ~12%） | 2026-09-30 | tests/coroutine/test_co_yieldpark_wedge.al（原 wedge_repro 更名；复现驱动 probe_double_run_hunt 已随 2026-10-05 卫生批次移除，等价验证 = 守卫 ×3 模式轮） |
| 115 | 协程运行时（单 worker 同步 × stress） | 中（反转后降级：测试不变量健全性，非运行时缺陷） | **resolved**（2026-10-02 蓝军验收通过：反转论证严格复核成立——单 worker 单线程 ≠ 跨协程指令级顺序，微切片 RMW 丢更新属 Go 式合法语义，原「顺序语义损坏」定性作废；探针独立复跑 3×0/5） | 单 worker+stress 组合：mn_chaos worker 组计数冻结 | 2026-09-30 | tests/coroutine/test_co_mn_chaos.al（单发组合 env 见单据；复现驱动 probe_chaos_single_stress 已随 2026-10-05 卫生批次移除） |
| 117 | 协程创建/编译器 | 低 | **resolved**（2026-10-01 修复：模块级函数 de-kwargs + 其余形态引导错误；SPEC §13.1 同步；2026-10-02 蓝军审计发现静态解析未覆盖遮蔽/重绑定面 → 新立 #118） | `co` 调用不支持关键字实参（误导性报错） | 2026-10-01 | tests/coroutine/test_co_call_kwargs.al + test_co_call_kwargs_negative.al（3 模式全绿） |
| 118 | 编译器×协程（#117 审计延伸） | 低-中 | **resolved**（2026-10-02 蓝军验收通过：四守卫 3 模式全绿 + 假阳性探针 4/4 + 15+1 写入站点穷举核对；两观察项记录于验收节不阻塞。红方修复：CompileCo kwargs 三道作用域拒绝（遮蔽/闭包捕获/重绑定——moduleFuncRebindNames_ 15 写入站点记录）+ SpawnCoroFromStack 缺参方向默认值填补/missing required argument（方法分支同族）；三枚 RED 守卫转绿 + 新增闭包守卫；SPEC §13.1 同步） | `co` kwargs 静态解析与运行期实际被调者分叉：参数/局部遮蔽同名模块函数时静默错绑（形态 A）、元数不同时误导性运行时错误（形态 B）、模块级重绑定后编译期以旧签名误拒而普通调用同程序通过（形态 C）；关联既有缺口 F-2——co spawn 缺参方向无元数检查（延迟报 uninit） | 2026-10-02 | tests/coroutine/test_co_kwargs_shadow_reject.al、test_co_kwargs_rebind_reject.al、test_co_spawn_missing_arg_reject.al（均已转绿）+ test_co_kwargs_closure_shadow_reject.al（新增，绿） |
| 119 | 测试基建（tests/http 临时目录生命周期） | 低 | **resolved**（2026-10-02 蓝军验收通过：scratch 计数 0→0、存量 52 清零、断言语义零改动；try/finally 全路径清理 `4c28433e`） | `test_server_tls.al` scratch 目录仅入口清理、无出口清理——断言失败/中止/超时被杀即泄漏 `.tmp_srv_tls_<pid>/`（含自签名密钥材料），实证 52 个 | 2026-10-02 | tests/http/test_server_tls.al（泄漏源本身；守卫断言零改动） |
| 120 | SPEC 测试基建（dogfooding） | 低 | **resolved**（2026-10-02 蓝军验收通过：delay_server.al 并入 SPEC 套件全绿、test_http_timeout 重叠窗口真并发、dogfooding 恢复。红方迁移：#123 修复后重启——delay_server.al 落盘（PyFloatStr 保真 Python str(float) 形态 + lifetimeSec 自终止参数）、run.sh 换启动命令 + 就绪探测、delay_server.py 删除；test_http_timeout 四段全过 + 重叠延迟真并发） | `tests/SPEC/support/delay_server.py` Python mock server 违反 AGENTS.md dogfooding 铁律（ALang http.server 能力已覆盖）；固定端口 19199 无就绪探测 | 2026-10-02 | tests/SPEC/12_module/3_native/3_http/test_http_timeout.al |
| 121 | GC 测试基建（dogfooding） | 低 | **resolved**（2026-10-07 Windows 门禁通过：mem_monitor.al 落盘（sys.processMemory 采样 + compute_verdict 纯计算逐分支移植）；等价验证对照 Python 参考实现 40/40 判定一致含 5 组 ASan 合成用例 + mem_suite 29/29 全绿；run.sh 内联 import 改 --recompute 委派、run.ps1 换 .al monitor、mem_monitor.py 删除；plot_mem.py 豁免维持；Linux 门禁随下次 Linux 全量套件复核） | mem_suite 双 Python harness：mem_monitor.py（/proc+Win32 采样+判定单源）、plot_mem.py（matplotlib）违反 AGENTS.md dogfooding 铁律 | 2026-10-02 | tests/gc/mem_suite/run.sh（消费方；src/*.al 为被测语料） |
| 122 | 编译器（顶层 if×try 补丁簿记） | **高** | **resolved**（2026-10-02 蓝军验收通过：守卫 RED→GREEN 实测 + AST 授权收窄/跳转重映射审读通过。红方修复 `93dda20f`：真根因=`return function Name(){}` 解析拆分的指令流相邻配对启发式误命中守卫体内 void return + 后续函数定义，交换破坏守卫跳转/返回值/Store 三重；改 AST 相邻性配对 + 交换时跳转重映射；守卫转绿 + 206/206 ×2） | 顶层早退守卫（`if cond { ...; return }`）+ 模块后部 try 块 → 守卫假分支跳入 return，模块静默 rc=0 退出、后续语句零执行——rc 判定守卫测试假绿（发现路径：issue_119 的 scratch 清理改造当场触发）；偏移敏感 | 2026-10-02 | tests/control_flow/test_if_return_try_body_execution.al（已转绿） |
| 123 | http.server（每实例 handler 派发） | **中** | **resolved**（2026-10-02 蓝军验收通过：守卫实测转绿 + 异步完成所有权形态与 SSE 流对齐。红方修复 `931db971`：真根因=hv 服务端单工作线程上的逐请求同步阻塞（ctx handler 等 responseReady + setThreadNum(1)），与 M:N 调度器无关；非流式改异步完成（HTTP_STATUS_NEXT + 完成路径写响应/接管 req 所有权）；守卫转绿 + http 40/40 ×3 全绿） | 单实例内重叠慢 handler 串行化：3s+3s 错峰 1s 的第二请求实测 5.03s（=前序剩余+自身，背靠背）；park/自旋/流式三形态均串行，双实例并行完全正常（3.03s）——即时 handler 可在 park 窗口插入，慢 handler 队列阻塞全部后续流量 | 2026-10-02 | tests/http/test_http_server_concurrent_delay.al（已转绿） |
| 124 | 协程运行时（channel 原语/值生命周期） | 高 | **resolved**（2026-10-10 蓝军验收通过：双守卫 ×3 模式 27/27 + 全量套件绿） | 会合与 channelSelect 交接路径引用计数下溢（net -1）：传输对象提前释放/槽位复用别名 | 2026-10-03 | tests/coroutine/test_co_channel_rendezvous_object.al、test_co_channel_select_object_handoff.al |
| 125 | 协程运行时（GC 根集完整性） | 高 | **resolved**（2026-10-10 蓝军验收通过：双守卫 ×3 模式 + 全量套件绿） | parked 观察者与 assist 驱动目标不被 mark 追踪：sweep 无视 refcount 释放运行中帧 | 2026-10-03 | tests/coroutine/test_co_mn_gc_result_waiters.al、test_co_mn_gc_assist_drive.al |
| 126 | 协程运行时（完成记账一致性） | 高 | **resolved**（2026-10-10 蓝军验收通过：双守卫 ×3 模式 + 全量套件绿） | DONE 收尾记账缺口：stdin 注册表不清除、assist 完成不唤醒 waiter、单线程清扫缺 StdoutTeardown | 2026-10-03 | tests/coroutine/test_co_stdin_cancel_parked.al、test_co_stdin_cancel_parked_child.al |
| 127 | 模块 API（park 生命周期/帧安全） | 高 | **resolved**（2026-10-10 蓝军验收通过：守卫 ×3 模式 + 全量套件绿） | 晚到完成对已释放帧 CoroUnblock：fs/os/pty/time-pool/http 无 abandon 钩子 + dnsResolve 后台线程无 retain | 2026-10-03 | tests/coroutine/test_co_os_cancel_late_delivery.al |
| 128 | 协程运行时（调度器线程契约） | 高 | **resolved**（2026-10-10 蓝军验收通过：三守卫 ×3 模式 + 全量套件绿） | waitAny 在 worker 内执行主线程泵体：裸迭代 readyQueue_ 数据竞争 + 缺 parkTeardown 排除 + 自旋 | 2026-10-03 | tests/coroutine/test_co_waitany_worker_parallel.al、test_co_waitany_park_cancel_teardown.al、test_co_waitany_park_undriven_completion.al |
| 129 | 协程运行时（取消时效/原语健壮性） | 高 | **resolved**（2026-10-10 蓝军验收通过：三守卫 ×3 模式 9/9 + 全量套件绿） | cancel 落在 RUNNING→park 同切片窗口即丢失 + mutex 死主不转移 + wg.wait 非 coroutine 上下文 nullptr + sc.wait 持锁驱动 | 2026-10-03 | tests/coroutine/test_co_cancel_park_window_race.al、test_co_mutex_owner_fault_waiters.al、test_co_scope_run_during_wait.al |
| 130 | 协程运行时（故障传播保真） | 中 | **resolved**（2026-10-10 蓝军验收通过：守卫 ×3 模式 + 全量套件绿） | ThrowCoroFault 丢弃 value/extAttrs：sys.exit(7) 经 .result 观察 .code 丢失 | 2026-10-03 | tests/coroutine/test_co_fault_result_typed_attrs.al |
| 131 | VM 运行时（GC/Upvalue 所有权/取消路径） | 高 | **resolved**（2026-10-10 蓝军验收通过：钉住双测试 + 全量套件三轮绿） | 取消停泊协程 + AL_GC_THRESHOLD=1 压力：MarkProcessOne 段错误残余（单 worker 确定性） | 2026-10-04 | tests/gc/test_gc_coro_cancel_frame_churn.al、test_gc_coro_rethrow_queue_ref.al |
| 132 | 模块系统（name/attr 作用域撞名） | 中 | **resolved**（2026-10-10 蓝军验收通过：守卫转绿 + 全量套件绿） | 模块 name/attr 作用域撞名 | 2026-10-05 | tests/module/test_module_name_attr_collision_scope.al |
| 133 | 原生模块（pty Windows ConPTY DA1 输入死锁） | 中高 | **resolved**（2026-10-10 蓝军验收通过：W2 全量三轮 pty_da1 UT + conpty UT + pty 类目全绿；tofix_issue_133_resolved.md 恢复命名） | ConPTY 会话 DA1 请求后输入死锁 | 2026-10-06 | tofix_issue_133_resolved.md 验证配方（Windows 实机） |
| 146 | 标准库（字符串方法能力缺口） | 低 | **resolved**（2026-10-12：无参 strip/lstrip/rstrip 去首尾/左/右空白（空白集同 trim），带参前后缀剥离不变；SPEC §12.3/§9.6.11 同步；守卫 `tests/string/test_str_strip_trim_forms.al` 双轮绿，实现 `17300502`） | 字符串缺无参空白 trim（strip/rstrip 仅做前后缀剥离） | 2026-10-08 | 守卫已落 `tests/string/test_str_strip_trim_forms.al` |
| 134 | 原生模块（pty Windows ConPTY 输入投递） | 中高 | **open**（2026-10-10 W6 实机复核：driver_repaint.al 单轮 0/46 不复现（repaint 0/16、burst 0/8、resize/early 0）——与"负载/时序相关，无法内树确定性复现"的定性一致，单轮不能确证也不能否证；OS 级 ConPTY 宿主缺陷定性维持，定论待下游 FA harness 会话。原证据：扩展探针四形态实测 repaint 14/48、burst 6/24、resize/early 全零；零 ALang 代码原生对照子进程同形态同丢（2/16 VT ReadFile、3/16 记录直读、3/8 burst），记录模式证明注入按键从未成为子进程控制台输入记录，丢弃点在 conhost 输入管道内部；仓库内无修复面。缓解实证：帧合并单写丢失率 25%→4.3%（~6 倍，z≈4.5）不能归零；探针+证据落位 agent/pty_input_drop/，待蓝军审计复核归因） | ConPTY 会话内注入按键在子进程持续重绘期间被吞（下游 e2e 断言后冻结 75s+ 的触发源）；触发条件=重绘输出与注入并发，窗口操作/启动窗口本身不触发；应用侧双向不可观测（写恒成功、无 ACK 通道） | 2026-10-06 | agent/pty_input_drop/（driver_repaint.al + fixture_repaint.al + native_child.c 对照，复现命令内嵌 issue 单） |
| 135 | VM/GC 分配器（slab 共享 freelist 饥饿） | **高** | **resolved**（2026-10-07 修复：`SlabAllocator::Refill` 整段搬运共享 freelist → 有界批次（kRefillBatch=64）；Windows ASan mem_suite 29/29 全绿 + coro_abandon 探针 b96=11 页恒定；AL_CO_MN=0 对照 330 倍页差实证） | 默认 M:N 运行时下 GC 堆驻留棘轮：Refill 在私有 cache 耗尽时把共享 freelist 整段搬进单线程 cache，屏障清扫（单执行器 free）× 多 worker 分配形态下，其余 worker 永久饥饿 carve 新页——coro_abandon 16s +246MB、coro_lifecycle/string_join/exception_churn 同族小步棘轮；GC live 恒小（收集正确），纯分配器驻留 | 2026-10-07 | tests/gc/mem_suite/run.ps1（ASan verdict-mode 门禁）+ [GCPAGES] 探针复现命令内嵌 issue 单 |
| 136 | 协程运行时（GC safepoint 屏障覆盖面） | **高** | **resolved**（2026-10-09 蓝军验收通过：tests/ut/safepoint_pool 五探针独立复跑全绿（fresh-exec 返回/并行与单 worker mark 期变异/RunFunctionToCompletion 双模式）；全量套件三轮 1113+1097+246 全绿；benchmark 无回归（baselines.md 2026-10-09 记录）） || pool/宿主线程在派发循环内自由执行不达 safepoint：屏障 mark/sweep 与容器变异并发 UAF（TSan 50 race 实证）、fresh pool exec 无基帧嵌套循环死循环、RunFunctionToCompletion 计数污染屏障提前触发——quorum 成员资格静态而「正在执行 ALang」动态 | 2026-10-05 | tests/ut/safepoint_pool/（needs_lang_obj）+ tests/http/test_http_post_streaming_gc_churn.al |
| 137 | VM 内存安全（未定位野写） | 中 | **open**（2026-10-10 蓝军审计改判：TSan 复核需 Linux x86_64 实机（build.sh -T 拒绝 Apple arm64），本会话无 Linux；复现失败结论与尾置缓解维持，待 Linux TSan 会话复跑最小复现 + safepoint_pool UT 后验收。原记录：2026-10-07 布局重建复现实验：把 `poolQuorumDepth_` 移回 VMExec 中部逐字节重建崩溃时代布局（sizeof(VMExec)=1664、allUpvalues=vm+2120、execCtx=vm+3792），TSan 全量插桩下 `n = 1` x8、500 轮 GC churn x6、当前布局 x15、safepoint_pool 全量 UT——全部 0 崩 0 race + Run 后成员自检（allUpvalues_/execCtx_/currentCoro_/observerDriveTarget_/coroSavedStack_/openUpvalues_/sysmon_.vm_）干净；时代树与 HEAD 间唯一代码提交即 quorum fence `12fa2734`，野写者被其行为改动之一消除；尾置缓解保留为纵深防御；写者身份未逐指令定位为已知残留，issue 单附再次显形时的三件套抓捕配方） | 仅 TSan 全量插桩复现（macOS arm64）：`n = 1` 最小程序首个 GC 屏障轮 `ReapDeadUpvalues` 读 `allUpvalues_ == 0x52/0x56` 或 SysmonPoll 读 `execCtx_` 坏值；0x52/0x56 非任何枚举值（CodeModule=4，41 Op、26 SlotType 均不符），系野写原始字节；普通/ASan 构建干净；向 vm.h 三 struct 中部插字段会再次显形（#136 修复即实测触发过） | 2026-10-06 | 复现命令内嵌 issue 单（无守卫，TSan-only） |
| 138 | fs（Windows 平台能力缺口） | 中 | **resolved**（2026-10-10 蓝军验收通过：W4 attrib +h 对照探针 PASS（hidden=true/system=false、scandir 携带标志、normal 对照 false）。原记录：2026-10-08 修复 `819ff7ff`：fs.stat/scandir 增加 hidden/system 字段（Windows GetFileAttributesExW，POSIX 恒 false），Windows ctime/atime 由 Win32 文件时间填充；win-host 实机 attrib +h 对照验证通过，SPEC §12.3.6 同步；win-host 聚焦回归 coroutine/class/fs/string 三轮 247+247+153 全绿） || Windows 文件属性（hidden/system）未暴露：`fs.stat`/`fs.listDir` 无平台原生隐藏语义字段，下游只能按 unix dot 惯例近似（非 SPEC 违背——§12.3.6 字段表与实现一致，属能力缺口） | 2026-10-07 | 复现命令内嵌 issue 单（attrib +h 对照） |
| 139 | runtime（M:N 调度 × signal × watchdog 覆盖面） | **高** | **resolved**（watchdog 失明修复并实测闭环（`614986c1` quiescent blocking pump 检查，30s dump+abort）；死锁本体（waitSignal 无 UI 泵归属）2026-10-08 净化环境重测闭环：任何 env 组合均不复现、泵归属链路静态核对成立、载体用例入库 `5452c780`——进程从无声挂死变为可观测 abort，现进一步为不复现） | `signal.waitSignal` 在无 UI 泵的 M:N 进程死锁：事件循环停在无注册唤醒的阻塞泵上，基础 watchdog 30 秒 stale-timer 检查对该形态沉默 | 2026-10-07 | 复现命令内嵌 issue 单（Windows 11 修剪版最小负载） |
| 140 | tests/coroutine（测试设计债） | 中 | **resolved**（2026-10-08 修复 `abccf0c3`：按方向 1 重设计——保留主协程预投喂、删除 feeder 协程（双重投喂在当前 stdin 队列语义下不可满足是根因）；协程上下文 feedInput 覆盖由 test_co_input_prompt_once.al 承载；三模式轮实测全绿） || `test_co_intrinsic_io.al` 双重投喂形态在当前 stdin 队列语义下不可满足，Windows 默认轮固定红点，掩盖新增回归 | 2026-10-08 | tests/coroutine/test_co_intrinsic_io.al |
| 141 | VM 内存安全（slab 堆内陈旧写→延迟野解引用） | **高** | **open**（审计推进：2026-10-08 白盒审计（会话内静态走查）：九个 frame_->type 写点全部写前重取址（干净）；发现一个真实写者类——FindLoadedName 的模块 attrs 路径可把 FlatHashMap 内部指针交给开放 upvalue，InstStoreUpvalue 的 *stackPtr 写在 attrs Rehash 后即为野写（小枚举 NaN-box tag 字节，与 #137 签名同族，延迟显形链与 FA 形态一致）；修复方向 (c)（禁止 attrs 源开放捕获，回填 vars 后按 vars 捕获）待语义定案，或待金丝雀现场指纹） || FreeAccess（Windows ASan）点击 A 区域一次性崩溃：`Refill` 共享 freelist 行走（gc.h:347）野指针 AV，T13=M:N worker——共享 freelist 第 2 节点 `next` 为野值；slab 页内无隔离区 ASan 不可见；崩溃树含 `12fa2734`（#137 关单实验不覆盖 Windows+FA 路径）；#135 有界 refill 使 freelist 深驻留（f 实测 7478）= 陈旧写落点漂移的显形放大器；分配器守恒已实证（VERIFY 双级全绿） | 2026-10-08 | 复现命令内嵌 issue 单（pty 自动化 soak 配方；守卫=金丝雀/走查默认在线） |
| 142 | VM/事件循环（停机路径） | 低 | **resolved**（2026-10-08 修复 `19ba79ed`：StopEventLoop 以 stopped.exchange(true) 幂等化——仅 false→true 迁移写停机字节，重复调用方成为 no-op（ResetEventLoopStop 重置后重新武装）；EAGAIN 风暴随重复写消失，err.txt 实测 0 行 ERROR） || `StopEventLoop` write(stopPipe) EAGAIN 风暴：停机阶段多调用方紧循环重复停机写填满 64KB 管道（65536 待消费字节），EAGAIN 仅 LOG_E 无幂等/退避——macOS ASan 实测每轮 5-6 万行 ERROR 刷屏 + 关停 CPU 空转；非内存安全 | 2026-10-08 | 复现命令内嵌 issue 单（mem_exception_churn ASan 下 err.txt 计数） |
| 143 | VM/GC 分配器（驻留低效，有界） | 低-中 | **resolved**（2026-10-08 判据修正 + 数据刷新（分配器实现面维持原样）：HEAD release 实测 slabPages 平台约 157 页（守恒成立）且 mem_suite release 29/29 全绿——单据原 9→35 数据早于 #136 等提交、机制已变；候选旋钮（深度自适应批量/carve 溢出限量/高水位下调）ASan 实测均不清除伪影（896→704→640kB）。真根因=判定信号错位：ASan 判定用 ReservedBytes（页棘轮+工作负载瞬态需求形状），泄漏应以 live 地板衡量。修复：ALLOC_TRACE 增发 live 对象数（GcCollector::LiveObjectCount），监控改判相邻尾四分位 live 最小值（post-sweep 地板）增长，实现见 `e0fa885a`——exception_churn/rc_intrinsic_churn 双双转 PASS（地板 27→21 / 515→57），真泄漏探针仍正确 FAIL_LEAK（+48 万对象）） || 有界 refill 后共享 freelist 深驻留：批量 64 相对每轮需求偏小→每轮被打空→空窗超量 carve→页数慢 plateau（守恒实证：页×槽=f+cache+live）；单 worker 同样棘轮（排除跨线程解释）；macOS ASan mem_suite exception_churn/rc_intrinsic_churn FAIL_LEAK 判定伪影（ramp 被拉进窗口），固定 27/29 噪声 | 2026-10-08 | AL_GC_THRESHOLD=5000 AL_GC_STATS=1 AL_SLAB_DEPTH=1 探针（命令内嵌 issue 单） |
| 147 | runtime（观测性：协程 fault 上报 × watchdog dump 覆盖面） | 中高 | **resolved**（2026-10-08 修复 `63f57a9d`：MarkUnobservedFault 标记即打印顶层同格式报错行 + watchdog dump 新增 Unobserved Coroutine Faults 小节（计数/类别/消息/现场，`VM::FormatUnobservedFaults` 互斥保护 sysmon 快照）；先红后绿，watchdog 守卫 5/5 两轮全绿，`--only watchdog,coroutine,gc` 三轮 517 次执行除既有 flakes 外无回归） | 无观察者协程 fault 的上报被延迟到 Run() 正常结束，挂死进 watchdog abort 时 fault 零痕迹：控制台无输出、dump 只含 readyQueue_ 协程（faulted 帧 DONE 不可见），sender-fault 死锁伪装成纯逻辑死锁误导排查 | 2026-10-08 | tests/watchdog/test_watchdog_fault_unobserved_visible.al |
| 148 | 协程运行时（single-worker × waitAll DONE bookkeeping） | 中 | **resolved**（2026-10-10 蓝军验收通过：W3 单 worker 轮在 W2 三轮全绿（修复前 win-host 5/5 确定性失败）。原记录：2026-10-08 修复 `50a13899`+`bfdacb33`：单 worker EnqueueRunnable 直推 readyQueue_ 不 kick 事件环——回调上下文的唤醒落在协调者阻塞于 RunEventLoop 的窗口内，READY 协程等到下一个无关事件才被驱动；新增 coordinatorPumping_ 标志圈定阻塞泵窗口，窗口内推送补发 StopEventLoop（并行运行时已有同形 kick）。macOS 三模式回归 153/153 ×3；Windows 单 worker 轮待下次 win-host 会话复核） || 无驱动 waitAll worker 被完成唤醒到 READY 后不再被重驱：AL_CO_MAXPROCS=1 下 `test_co_waitall_worker_park_observer` Case 2 确定性失败（w2 停在 ready，5/5），多 worker/stress 轮不受影响；single-worker 回归门禁失真，同族 park 路径需排查 | 2026-10-08 | tests/coroutine/test_co_waitall_worker_park_observer.al（单 worker 轮确定性复现） |
| 144 | class/编译器（NewObject 首实参 × 裸调用解析） | 高 | **resolved**（2026-10-08 修复 `b50abafd`：`name(list)` 糖在四处判定点加属性成员守卫（本类 ClassInfo / 导入初始化表），未命中属性的裸调用按位置实参求值，实参表不再静默丢弃；守卫转绿 + 跨模块 mixed-named 回归复验） | 类方法内类实例化调用的首实参为裸收者调用时整个实参表被丢弃（对象以默认值构造），与 SPEC §7.5.7 矛盾，阻塞下游 `this.` 规范清理 | 2026-10-08 | tests/class/test_class_barename_method_call_direct_arg.al |
| 145 | class/语义（for 循环变量 × 属性遮蔽） | 中 | **resolved**（2026-10-08 修复 `8d5d375e`：真局部（for-in 元素/局部/参数）在裸读取与复合赋值存储中压过同名属性，写读对称，循环后保留末次值；守卫转绿） | for 循环变量与类属性重名时写进局部槽、读到属性（写读不对称）；定案：局部遮蔽属性（SPEC §5.2.2 保留语义） | 2026-10-08 | tests/class/test_class_forvar_shadow_attr_read.al |
| 149 | class/编译器（多继承兄弟分支 × 裸调用） | 高 | **resolved**（2026-10-08 修复 `55f15757`：无模块绑定的未知名在方法内回落为隐式 this 动态派发（CallMethodImm/CallMethodKw，moduleTopLevelNames_ 守卫），兄弟分支方法可达；守卫转绿，模块函数优先级保持） | 多继承下裸方法调用不沿兄弟分支解析（NameError），显式 this. 正常——SPEC §7.5.7 等价性破坏 | 2026-10-08 | tests/class/test_class_mi_sibling_bare_call.al |
| 150 | class/编译器（成员读取 × 裸写劫持） | 高 | **resolved**（2026-10-08 修复 `0a8a781d`：成员读取内联的属性名串不再被存量局部判定劫持为 StoreLocal，裸写回落隐式 this 属性存储；守卫转绿） | 方法内出现同名成员读取后裸属性写静默失效（属性保持原值、局部读取也取不到），破坏 §7.5.7 属性隐式写入等价性 | 2026-10-08 | tests/class/test_class_bare_write_member_read_shadow.al |
| 151 | class/编译器（内置撞名 × 裸成员读取） | 高 | **resolved**（2026-10-08 修复 `d508a146`：裸成员读取/接收者解析属性优先（call/assign/裸读三实体路径跳过全局层）+ `builtin.<intrinsic>(...)` 逃逸通道；守卫扩展退路断言转绿，SPEC §7.5.8 同步） | 属性名与内置函数撞名时裸成员读取直接 NameError（属性不可达）；定案：属性优先 + builtin. 前缀作为调用内置的退路 | 2026-10-08 | tests/class/test_class_builtin_name_collision_read.al |
| 152 | 编译器健壮性（二元链编译期递归爆栈） | 高 | **resolved**（2026-10-09 修复 `09c74167`：AL_COMPILE_DEPTH 编译器表达式遍历限深——CallExprHandler 分发点 RAII 深度守卫，默认 1000 可 env 调整；eval/exec 编译失败转可捕获 RuntimeError；SPEC §24.7 同步；守卫转绿） | 左结合二元运算链（16000 项 `1+1+...`）编译期 SIGSEGV；eval 动态构造 20000 项链解释执行中崩溃 | 2026-10-09 | tests/fuzz/test_binop_chain_eval_crash.al（RED） |
| 153 | 解析器健壮性（空类名崩溃） | 高 | **resolved**（2026-10-09 修复 `5f27edba`：ParseClassDef 对 `class` 后空类名带位拒绝（expected class name after 'class'），不再解引用 nullptr；守卫转绿） | `class` 后缺类名直接接 `{` 时 SIGSEGV（rc=139），无任何诊断；对照 `function() {}` 为合法匿名函数 | 2026-10-09 | tests/fuzz/test_class_anon_name_parse_segv.al（RED） |
| 154 | 运行时（watchdog quiescent-pump × BlockingWorkQueue 等待盲区） | 高 | **resolved**（2026-10-09 修复 `f9f3c0c2`：CoroCompletionHub 池在飞完成探测定时器（500ms 自续期，最后任务排干后自然停止）令阻塞泵入口非静默；BlockingWorkQueue Submit/Worker 配对通知统一覆盖 fs/os/pty/time/http；http_hv 补 Initialize；watchdog 语义判别保持（通道死锁仍 abort）；SPEC §24.3.1 同步；守卫转绿） | 协程上下文 `os.system("sleep 60")`/`os.sleep(35)` 超 watchdog 超时 → 父 VM quiescent-pump abort（rc=134）；fs 异步读/os.popen 同形态，操作 <30s 全靠偶然性维系 | 2026-10-09 | tests/watchdog/test_watchdog_pool_wait_kill.al（RED，.env 钉 2s 超时） |
| 155 | 词法/编译器（基数前缀静默零值） | 中-高 | **resolved**（2026-10-09 修复 `bdee56de`：词法层显式拒绝——空基数前缀（0x/0X 后零位数字，RadixPrefixNoDigits）+ 数字-标识符粘连（123abc/0b1010/0o17/1e/1excel/0x1G/0xFF_，DigitIdentifierGlue，含指数失败尾）；合法形态全数不受影响；ut/lexer 同步；SPEC §2.1 同步；守卫转绿） | `x = 0x` 静默赋 0：零位基数前缀回落十进制 + 残字变裸名语句，rc=0 零诊断；`0x1F` 正常=31 说明仅零位形态漏收 | 2026-10-09 | tests/fuzz/test_radix_prefix_silent_zero.al（RED） |
| 156 | 编译器（AugAssign 非法目标静默吞） | 中-高 | **resolved**（2026-10-09 修复 `0ffac0b5`：CompileAugAssign 目标白名单（Name/Attribute/Subscript）链尾补 else 拒绝——invalid augmented-assignment target 带位置编译错误；副作用不再先行；SPEC §4.6.2 同步；守卫转绿） | `1 += 2`/`f() += 1`/`"s" += "t"` 编译运行双成功、计算结果静默丢弃；f 被调用但其返回值与增量一起消失 | 2026-10-09 | tests/fuzz/test_augassign_invalid_target_silent.al（RED） |
| 157 | 词法跨平台（CRLF 源拒收） | 中 | **resolved**（2026-10-09 修复 `2ea94961`：ReadLine 剥除行尾 \r（文件流与 eval 串流路径统一，CRLF 与 LF 行为一致）；孤立 \r 保持拒绝且消息转义形态 '\x0d' 可检索；SPEC §17.5 同步；守卫转正并更名） | CRLF 行尾源文件无法解析（`\r` 未剥除报 `unrecognized character ''`）；Windows 工具链/git autocrlf 检出形态一律拒收，命中面比 BOM（#10 同族）更广 | 2026-10-09 | tests/fuzz/test_crlf_source_eval_parse.al（GREEN） |
| 158 | 内置函数边界（int(str) 溢出环绕） | 低-中 | **resolved**（2026-10-09 修复 `050efd89`：int(str) 溢出统一 ValueError——std::stoll 直读替换 ParseInt64Literal 的 uint64 回退环绕路径（任何进制），strtol ERANGE 语义；源码字面量与类型化输入路径不变；SPEC §18.6 两处同步；守卫转绿） | `int("9223372036854775808")`（INT64_MAX+1）环绕为 INT64_MIN，更长数字串才 ValueError——越界输入一半静默环绕出相反符号脏值 | 2026-10-09 | tests/fuzz/test_int_str_int64_wrap.al（RED） |
| 159 | 内置函数边界（float(str) 下溢误拒） | 低-中 | **resolved**（2026-10-09 修复 `98a2d704`：float(str) 下溢（1e-400）→0.0、次正规数原值（strtod 重解析判 errno），上溢（1e309）保留 ValueError 与 §2.2 字面量幅度校验对齐；SPEC §18.6 同步；守卫转绿） | `float("1e-400")` 报 ValueError——IEEE 下溢（值可表示为 0.0）被当非法输入；跨语言数据交换中对方合法产出的极小值文本无法解析 | 2026-10-09 | tests/fuzz/test_float_str_underflow_reject.al（RED） |
| 160 | 解析/类语义（嵌套类静默丢弃） | 低 | **closed（invalid——误诊，2026-10-09 核查定案 `cb11fa3c`：SPEC §7.5.6 自 2026-05 即支持嵌套类（外层类词法作用域，方法/属性初始化位置实例化），hasattr(A,"B") false 为设计行为（嵌套类不是类属性）；原修复候选 (a) 会破坏既有契约与测试面；守卫改钉 §7.5.6 实际语义转绿） | `class A { class B {} }` 嵌套类定义既不报错也不生效（hasattr(A,"B") false），后续 `A.B` 引用 NameError 远离真实病因 | 2026-10-09 | tests/fuzz/test_nested_class_silent_drop.al（RED） |
| 161 | VM 内存管理（字符串驻留池 × 运行时数据混淆） | 高 | **resolved**（2026-10-09 修复 `052d82d2`：MakeDataString 移除 ≤256B Intern 分支全量 StoreUnique——运行时数据字符串不再进入永不过期驻留池；编译期常量/标识符/InternDeep 保持 Intern；守卫 +47MB→+32KB 转绿；SPEC §22.5 + baselines 勘误同步） | 唯一短运行时字符串（≤256B）经 MakeDataString→Intern 永久驻留为 GC 根：fstr/str/repr/readLine 等每次唯一产出一条不回收，300k 迭代 +47MB 且循环退出后 6 轮 GC 零释放；对照 concat/StoreUnique 与 str(int) 快路径全干净——f-string 是推荐字符串构建方式，长驻宿主按吞吐线性涨 RSS 无上限 | 2026-10-09 | tests/gc/test_gc_ex_payload_string_retention.al（RED，.env 钉阈值；RSS 双腿判据 16MB 分界，对照腿 6 轮实测稳定 +2.5MB） |
| 162 | VM I/O（stdout 协作写 × 反压尾部丢失 × 吞吐塌缩） | 高 | **resolved**（2026-10-09 修复 `df6cdf25`：形态1定案为内核级——macOS pty slave 上 O_NONBLOCK 写成功后立即 exit，tty outq 未转移尾部被内核丢弃（C 实验判别：阻塞写/翻回阻塞/tcdrain 均送达，非阻塞写+立即退出 5/5 丢失，延迟退出仍丢排除时序）；修复=VM::RestoreStdoutAtExit（~VM 与 EmergencyReleaseAll 双挂点：冲刷 parked 余量 + fd1 翻回阻塞）；形态2定性反转=内核粒度而非丢失唤醒（slave outq 上限 1024B，每 park/drain 周期恰推进一块，吞吐=1024×读端节奏）；守卫移入 tests/io 重定标（stall 3×4MB、throttle 2×768KB@25ms、地板 60KB/5s）45/45 断言双轮 PASS，单据附判别实验表） | 64×128KB 突发下 stall×3 尾部 END 11B 整条丢失（载荷逐字节完整、child exit 0）；throttle×2 吞吐塌缩 1.6KB/s 永不完成；下游 FreeAccess TUI 间歇帧损坏与解码崩溃同族 | 2026-10-09 | tests/io/test_stdout_backpressure_pty_reader.al（已转绿） |
| 163 | VM（方法调用分派 × 闭包 upvalue 绑定） | **致命** | **resolved**（2026-10-10 修复 `bebcba6a`：新增 FindMethodClosureWithUpvalues——五条分派路径（CallMethod/Imm/LoadLocalImm/Explicit + 生成器方法）按接收者类布局 O(1) 解析实例 flatAttrs 中的每实例方法闭包并绑定 frame_->upvalues（retainedCallable 锚定）；PushFrame 补 upvalues 复位（帧槽复用不再泄漏陈旧数组）；Load/StoreUpvalue 空数组守卫改可捕获 RuntimeError；连带编译器修复——类方法体编译缺 CompileFunction 的 externDeclaredNames/tryDepth/enclosingTries 三边界，方法内 extern x 泄漏至外层函数致后续读取误编译为模块 LoadGlobal（NameError）） | 函数内定义类 + 方法引用外层函数局部（SPEC §6.7.1「自动 upvalue」），首次方法调用即 SIGSEGV（fault addr 0x0，rc=139，无诊断）；13 行单文件确定性复现，读侧 LoadUpvalue/写侧（extern）StoreUpvalue 双崩；`al -c` 证实方法首指令 LoadUpvalue 0 (x)——编译期生成、运行期无消费路径 | 2026-10-09 | tests/class/test_class_funclocal_method_freevar_call.al（已转绿；生成器方法自由变量复现同步验证） |
| 164 | VM 内存安全（attrs 桶存储 × 开放 upvalue 悬垂） | **致命** | **resolved**（2026-10-10 修复 `84ae3685`：FindLoadedName 增加 fromFrameVars 出参——帧 vars 源保持开放 upvalue 存活别名 + 弹帧闭合不变；非帧源（模块/对象 attrs 桶槽位、names 表项）一律改走 FindOrCreateCellUpvalue 捕获即快照（isClosed cell，不进 openUpvalues_ 链，allUpvalues_ 照常被 GC 追踪），同帧执行期创建的兄弟闭包经 Frame::captureCells（帧级去重索引）共享 cell——get/set 互通成立；PushFrame 复位 captureCells；语义定案=非帧源捕获为实例化时快照（值语义），帧源别名-冻结语义不变；ASan 双向 UAF 消除） | 函数内定义类 + 类属性闭包捕获外层局部 + 定义函数返回后实例化 + 名字恰为模块动态属性 → 捕获落 attrs 槽位；attrs 再增长触发 Rehash 后 release 读 `<invalid>` 静默脏值、写腐蚀已释放内存；四条件组合下游 FreeAccess（模块化+动态属性+高频属性写）全命中 | 2026-10-09 | tests/gc/test_gc_upvalue_module_attrs_dangle.al（已转绿，release+ASan 双构建）+ fixture tests/gc/upvalue_attrmod.al |
| 165 | 协程运行时（M:N assist 泵 × 原生栈耗尽 × abort 取证盲区） | **致命** | **resolved**（2026-10-10 修复 `e193a186`：RunCoroUntilDone 免计入口（DONE 早退/自等环检/PoolThreadWaitDone）后深度记账，超限（默认 64，AL_CO_WAIT_CHAIN_DEPTH 可调，与 AL_RECURSION_LIMIT 同款解析器）在压帧前抛可捕获 RuntimeError；停车链守卫保持互补；取证加固=lang/common/crash_stack.h 每线程 256KB 备用信号栈（main/M:N worker/池线程各自注册）+ SIGSEGV/SIGBUS/SIGABRT 全部 SA_ONSTACK；A/B 实证：强制真溢出基线 stderr 0 字节 → 修复后 193 行取证 + dump + 64 帧回溯） | 链式协程 wait（递归 spawn+wait 每节点）深度 ~91（默认 8MB 栈）即概率性静默 SIGBUS/SIGILL，stderr 全空无 crash dump；5000 层 9 采样 8 崩 1 干净错；单 worker/非 M:N 阈值 ~2000 同样死（.ips 明示 excessive recursion）；用户可达形态：递归并行遍历/分治 | 2026-10-09 | tests/coroutine/test_co_wait_chain_native_stack.al（已转绿，三模式 154×3 全绿） |
| 166 | 解析器（调用实参列表 × 行尾静默终止） | 高 | **resolved**（2026-10-10 修复 `eda11e7f`：ParseCallArgs 两处静默出口改响亮编译错误——实参循环内既非 ,/) 又无关键字续行、以及 `(` 后首 token 不可作实参起始的兜底，均报 `unterminated call, expected ')'`（对齐列表字面量 invalid list ending 行为）；合法形态显式验证保持：,行尾续行/注释续行/`(`后换行/关键字无逗号续行/ParseExpr 跨行二元续接/括号新行守卫；守卫假绿放大器实证=path 测试两文件的漏括号笔误被旧解析器静默吞断言多年） | `print("A"`（无注释纯漏括号）静默丢弃零诊断；`x = abs(-5` 把 abs intrinsic 赋给 x；`assert(... // c, "msg")` 断言蒸发；rc=0 全程无警告 | 2026-10-09 | tests/parser/test_unterminated_call_silent_drop.al + .expected（已转绿）；连带修正 tests/path/test_path_parse_format.al、test_path_resolve_relative.al 漏括号（断言恢复生效） |
| 167 | 协程运行时（mutex 死主交接 FIFO 序抖动） | 高 | **open**（既有调度竞态——三方同窗二分证实基线同样复现（字节码一致、零 upvalue 指令排除修复波引入）；复现概率环境相关 ~0-37%，COROTRACE 显示交接时间序表面 FIFO、越序在内容层显形；2026-10-12 COROTRACE 已补 tid 列（trans/force/sync-root 行含 tid= 哈希线程标签），越序消费点归因工具就绪，定位修复待续） | mutex 死主释放 FIFO 交接在并行运行时下概率性越序（[1,2,4,3] 类形态，SPEC 13.13.1 承诺失守）；守卫抖红干扰门禁 | 2026-10-10 | tests/coroutine/test_co_mutex_dead_owner_fifo_breadth.al（常驻看护，概率性复现） |
| 168 | gc 取证工具（AL_SLAB_TRAP mprotect 陷阱 × 线程 cache） | 高 | **resolved**（2026-10-10 修复 `4229ba83`：根因=保护判据不健全——freedCount 为累计计数被合法再分配循环与过早释放写者双向虚增，页仍有活跃槽位即被 mprotect，陷阱页节点经共享 freelist/refill 拼入线程 cache 后 pop 分发只读内存；修复=保护前存在性核验（全部槽位须在共享 freelist 或 quarantine，位图标记）+ 共享 freelist 剥离 + trap 模式禁用 cache 分发（Refill 不再 splice，线程 cache 恒空）+ trap 模式 Free 站点恒跑 VerifyPtr；trap 关闭路径仅增静态布尔分支（gc_pause 103/class_instantiate 494 基线带内）） | FA pty soak TRAP=1 boot 即 SIGBUS（cache-pop 弹出陷阱页节点，无辜 GcNew 写只读页）；trap-churn 带 .env 基线 8/8 秒崩；工具不可用阻断 #141 TRAP soak 闭环路径 | 2026-10-10 | tests/gc/test_gc_slab_trap_churn.al（.env 驱动已转绿 6/6）+ agent/fa_refill_av/fa_pty_soak.al TRAP=1 15/15 验收 |
| 169 | VM 内建（setRawMode 漏清 IEXTEN） | 中 | **resolved**（2026-10-10 修复 `3e0b6ba5`：EnableRaw c_lflag 掩码补 IEXTEN（对齐 cfmakeraw；VREPRINT/VWERASE 随 ICANON 已失效、ISIG 组已清）——^V(VLNEXT)/^O(VDISCARD) 不再被 line discipline 吞掉；Windows 无 VLNEXT 机制不涉及；pty 守卫真 tty 子进程断言 \x16+Z 逐字节交付，基线 RED 复核一致） | POSIX 上所有 raw 模式 TUI 收不到 Ctrl+V（粘贴失效且应用层无法自救），^O 附带触发输出丢弃切换；字节在内核层消失，任何读法都拿不到 | 2026-10-10 | tests/pty/test_pty_rawmode_iexten_vlnext.al（已转绿，POSIX-only） |
| 170 | 可移植性（Windows 构建断裂） | 高 | **resolved**（2026-10-10 修复 `1ff8d2f`：RestoreStdoutAtExit 平台分流 + crash_stack.h/crash_dump.cc Windows 空桩补齐；win-host MSVC build RC=0 + macOS 全量 1130/1114/247 绿；蓝军审计 W1 步骤发现，红蓝兼任修复） | 波次三处 POSIX 专属代码（stdout 退出冲刷 fcntl/write、RegisterSignalAltStack 调用点、CrashDumpMemory 引用）未按 #74 先例做 _WIN32 分流/空桩——master 在 Windows 三连断（C2065/C3861/C2039/LNK2019） | 2026-10-10 | win-host build.ps1 RC=0 即守卫；issue_170_windows_build_posix_forensics_20261010.md |
| 172 | VM/GC 内存安全（Windows × 取证工具） | 高 | **open**（Windows 面待实机复核：W2 门禁直跑捕获，复现命令已中立化；金丝雀按设计工作——真实槽位覆写实证，与 #141 野写追猎同族候选，需甄别 trap 机制自身） | TRAP=1 churn 下 [SLABCANARY] slot 0000023CD77DFFF0 qword 2 被覆写（+24=5afec0debaadf0d2）后 AV 0xC0000005；#168 macOS 面验收不受影响，Windows trap 面不可用 | 2026-10-10 | tests/gc/test_gc_slab_trap_churn.al（TRAP=1，Windows） |
| 173 | tests 可移植性（win-host 门禁测试面） | 低-中 | **open**（2026-10-12 (a)(b) 修复落树：watchdog 子进程平台分支（Windows `ping -n`）+ 反压守卫恢复 Windows SKIP 门，macOS 双轮绿；(c) stress 复跑 7/7 绿；Windows 面待实机复核） | (a) `'sleep' is not recognized` → os.system rc=1 断言失败；(b) ConPTY outq 语义与 macOS pty 不同；(c) stress 轮 FAIL 一次、直跑 PASS | 2026-10-10 | tests/watchdog/test_watchdog_pool_wait_kill.al、tests/io/test_stdout_backpressure_pty_reader.al、tests/coroutine/test_co_state_pins.al |
| 176 | fs/内存安全（Windows 专属崩溃） | 中高 | **open**（Windows 面待实机复核：W2 全量门禁发现，复现命令已中立化；mem_suite 单例 + 同名 UT 双 FAIL_CRASH，待 Windows 专项调试会话） | mem_suite [fs_finalize] churn 1980 采样后 fail-fast（0xC0000409），同名 C++ UT 同判——fs 终化路径（#63/#127 域）Windows 面首次暴露；macOS/Linux 全绿 | 2026-10-10 | tests/gc/mem_suite（fs_finalize 用例）+ tests/ut fs_finalize |
| 177 | VM 运行时（事件循环输入后空转） | 高 | **open**（2026-10-12 复测：当前 HEAD A/B 双臂 user 0.23s/0.34s / 38s real，空转未复现——建档以来的调度/事件环改动或已消除该显形；`AL_EV_DBG=1` kqueue 逐事件取证探针落地（filter/data/flags），复测期间仅一次性 timer ~33/s 正常节奏；`q` 5s 退出判据在下游当前构建双臂均失效（断言过时），待下游以当前构建复核） | 鼠标输入事件后 RunEventLoop 近零超时高频空转烧满一核（建档时 4/4 确定性）；伴随输入处理延迟 | 2026-10-10 | reviews/issues/issue_177_repro_mouse_spin.al（env-var 化：AL_BIN/AL_APP；取证 AL_EV_DBG=1） |
| 178 | Windows 平台（套件 4 项预存在失败） | 中 | **open**（4 项中 3 项树内处置已落：pty.readBytes Windows 臂补齐（长度感知 + DA1 + 协程分派）、watchdog 子进程平台化、反压守卫 Windows SKIP 门；余 mem_suite fs_finalize 0xC0000409 与 slab trap VirtualProtect 两项待实机定位；全部待 Windows 实机复核） | Windows 全量套件固定 4 项红噪声，遮蔽回归判别 | 2026-10-12 | 复现命令内嵌 issue_178 单（已中立化） |
| 179 | 原生模块（pty 恢复错误路径泄漏） | 低-中 | **resolved**（2026-10-13 红军修复：单内三站点 + 同族扫查新增三站点（os.system、fs.writeFile partial-write、fs.copyFile I/O-error 变体）统一按 `e77e2731` 正面范式收口（消息拷入 std::string → free → throw）；守卫 `tests/ut/resume_free`（ASan freed-chunk poison 判定，红/绿双验）；**2026-10-13 蓝军验收通过**：守卫复跑绿 + 聚焦回归 210/210/210/154 精确复现 + 独立全量扫查无残余豁口；Windows 臂待实机轮复核） | 协程上下文 pty/os/fs 异步读失败每次泄漏 ctx + errorMsg strdup（throw 豁口，`#63` 纪律残余）；触发面窄，非功能缺陷 | 2026-10-13 | tests/ut/resume_free/（确定性故障注入守卫）；单据 issue_179 + tofix_issue_179_resolved.md |
| 182 | VM 事件循环 × 协程 I/O 唤醒（忙碌主循环 stdin 丢失唤醒/fd 饥饿） | 高 | **resolved**（2026-10-13 三笔修复：`04ff3415` 补 POSIX PollStdinOnce（poll+FIONREAD 门控）、`caf5eb06` 非 WAITING 忙碌路径补时间门控 fd 交付守卫、`af6d4322` 守卫收敛 POSIX-only（Windows console spurious 唤醒回归，见 #183）；守卫 `tests/pty/test_pty_stdin_readraw_busy_wake.al` 红 5/5 → 绿 8/8；全量 1143+1121+247 三轮全绿；Windows 全量回基线失败集无新增） | channelSelect park 为 SUSPENDED+轮询 timer，anyWaiting 只数 WAITING → 忙重扫绕过全部 fd 交付路径；且 PollStdinOnce POSIX 臂为空壳 | 2026-10-13 | tests/pty/test_pty_stdin_readraw_busy_wake.al；单据 issue_182 |
| 183 | VM 事件循环 × Windows 控制台输入（忙碌路径 console stdin 交付协议缺失，#182 平台变体） | 中-高 | **open**（Windows CONIN$ 非键记录（焦点/指针）使忙碌路径直查 spurious 唤醒——历史收敛原因；当前 Windows 维持完全停滞路径交付，饥饿未修） | 需 record-vs-keystroke 消费协议或幂等唤醒（ConPTY records 抖动为主要风险） | 2026-10-13 | 复现：powershell tests\run.ps1 -only pty（启用 Windows 臂守卫后 liveness/popen_console_mode 回归）；单据 issue_183 |
| 171 | VM（InstCallMethodImm 丢弃返回值路径状态损坏） | 高 | **open**（ATUI 下游会话发现；独立最小复现三次尝试未成——触发依赖宿主协程组合与时序，按规则以本 ticket 移交；后期可演变为 SLABDBL double free） | 特定方法体形态下兄弟协程事件处理停摆（后期 SLABDBL double free SIGSEGV）；触发依赖宿主协程组合与时序 | 2026-10-10 | 复现形态内嵌 issue_171_instcallmethodimm_discard_ret_corruption_20261010.md（下游移交单） |
| 180 | 编译器（闭包晚赋值父局部捕获） | 中 | **resolved**（2026-10-13 蓝军验收通过：三守卫 ×3 模式 9/9 + 七项边界探针全过 + 门禁 1141/1119/247 全绿；红方修复 `3b5f6131` 前向局部预扫描 + `ea87af3d` Code 先构造修正——小单元 NameError 与大单元 void 上值同根） | 闭包读取"闭包创建之后才赋值"的父函数局部：小编译单元 NameError、大编译单元读到 void 全局——SPEC §6.7 读取自动解析违背，行为随编译上下文漂移 | 2026-10-12 | tests/functions/test_closure_late_upvalue_read_live_binding.al、test_closure_upvalue_late_parent_local_binding.al、test_closure_many_functions_compile_order.al |
| 181 | 编译器（PushForwardLocalNames 编译期 SIGSEGV） | 高 | **resolved**（2026-10-13 蓝军验收通过：真实下游复现 ut_menubar.al 17 函数 86/86 全绿 rc=0（修复前编译期 SIGSEGV 139）+ 编译序守卫 ×3 模式绿；单据合并于 tofix_issue_181_resolved.md（协议偏差：无独立 issue 文件）；红方修复 `ea87af3d`——CompileFunction/CompileClass 先 emplace Code 再推作用域栈，PushForwardLocalNames 的 CurrentCode() 过滤器此前读到保留未构造元素） | 脚本尾部函数内闭包实参触发编译期越界写（fault 0x18），任意达到触发规模的脚本编译即崩，下游整套 UT 门被挡 | 2026-10-13 | tests/functions/test_closure_many_functions_compile_order.al + 下游 ut_menubar.al（86 断言） |

## 阶段 8 蓝军审计与验收（2026-10-10）

> 背景：阶段 8 及以后全部单据此前未经蓝军真实验收（部分"验收"措辞系红方自记）。本轮按用户指令对 #124–#169 全量补审 + 前期批次抽查，并补齐流程欠账（台账缺行、状态对齐、tofix 档案补建、stage8_report.md）。
> 执行环境：macOS arm64 本机（HEAD `ce7def03` → `1ff8d2f`）+ win-host 实机（Win11/MSVC，`ssh <windows-host>`，<checkout>）。

### 审计通过（蓝军验收通过 2026-10-10）

- **协程波次（守卫 ×3 模式全绿）**：#124（27/27）、#125、#126、#127、#128、#129（9/9）、#130、#148（macOS 面 39/39，W3 待 win-host）、#165。
- **class/GC 波次**：#144、#145、#149、#150、#151、#163、#164（守卫 + 探针：嵌套下标/属性/白名单边界、双实例闭包隔离、Rehash 压力）。
- **语法/内置**：#152、#153、#155（六非法形态全拒 + 合法形态不误伤，SPEC §2.1 核实 0b/0o/1_000 本属非法）、#156、#157（CRLF 文件路径 + 孤立 \r）、#158（INT64±1 边界/16 进制）、#159（下溢 0/次正规保真/上溢 ValueError）、#166（合法续行不误伤 + path 假绿修复生效）。
- **GC/分配器**：#131、#135（refill-churn）、#143（mem_suite 门禁 PASS）、#161（.env 钉阈值守卫）、#168（TRAP=1 trap-churn 6/6 + FA soak 红方证据审读）。
- **I/O·watchdog·pty**：#140（macOS）、#142（幂等化代码审读 + 套件停机路径）、#147、#154（.env 钉 2s 超时）、#162（反压守卫 69s 双腿）、#169（真 tty ^V 守卫 + vm.cc:1226 IEXTEN 掩码核验）。
- **专项**：#132（module 守卫）、#136（safepoint_pool UT + http gc-churn + 全量套件）、#139（watchdog 守卫在场 + 死锁本体净化环境不复现定性维持）。
- **#165 机制澄清（探针）**：深度记账对象为每线程真嵌套泵深度（栈消耗真实来源），非链深度——并行模式链深 150 完成而 D5000 触发可捕获 RuntimeError、单 worker 63/65 边界精确、`AL_CO_WAIT_CHAIN_DEPTH` 双模式有效。行为与修复记录一致。
- **新立 #170**（高）：波次三处 POSIX 专属代码致 MSVC 构建断裂（#162 修复的 RestoreStdoutAtExit fcntl/write、#165 的 RegisterSignalAltStack 调用点、slab 取证的 CrashDumpMemory 引用），`1ff8d2f` 修复，win-host 构建过 + macOS 套件绿。

### 维持 open / 改判（用户裁定：平台受限单实机复核后才验收）

- **实机复核结果（2026-10-10 win-host 会话）**：#133（W5：W2 全量三轮 pty_da1 UT + conpty UT + pty 类目全绿）→ **resolved**；#138（W4：attrib +h 对照探针 PASS）→ **resolved**；#148（W3：单 worker 轮 W2 三轮全绿）→ **resolved**；#140（W7：Windows 轮 PASS）→ 验收闭环。#134（W6：driver_repaint.al 单轮 0/46 不复现——与"负载/时序相关"定性一致，不能确证也不能否证，定论待下游 FA harness 会话）→ **open 维持**。#137（TSan 需 Linux x86_64，本会话无 Linux）→ **open 维持**。
- **open 维持**：#134（如上）、#137（如上）、#141（FA 野写追猎，金丝雀指纹已捕获）、#146（trim 能力缺口）、#167（mutex FIFO 既有竞态，常驻看护）。

### win-host W2 全量门禁新发现（2026-10-10，三项立单）

- W2 全量三轮（main 1130 / single 1114 / stress 247，`-fresh`）EXITCODE=1，失败集：
  `fs_finalize`（mem_suite 单例 + UT，FAIL_CRASH 0xC0000409）、`test_gc_slab_trap_churn`
  （TRAP=1 AV）、`test_stdout_backpressure_pty_reader`、`test_watchdog_pool_wait_kill`
  （POSIX `sleep`）、`test_co_state_pins`（stress 偶发）。六项全部为 Windows 面首次
  运行（历史 Windows 轮均为聚焦类别，无 mem_suite/gc/此类 pty/io 守卫）。
- **#176**（中高）：fs_finalize Windows churn fail-fast——fs 终化路径 Windows 面首次暴露。
- **#172**（高）：TRAP=1 金丝雀捕获真实槽位覆写（+24=...f0d2）后 AV——取证工具按设计
  工作，与 #141 野写追猎同族候选；#168 macOS 验收不受影响。
- **#173**（低-中）：测试可移植性三处（sleep 命令/反压守卫未定标/stress flake）——
  测试体缺陷，非解释器缺陷。

### 门禁（2026-10-10，HEAD `1ff8d2f`）

- macOS 全量：主轮 **1130/1130** + 单 worker **1114/1114** + stress **247/247** 全绿（含 ut 全部、SPEC、mem_suite 29/29、cache 套件；`ut/http_serve` 链接缺 `build/lib` 系审计会话并发构建伪影，恢复后复验 PASS）。
- benchmark `--al-only --c-only`：class_instantiate 491（基线 489）、method_dispatch 22（20）、closure_capture 212（215）、gc_pause 103（101）、char_at 1217（1247）、conv_int_str 107——均在 2026-10-10 基线带内，无回归（perf 提交 `6237d280` 复核通过）。
- win-host：build.ps1 对 `ce7def03` 三连断、`1ff8d2f` 后 RC=0；W2 全量三轮（1130/1114/247）六项失败全部为 Windows 面首次运行——立单 #171（fs_finalize fail-fast）/#172（trap 金丝雀捕获真实覆写+AV）/#173（测试可移植性三处）；W3–W7 专项通过（#133/#138/#148 → resolved，#140 闭环，#134 单轮不复现维持 open）。
- 前期抽查（×3 模式）：#90 TLS 三态、#91 主协程 mutex、#107 park-registry、#114 yieldpark wedge、#118 co-kwargs 四守卫（.expected 负向形态，套件内判定绿）、#122 if-return-try——全部通过。
