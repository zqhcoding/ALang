# 主流偏离审计与演进落地跟踪（2026-12-10）

本文档是 2026-12-10 会话的跟踪入口：审计结果概要、设计决定、工作进展与结果汇总。
逐单细节放各问题单的 `tofix_issue_N.md`。本文档随工作推进追加进展记录。

## 1. 任务范围

- 全量落地下游演进单：#454 类属性访问器、#455 循环闭包捕获语义、#457 可追踪容器、#458 模块热重载（#456 已由需求方定夺关闭，rejected）。
- 实现块作用域（块内新建的名字在块结束时失效；赋值目标在外层作用域已存在时更新那个绑定；for-in 元素每次迭代新建绑定，循环结束后失效），#455 的问题随之解决。
- 审计中发现的一批直接修正：静默产生错误结果的行为（与本项目 D1 引导性错误原则相悖的项）。
- 审计文档化与登记：306 项偏离清单定稿入库，其余修正项分组登记（从 459 起号）。
- SPEC 文档矛盾修正（§23.6/§8.3.4/SPEC_en/§24.5/§14.5 五处）。

## 2. 审计结果概要（六路勘察，2026-12-10）

参照系：Python 3 / JS-TS / Java / C# / Go / Kotlin / Swift / Rust。合计约 306 项：
A 类真离群（与全部 8 门均不同）66 项；B 类阵营之争（跟随某一主流营）153 项，默认维持；C 类 SPEC 和 design 文档已有明确规定的刻意设计 87 项。

影响较大的 A 类主题分组（主要的修复候选，已全部登记，或在本次会话中直接修正）：

1. 静默错误行为族：链式比较静默错值（§4.4.7）、跨类型/void 排序静默 false（§4.2）、混合真值模型分裂（§4.5.3）、`const x : T` 死绑定（§3.5）、const/static/inline 静默忽略（§3.5/§23.2）、`x = >:input` 静默丢赋值（§4.8.2）、`>:` 无视类型注解（§4.8.2）、命名初始化器静默忽略未知属性名（§7.2.2）、内置函数压过同名类方法（§7.5.7）、min/max 空表 IndexError（§9.7.13）、replace 空串返回原串（§10.6.6）、dict 重复常量键编译错误（§11.1）、finally-return 协程边缘未定义（§14.11）。
2. 词法/字面量族：无数字下划线分隔符、`5.`/`.5` 拒绝、uint64 内字面量静默环绕、无整数除法运算符、注解零提升（连字面量也拒）、值后注解、语句末尾分号禁止、true/false 可遮蔽、void 注解兼通配、解构左少右多忽略、仅声明使用前赋值运行期才查。
3. 运算符族：`~` 双职能（按位非+列表反转）、对象 `==` 恒指针同一性且无结构相等通道、typeRank 混合排序、unique 跨类型独立、变异方法返回自身、list+标量不对称。
4. 类/OOP 族：方法内裸名内置压方法、DFS MRO 非 C3、`_` 硬隔离仅限 this 接收者、用户类禁继承 Exception、兄弟嵌套类禁前向引用、首参名 this 注入协议、下标越界自动扩容填 0 上限 1M、无构造方法模型。
5. 容器/模块 API 族：容器禁作键/成员、d.join/d.slice/同构 map、import 路径+点符号形态、index 返 -1 与 remove 抛错混搭、re.sub 参数序颠倒、http.get 无 headers。
6. 并发/内存安全族：无同步数据竞争可破坏引用计数致崩溃（§14.5）、yield 一键双义、未观察故障退出码 1 延迟补报、mutex 释放不对称（异常释放/正常保持）、co 裸 spawn 无结构化默认、取消先于派发 catch 不可达。
7. 内建/stdlib 族：input() 自动类型推断、readLine 保留换行、range 立即物化、graph/ops 关键字 + ops.* snake_case 违反自家强制、三引号是注释、time 模块命名策略混用、math.isinf/isnan/isfinite 与 os.isatty snake_case、正典 push 与主导用法 append 倒挂、fstr 第三构造途径、sys.coroId/tid 未载 SPEC、rfind/rstrip 例外。
8. 文档矛盾：§23.6 参数注解陈旧文本（行为已修复）、§8.3.4 `if 42` 陈旧措辞、概述与 §4.11.7 双轨块语法自相矛盾、SPEC_en unique() 漂移、§24.5 DEBUG/INFO 行归类、§14.5 误用 await、design 文档 stderr 残留。

缺失项清单（主流有而 ALang 缺）：块作用域（本会话落地）、switch/match、in 成员运算符、`?.`/`??`、`**`、*args/kwargs、推导式、元组、结构相等协议、运算符重载（明文不做）、泛型、f-string 格式说明符、raw string、标签 break/continue、random 完整族、日期解析、base64/hash/uuid/csv/压缩/sqlite/测试框架/websocket。

## 3. 设计决定

| 问题单 | 决定 |
|---|---|
| #454 | `property name [= init] { get {...} set(v) {...} }`；隐式背衬槽（property 名即声明属性，占一个实例槽位）；只有访问器体内的同名读写在编译期直接访问背衬槽（避免递归）；类内其他方法和类外代码都经过访问器；`__get_X`/`__set_X` 是保留的方法名前缀，用户声明即编译错误；优先级：声明方法 > 访问器 > 可调用属性值；默认值直写背衬槽，构造参数经过 setter；weak 与访问器互斥，编译期拒绝。**已实现，见 tofix_issue_454.md** |
| #455 | for-in 元素每次迭代新建绑定，循环结束后失效；while 计数变量保持共享；extern 元素名仍对应外层绑定；实现方式是每次迭代结束时关闭被捕获槽位的 open upvalue（复用 Upvalue::CloseNow），不增加新的值类型 |
| 块作用域 | 赋值目标在外层作用域已存在时更新那个绑定（不隐式遮蔽），新名字的绑定建在最内层的块里、块结束时失效；函数边界仍由 extern 把关（§6.7 不变）；const 保留"必须新建绑定"的语义，因此在块内形成遮蔽；槽位不复用（符号累积，帧变大可以接受）；含捕获的循环每次迭代结束时关闭被捕获的槽位 |
| #457 | 容器自带观察器（数据结构级懒分配的 ContainerObservers 载荷 + GcHeader sweepGrace 的一个标志位作为是否被追踪的判位），容器方法 `observeWrite(fn)`/`observeRead(fn)`；写入入口覆盖下标写、点号写、各方法分发点、模块 API 的 ListAppend/DictPut/SetAdd；读取入口覆盖下标读、点号读、get/contains/has/first/last/index/count、for-in 和取快照的方法；子容器获得父容器的观察器；观察器闭包入 ForEachGcChild 和 SweepLiveScanChildren，容器析构时释放；录制器遇被追踪的接收者时中止录制，容器开始被追踪时驱逐已编译的 trace；未启用观察的容器只多一次标志位判断 |
| #458 | 语言级 `reload(name)` 内建（能力门控同 eval/exec）+ `al --watch`（进程级重跑，与进程内热重载区分）；codes_ 只增不减，重载把新代码追加在末尾（在途帧和旧闭包继续跑旧代码，通过命名空间的新调用走新代码；旧代码不回收，由 `reviews/issues/issue_475_reload_old_code_not_reclaimed_20261212.md` 跟踪）；流程 = 入口校验（已加载、非入口、有源路径、模块体不在执行中）→ 与导入路径共用的单文件编译（失败时不改动任何状态）→ 安装前执行一次类结构检查（attr 名字与顺序/方法集双向比较/访问器集/weak 集/继承链，变化即引导重启）→ append 安装并重定向（moduleRegistry_/moduleSourcePathToIndex_/moduleCache_ 换键/命名空间 classCodeIndex）→ reloadPreserveState 重跑体（SyncModuleAttr 对已有名字不覆盖，可调用值重新绑定）；体失败恢复快照并把注册表、路径映射、缓存改回旧版，模块不记入失败集合；只重载指定的模块，导入方不重新执行；入口模块/原生模块/预编译模块/带初始化参数的导入排除；代码对象不移动，JIT 追踪记录无需清空；重载不写 .alc |
| 直接修正的一批行为 | min/max 空表抛 ValueError；replace 空串逐字符插入；input() 恒返回 str；readLine 去掉行尾换行；const/static/inline 从静默忽略改为给出引导的编译错误；`x = >:input` 编译拒绝；重复 kwarg 的诊断去掉 warning: 前缀；移除缩进块路径（与概述和八家花括号模型一致） |

## 4. 执行顺序（下游单优先）

1. 跟踪文档 + 基线构建 ✓
2. #454 类属性访问器 ✓（已提交）
3. 块作用域 + for-in 元素每次迭代新建绑定（解决 #455）
4. #457 可追踪容器
5. #458 模块热重载
6. 直接修正的一批行为（静默错误行为 + 引导错误 + 缩进路径移除）
7. SPEC 文档矛盾修正
8. 审计定稿 + 登记（459 起）+ summary.md 补行
9. 最终验证：全量套件 + 基准对比 + baselines.md + 汇总报告

## 5. 进展日志

- 2026-12-10：基线构建绿。跟踪文档建立。
- 2026-12-10：#454 已全部实现（解析器、编译器、VM、融合检查、JIT、缓存、LSP、SPEC 和十个验收测试）。聚焦回归 `--only class --with-suites` 115/115×3 轮、`--only functions,operators,jit` 174/174×3 轮全部通过。提交 `feat(class)`。
- 2026-12-10：过程注记——并行会话在同一工作树活动（stash 过全部脏工作 21:35、删除过本文档、提交过 isinstance 修复）；本会话成果已及时提交防丢失；两会话文件集不相交（本会话未触 intrinsics.cc）。
- 2026-12-10：块作用域和 for-in 元素每次迭代新建绑定已实现（commit `feat(lang): block-level scoping`，约 20 个分类的测试迁移和标准库迁移，两个新指令，SPEC 3.4/5.2.2 重写）；记录见 tofix_issue_455.md。
- 2026-12-10：静默错误行为的一批修正已实现（commit `fix(builtin)`：min/max ValueError、replace 空串插入、input() 恒返回 str、readLine 去掉行尾换行；commit `fix(lang)`：static/inline/`x = >:input` 引导错误 + kwarg 前缀 + 缩进路径移除）。
- 2026-12-10：SPEC 文档矛盾修正（§23.6 参数注解陈旧文本、§8.3.4 `if 42` 措辞、§24.5 模块常量行、§14.5 await 误用、SPEC_en unique() 漂移）。
- 2026-12-10：#457 可追踪容器已实现（commit `feat(vm): trackable containers`）：观察器、写入口和读路径、GC 边、JIT 遇被追踪容器时中止录制并驱逐 trace、子容器的观察器；记录见 tofix_issue_457.md；聚焦回归 list/dict/set/jit 129/129×3 轮。
- 2026-12-10：#458 模块热重载已实现（commit `feat(vm): module hot reload`）：reload 内建（与 eval 同一个能力门）、类结构检查、状态保留、失败回滚、代码只追加不回收；记录见 tofix_issue_458.md。
- 2026-12-10：SPEC 迁移提交（`test(spec)` 系列）：435/438 SPEC 测试通过（3 个 pty/http 环境性失败为既有问题）；io/pty/basic 迁移提交。
- 2026-12-11：作用域规则定稿并修复下游崩溃根因。控制流语句体（if/else/while/for/try 体）不再引入作用域：体内赋值直接绑定到所属函数/模块作用域，条件初始化免预声明；裸 `{}` 块保留块级作用域；for-in 元素保持逐轮新绑定（函数级循环后读取是编译错误、模块级持久、import 命名空间恢复）。新增编译期未初始化拦截：分支/循环/try 体内首次创建、且并非所有执行路径都赋值的名字，读取处编译错误（恒执行分支如 if true 不标记；语句流内先赋值后读取安全；catch 变量与元素绑定视为无条件赋值豁免）。此前三个"环境性失败"实为支撑脚本未迁移（delay_server 的 seg、pty native 的 argv/p），已在定稿语义下重新验证全部通过；SPEC 438/438、control_flow/coroutine/functions 聚焦回归全绿。
- 2026-12-11：全量验证收官：fresh 全量 1606/1613，7 个失败全部完成——3 个 for-in 遮蔽恢复契约测试 + 1 个 readline .expected 陈旧（commit restore module-level shadowed bindings）；ut/gc_cycle_embed 内嵌 def 缩进源迁移到花括号（indent 路径移除的漏网）；mem_suite 监视器两处块作用域迁移（29/29）；pty close_inflight 单 Worker 失败引出块作用域四处契约缺口并修复（commit close block-scoping gaps）：方法接收者/裸调用死名门控、重建绑定复活、内建遮蔽 force-new+pop 恢复、模块级 for-in 元素持久规则定案（仅 import 命名空间恢复）。基准抽查（--al-only）：loop/for_array_sum 146ms、oop/class_instantiate 342ms、micro/len_call 82ms，无回归信号。
- 2026-12-10：遗留——--watch 工具链、完整级联重载、#457 模块 API 写观察、#457 其余读路径扩展、#458 参数化导入排除——已在 tofix 记录中注明为后续边界。
