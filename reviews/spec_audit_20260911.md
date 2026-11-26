# SPEC 一致性专项审计报告（2026-09-11）

## 元信息

- **审计对象**：`A_LANG_SPECIFICATION.md`（全 28 章）与实现/测试的一致性
- **审计基线**：`78cdcb41`（审计期间上游合入多批修复，本报告所有行号与复现均以该基线重新校准；SPEC 行号标注 `@78cdcb41`，后续提交会使行号漂移，**以 § 章节号 + 原文引用为准**）
- **方法**：按章节并行通读全文 → 与实现源码（`lang/c/`、`modules/`）交叉核对 → 对可疑行为用 `output/bin/al` 实测复现 → 与既有 issue 台账（#0–#24）去重
- **裁决**：所有者指示——除 #16（所有者自行处理）外，全部发现**仅立 issue 单、暂不修复**（新单 #28–#50，见文末索引）

## 审计期间上游已解决的项（不立新单）

审计进行期间（2026-09-10 ~ 09-11）上游合入以下修复，对应的审计发现随之消除：

| 审计发现 | 解决提交 |
|---|---|
| `str`/`int/float/bool` 混合 `+` 静默拼接（§4.2 vs §9.2.6，即 issue #16） | `037a5959`（vm 抛指引性 TypeError；SPEC §9.2.6 同步改为显式转换/f-string 示例） |
| §3.3 未知名/类名/大小写变体注解静默放行（原计划立单） | `f81ff641`、`599e1f03`（编译期拒绝 + 指引错误，即 issue #19/#21 的修复） |
| §18.4 通配推断匹配一切 / `set[T]`、`dict[K,V]` 不校验（issue #22/#18/#23） | `53ed2afb` |
| §18.5 注解不约束后续赋值（issue #17 的"普通重赋值"口子） | `711a0423` |
| `bytes` 注解零校验（issue #20） | `0906f870` |
| §18.5 文档与实现脱节 | `a730fa35`（SPEC §18.5 重写） |
| stdin/readLine/readRaw EOF 与换行语义（issue #24 相关） | `1d053126`、`5ea6a4c5`、`7725a4a7`、`c9e8bb7a`、`78cdcb41` |

上述 issue 的状态流转由台账流程负责，本报告不重复登记。§3.3/§18.4/§18.5 的对应审计条目按"已解决"处理，未计入下方明细。

## 与既有 issue 的重叠豁免（引用不重复立单）

- **#16** `str` 混拼：已修复（见上表）。关联示例残留——§11.3.12（`"item_" + x`，x 为 int）等 SPEC 示例若按"禁止混拼"口径需一并复查，归 #16 范围。
- **#17–#23**（类型注解家族）：已修复（见上表）。
- **#24**（macOS stdin EOF 挂起）：上游有一批 stdin 语义提交，验收结论由台账流程确认。
- §16.11 `_`/`my_var` 示例：经核实**与 §28.3 无矛盾**（§28.3 的 snake_case 拒绝仅限内置方法/模块函数分发名，用户标识符下划线合法且 §概述/§28.1 明确允许），不立单。

## 统计

| 类别 | 数量 | 去向 |
|---|---|---|
| A. 实现崩溃/缺陷 | 3 | issue #28–#30 |
| B. SPEC 声称 ≠ 实现（高） | 11 | #31、#33、#40、#41、#43、#50 等 |
| C. SPEC 内部前后矛盾（高） | 8 | #31、#33、#36、#38、#47、#48、#49 等 |
| D. SPEC 示例照抄即错 | 11 处 | #37 |
| E. 中严重度（错误类名/行为失实/描述过宽） | 35 | #32、#34–#39、#42–#49 |
| F. 低严重度（措辞/编号/陈旧行号/错字） | 30 | 随各主题单附带 |
| **合计** | **~87 项发现 → 23 份 issue** | #28–#50 |

---

## A. 实现崩溃/缺陷（全部在基线 `78cdcb41` 复现）

### A1. 普通类继承原生类 → 编译期 SEGFAULT（issue #28）
- 复现：`class MyErr(Exception) {}` → 段错误，exit 139，无任何诊断。
- 根因：`lang/c/compiler/compiler.cc:7640` 为原生类基类设 `classCodeIndex = static_cast<size_t>(-1)` 哨兵；`compiler.cc:6401-6402` 附近含原生基类的子类处理路径解引用该哨兵。
- SPEC §7.11 仅写"普通类目前暂时无法继承原生类（待支持）"，未说明失败形态。

### A2. fs.walk 不可读目录 → abort / 静默截断（issue #29）
- 根级 EACCES：`terminate called after throwing std::filesystem::filesystem_error ... Permission denied`，进程 abort（exit 134）。`modules/fs/fs_adapter.cc:2214` 以无 `error_code` 形式构造 `recursive_directory_iterator`，异常逃逸 C 边界。
- 子级 EACCES：遍历**静默提前终止**（不可读目录之后的可读兄弟子树永不产出），exit 0 无任何报错。实测：`w3/{z_locked(000), z_ok}` → 仅产出 `w3`、`w3/z_locked`，`z_ok` 丢失。
- SPEC §12.3.6 `fs.walk` 承诺"不可读的子树被跳过（与 Python os.walk(onerror=None) 一致）；根目录不可读…按异常表抛出"（异常表列 `PermissionError`）——两条承诺均未兑现。

### A3. 顶层 catch 中裸 `throw` 重抛丢失当前异常（issue #30）
- 复现：`try { sys.exit(3) } catch e { throw }`（模块顶层）→ 输出 `RuntimeError: `（空消息）、exit 1；SystemExit 类型与退出码 3 均丢失。函数帧内裸重抛正常（类型保留）。
- 根因：模块帧下裸重抛取 `thrownValue_`（`lang/c/vm/vm.cc:14713` `VM::InstThrow`，offset=-1 路径），该值在模块帧执行路径上非存活异常；仅协程路径保留 className/extAttrs。
- SPEC §27.5.2 SystemExit 示例与 §27.4"裸 throw：重新抛出当前异常，保留类型"依赖此路径。

---

## B/C. 高严重度：SPEC 声称与实现不符 / SPEC 内部矛盾

（B = spec 与实现不符；C = spec 自身两说。每条给出双方与裁决。）

### BC1. §4.8.2 输入运算符主示例语法不可用（issue #33）
- SPEC §4.8.2（1003–1022 @78cdcb41）与 §16.7：`name = >:input` 是文档化的主要读取语法；§16.7 示例 `x = >:input`。
- 实现：`>:` 读取目标是其**后**的名字（`lang/c/compiler/compiler.cc:4342` `CompileStdCin` 把 `>:` 后的 `ExprType_Name` 作为目标符号）。实测 `name = >:input`：`name =` 被静默丢弃（bytecode 仅剩 `StdCin input`），`name` 未被赋值，后续使用报 `NameError: not defined symbol: 'name'`。可用形式是先声明后读取：`x : int` + `>: x`（`tests/io/test_stdin.al` 中所有 `name = >:input` 示例均被注释，旁证）。
- 另：SPEC 行 1001 称"`input()` 作用等同于 `>:input`"不准确——`input()` 表达式自动推断类型、EOF 返 void、非法数字降级 str（`lang/c/vm/vm.cc:8529`）；`>: x` 类型化读取、EOF 抛 `EOFError`、非法数字抛 `ValueError`。两者差异 SPEC 未区分。

### BC2. §4.2 类型强制表 bool 行 / 列表行（issue #31）
- bool 行（555）："`bool | bool | int | bool 参与算术时视为 0/1`"。实测 `true + true` → `TypeError: binary add const with unsupported type`（exit 1）。`BINARY_OP`（`lang/c/vm/vm.h`）与 `InstBinaryAdd` 均无 bool 分支。且与 §12.3.0/§12.3.4"bool 不视作 int"表述分裂。
- 列表行（556）"其他类型 | 任意 | error | 对象、列表等不可参与算术" vs 同节"特殊行为"（563）"列表拼接：`[1,2] + [3,4]` → `[1,2,3,4]`"——同节自相矛盾。实现 `InstBinaryAdd` 有专门列表分支：list+list 拼接、**list+标量追加单元素**（实测 `[1,2]+3` → `[1, 2, 3]`），后者 SPEC 完全未记载。
- 另 570 行比较表存在损坏行 `| int | float / float | int | 提升为 float 比较 |`（应为 int|float 与 float|int 两行）。

### BC3. §5.2.2 range() 被列为惰性迭代器（issue #34）
- SPEC 1381–1383："部分函数返回**惰性迭代器**……`range(...)`（数值序列）…"。
- 实现：range intrinsic 完整物化 list（`lang/c/vm/vm.cc` range 分支逐元素 push_back）；T9 特化也只是把 `for x : range(N)` 降为计数循环。与 §5.2.3"生成整数列表"、§18.6 `-> list` 矛盾。

### BC4. §6.2.1 默认参数四处（issue #35）
- "`function F(a = 1, b)` 非法——解析器会报语法错误"（1834）：实测编译通过且 `F(5,6)==11`；无顺序检查，仅调用期缺参报 `missing required argument`。
- "负数默认值用 `if param == void` 检查后赋值"（1742）：省略参数在函数体执行前即抛 missing required argument，该技巧仅在调用方显式传 `void` 时可行，前提未写明。
- "不支持 fstr 默认值"（1833）：实测 `function H(greeting = %"Hello")` 合法（`compiler.cc` 显式处理 fstr 字面量默认值）。
- "默认值必须是**正数**字面量（int、float、bool、str）"：bool/str 非"正数"，措辞自相矛盾。

### BC5. dict `.slice(start, end, step)`（issue #38）
- SPEC §9.7（4057→4073 @78cdcb41）："字符串、列表、**字典**还提供 `.slice(start[, end[, step]])` 方法"。
- 实现：dict.slice 仅接受键列表（`lang/c/vm/vm.cc:3281` `TypeError: dict.slice() requires a list of keys argument`）；§10.5.13 自己也只记载键列表形式。同文件两说。

### BC6. socket.setSockOpt / getSockOpt 虚构 API（issue #40）
- SPEC 4 处将其当作已实现接口：函数总览表（5524）、完整签名与异常表（5837–5852）、同步清单（5106，含 `rmDir` 旧名问题）、已知限制表。
- 实现：`modules/socket/socket_module.cc` 仅注册 10 个函数，全仓无 `setSockOpt` 注册。实测 `socket.setSockOpt(0,1,2,3)` → `AttributeError: class 'socket' has no method 'setSockOpt'`。

### BC7. http.get `headers` 参数虚构（issue #41）
- SPEC 总览（`(str[, num[, num[, dict]]])`）与参数表称 `headers: dict = void` 可用。
- 实现：`modules/http/http_module.cc` get 仅注册 `url/timeout/connectTimeout` 3 参（post/put/delete/patch/head/options 才有 headers）。实测 `http.get(url, headers={...})` → `TypeError: native function has no parameter named 'headers'`。

### BC8. fs.readFile BOM / fs.touch mtime（issue #43）
- SPEC（7106、7245）"读取整个文件为 str（UTF-8 严格校验，**自动剥离 BOM**）"；实现不剥（`modules/fs/fs_adapter.cc` FsReadFile 仅 IsValidUtf8 + MakeString；实测 BOM 保留、len==6）。
- SPEC（7129、8005）"`fs.touch` 存在则更新 mtime/atime"；实现仅 `fopen(a)+fclose`，不更新时间戳（实测 mtime 不变）。
- 同族：`path.expandUser` HOME 未设置时 SPEC 称"原样返回"（8768 区段），实现抛 `OSError`（`modules/path/path_adapter.cc`，注释自述"no silent passthrough"，**实现注释与 SPEC 正文各执一词，需所有者裁决**）；且 expandUser 异常表漏 OSError。`fs.open` 非法 mode（如 `"xy"`）SPEC 称抛 ValueError，实现只校验首字符、`"xy"` 静默接受且语义随文件存在与否漂移。

### BC9. §22.3 Slot 标签表大面积失实（issue #50）
- SPEC 表（13411 区段 @78cdcb41）：`0xFFF3 | SlotTypeType`、`0xFFF4 | SlotFunction`（单元格残缺含 `*/`）、`0xFFF5 | SlotModule`、`0xFFFE | SlotPtr`，值域列写 `>> 3`。
- 实现 `lang/c/vm/vm.h:238-251`：`kTagFunction=0xFFF3`、`kTagGraph=0xFFF4`、`kTagClass=0xFFF5`、`kTagTypeType=0xFFF9`、`kTagPtr=0xFFFA`、`kTagBytes=0xFFFE`；payload 为 `ptr & 48 位掩码`（无移位）；且缺 kTagMisc/kTagNativeFunc/kTagCoro/kTagException/kTagTensor/kTagInternedString/kTagIterator 7 行；不存在"SlotModule 主标签"。

### BC10. §13.3 vs §13.7 输入阻塞语义两说（issue #47）
- §13.3（11209 区段）：非阻塞输入"立即让出（**SUSPENDED 状态**）…主协程保持传统阻塞读取…仅当存在用户协程时才让出"。
- §13.7：主协程 I/O 为"协作式阻塞：挂起…事件循环泵动…完成或超时后自动恢复"。
- 实现：任何上下文（含主协程）置 **CORO_WAITING** 并注册 stdin watcher 事件驱动恢复（`lang/c/vm/vm.cc` readLine/StdCin 路径）；"主协程传统阻塞"分支已删除；实测阻塞协程 `.state == "waiting"`。§13.3 机制与状态两处均过时。

### BC11. §18 内置函数章与实现/他章矛盾（issue #48）
- `assert`：§18.6"**强求 SlotBool**（12463）"vs 同节"接受任意值（12479）"、§27.5.4"cond 为 falsy 时抛出"。实现接受任意 truthy（`vm.cc:7866` 注释自证；实测 `assert(1)`/`assert("x")` 通过）。
- `input()`：§18.6"返 str（**不自动推断类型**）"vs §4.8"自动推断类型"与实现（`vm.cc:8529`）及 `tests/io/test_feedInput.al` 断言——§18.6 侧错误。
- `print/println`：§18.6 称支持 `sep`/`end` 关键字参数；实现无任何 kw 处理，实测报 `intrinsic function 'print' does not support keyword arguments`（`vm.cc:14043` 区段）。
- `dict` 奇数参数：§18.6 三处写 `ValueError`；实现抛 `TypeError`（`vm.cc:7817`），且与 §18.6 自己的"类型/参数错误时抛 TypeError"矛盾。
- `open()`：§18.6 总述"内置函数无需 import"，但 `open()` 需先 `import fs`（`vm.cc:9744`）。
- `eval/exec`：§18.6 异常表称编译错误抛可捕获 RuntimeError；实测编译失败直接致命诊断 exit 1（`vm.cc:4100` 的 RuntimeError 路径并非该场景主路径），eval 内**运行期**错误才可捕获。
- `any()/all()` 已注册实现（`lang/c/compiler/compiler.cc:7707`），§18.6 函数总览与全 SPEC 均未记载。
- §18.1.4：`type(e).name` 返回值"exception"（12031 区段）与同节 12015/12025 及 §27.1 的类名口径矛盾；除零示例注释 `# "RuntimeError"` 实为 `ZeroDivisionError`；`e.className` 标注"(int)"实为 str；`<: e` 是否带类名前缀与 §18.1.6 两说（实现带类名，`vm.h` `ExceptionStrIncludesClassName`）；"用户 throw 原值带位置前缀"（12116 区段）实为裸值输出。
- §18.9 把 `yield` 说成"保留关键字，解析时产生错误"——`yield` 语句已实现（§13.9 整节、`keyword.list` 现役关键字），仅带值生产器 yield 未实现。
- §18.4/§18.5 保留"阶段 4 定案"过程性措辞（用户文档不应引用过程代号）。

### BC12. §7 类章矛盾（issue #36）
- `type(e).name`：§7.11 `# "exception"`（小写）vs §18.1.4/§27.1 `"Exception"`（大写）；实测构造/捕获均返回类名（`vm.cc:8143` 仅 className 为空才回退小写）；§27.7 的 `assert(type(e).name == "exception")` 按原文运行必失败。
- §7.11"原生类构造函数不支持命名参数"：实测 `Exception(message="kw")` 成功。
- §7.10 私有成员"只能在类方法内部访问"：实现仅放行 `this`/`self`/裸名接收者（`compiler.cc:7364` `IsPrivateAccess`），同类其他实例访问同样报错——自然读法与实现不符。
- §7.5.7 优先级链注释"类实例化 > 方法 > 局部函数"（2754）与本节优先级表（局部 > 方法）及实测矛盾；优先级表提及"lambda"——语言无 lambda。

### BC13. 协程状态表漏 yield 来源（issue #47）
- §13.2.3/§13.8 `CORO_SUSPENDED` 仅写"时间片用完"；`lang/c/vm/vm.h:888` 实现注释明确含 `co yield` 让出。SPEC 状态表未更新。

---

## D. SPEC 示例照抄即 NameError / 输出错（issue #37）

标识符大小写敏感（SPEC 自证于概述），以下示例定义与调用名不一致，照抄报 `NameError: not defined symbol`：

- §8.7.19 `function Double(x)` → 调用 `arr.map(double)`；§8.7.20 `IsEven` → `filter(isEven)`；§8.7.21 `Add` → `reduce(add)` / `reduce(add, 10)`；§8.7.22 链式 `filter(isPositive).map(double)`（`isPositive` 全章未定义）。
- §8.7.21 reduce 带初值注释 `# 16`，实测（函数名修正后）为 **25**（10+1+…+5）。
- §8.7.14 `arr2.sum()  # 4.0`，实测输出 `4`（`<:` 浮点默认格式无 `.0`；同型问题遍布 §4.1.1 等示例）。
- §10.5.14 `DoubleVal`→`d.map(doubleVal)`；§10.5.15 `IsEven`→`d.filter(isEven)`；§10.5.16 `SumAll`→`d.reduce(sumAll, 0)`；§11.3.12 `AddPrefix`→`s.map(addPrefix)`；§11.3.13 `StartsWith1`→`s.filter(startsWith1)`。
- §11.3.13 集合字面量漏引号：对 int 集合 `{1,2,10,3}` 做字符串 filter 并断言 `contains("1")`——int 成员下标访问抛错，且 set.filter 保留原成员，按 §11.1"int 1 与 string \"1\" 不同成员"规则断言必 false。应改为字符串集合。

---

## E. 中严重度（摘要；明细归各 issue）

**错误类名写错（误导 typed-catch）**
- §9.8.2 strict decode：SPEC `RuntimeError` → 实抛 `ValueError`（`vm.cc:2369`）。归 #38。
- §5.2.2 for-in 类型错误：SPEC `RuntimeError` → 实抛 `TypeError`（`vm.cc:12374`）。归 #34。
- §18.6 dict 奇参 ×3：`ValueError` → `TypeError`。归 #48。
- §27.5.1 迁移注记暗示 `catch e : RuntimeError` 仍匹配新拆分类；实现层级（NameError/LookupError/TypeError 均不经 RuntimeError）与实测均否定。归 #49。
- §26.4 除零示例 `# "division by zero"`：整数路径实为 `"should not div 0"`（`10.0/0` 才是前者）。归 #49。

**行为描述失实**
- §12.1.13 路径导入"不回退入口目录/标准库路径"：实现同样回退 `importPaths_`（`module_loader.cc` 对含 `/` 模块名无特判；实测入口目录命中）。归 #39。
- §12.3.2/§12.3.3 双模式清单误标：`tcpSend`/`udpBind` 为同步（与 §12.3.0 清单、逐函数说明、§13.7、实现四方矛盾）；http 客户端函数被开头段落标为"双模式全阻塞"（与总览表/§12.3.0 定义矛盾——全阻塞定义=挂起且永不恢复）。归 #40/#41。
- re `\w \d \s`：SPEC 称按 Unicode 码点处理；实现未开 `PCRE2_UCP`，实测 `\d` 不匹配阿拉伯-印度数字、`\w` 不匹配 CJK（码点**偏移**属实，字符类不属实）。归 #42。
- math 概括句"所有函数…返回 float（除 min/max）"被同节表格推翻（sign/gcd/lcm→int、clamp/sum/prod 保 int、is*→bool）。归 #42。
- `fs.stat.isLink` 描述与实现相反（实现对原始路径做 lstat，符号链接返回 true）；`f.readLine`"单行最长 4KB"失实（动态缓冲无上限）；`§27.3` 缺 fs UTF-8 `ValueError` 的 `.position` 行（实现确有）；`f.writeBytes` 实现也收 str。归 #43。
- `path.sep` SPEC"Windows `\"\\'`"失实：实现始终返回 `"/"`（跨平台一致，`path_module.cc` 注释自证）；path.join 坏表（8393 区段多余第三列）。归 #43。
- os/time/pty 杂项：pty 示例 `time.sleep(100)` 旧毫秒语义（现单位统一秒，应 0.1）；`os.popen` ProcessError"子进程异常退出"未实现且与同节 9379 矛盾；`os.getTermSize` 用例注释"非 TTY 80x24"与同节"非 TTY 抛 OSError"及实现矛盾；`os.chmod` Windows 行为表内两说（实现=直接抛 OSError）；`os.ppid` "始终 > 0"与 Windows 失败回退 -1；`os.sleep` "等同于 time.sleep"在协程极端值上不成立。归 #44。
- sys/argv：`--` 分隔符"不出现在 argv 中"过宽（仅解释器区边界的 `--` 被消费，脚本参数中间的 `--` 保留在 argv；`lang/cli/options.cc`）；`sys.argv[0]` 实为规范化绝对路径非"命令行中给出的路径"；§25.4 简化规则丢掉"值不得以 `-` 开头"限定。归 #44。
- pty：Windows 未注册 `fileno`/`readBytes`（`pty_adapter_win.cc` 注册表穷举无此二者），SPEC 的 Windows 行为描述失实；read 上限 65536 实为 65535；对象方法表双表头叠置。归 #46。
- §12.4.1 logging 注记"ALang 无强制私有访问限制"直接否定 §7.10/§12.1.10/§28.4（实测 `logging._StreamHandler()` 报编译错误）；默认格式对空名省略 `[name] ` 前缀（2026-09-09 修复）未同步（10824/10919 区段）；根日志器默认 WARNING 且预挂 StreamHandler 未记载。归 #45。
- §24：`os.getEnv` 未设置实返 **void** 非 `""`（14245 区段）；`ALANG_DUMP_DIR`/`AL_SCHED_DBG` 已存在但 §24 未记载；看门狗"每 timeout/10 毫秒检查"与实现（约每 timeout 检查）不符；`KEEP_DAYS` 清理范围描述宽于实现；"多 DSO 各持一份日志单例"与实现（单实例导出）相反。归 #45。

**文档结构/引用**
- §6.2.2 编号断档（6.2.1 → 6.2.3）；§12.3.14 与 §12.3.13 物理倒序；§12.3.6/§12.3.11 存在 `§12.3.6.16`/`§12.3.11.x` 式失效占位引用；`vm.cc:4055` 等约 15 处陈旧源码行号；10446 区段错字"廒除"。归 #39/#44/#46/#50。
- §18.1.4 引用"§18.3 type() 返回值表"不存在。归 #48。
- §15/§4.2 优先级：`&&`/`||` 合并一档，实现为两档（`&&` 更紧，`ParseLogicalOr → ParseLogicalAnd` 分层）；§15 两行同标"最低"；§4.2"最低/最最低"措辞。归 #32。
- §4.4.7 标题"链式比较"误导：实际 `0 < x < 10` 按 `(0<x)<10` 求值（实测 false，静默出错），正文 `&&` 写法正确但链式行为未警示。归 #32。
- §2.5 `true/false` 称"关键字"，§14.1 明确为布尔字面量（keyword.list 无此二者）。§2.4 三元"仅在 `{}` 内暂不支持"措辞（实际全局未实现）。§2.4/§16.10 遗漏 `%'...'`/`f'...'` 前缀变体（实现四种全支持）。§9.6.2 悬空冒号。§4.1.4 "带余除法"术语误用（实为真除法）。§17.3 shebang 段自相矛盾（"`#!al` 仅第一行"vs"不支持 Unix shebang"；实现：任何 `#` 行即注释，`#!/usr/bin/env al` 同样被跳过）。§17.4 参数类型注解"解析即丢弃"（`(void)ParseTypeAnnotation()`，无任何检查）未注明。§12.2 未记载模块初始化器 `;` 分隔符（§16.8 引用它）。§11.3.12 `"item_" + x` 混拼示例（归 #16 范围复查）。§8 缺列表切片指引（§9.7 有但 §8 未见）。归 #32/#34/#38/#39。

---

## 新立 issue 索引（#28–#50，均 open：所有者指示仅立单、暂不修复）

| # | 文件 | 主题 | 风险 |
|---|---|---|---|
| 28 | issue_28_crash_native_class_inherit_20260911.md | 普通类继承原生类 SEGFAULT | 高（崩溃） |
| 29 | issue_29_crash_fs_walk_eacces_20260911.md | fs.walk EACCES abort/静默截断 | 高（崩溃） |
| 30 | issue_30_crash_top_level_bare_throw_20260911.md | 顶层裸 throw 重抛丢失异常 | 高（运行时） |
| 31 | issue_31_spec_42_coercion_table_20260911.md | §4.2 强制表 bool/列表行矛盾+损坏行 | 中高 |
| 32 | issue_32_spec_operator_precedence_wording_20260911.md | &&/\|\| 两档、链式比较、术语与措辞族 | 中 |
| 33 | issue_33_spec_input_io_syntax_20260911.md | `>:input` 赋值语法不可用、input() 差异 | 高 |
| 34 | issue_34_spec_range_forin_20260911.md | range 惰性失实、for-in 异常类、continue 残句 | 中 |
| 35 | issue_35_spec_default_args_20260911.md | 默认参数四处失实+编号断档 | 中 |
| 36 | issue_36_spec_class_chapter_20260911.md | 类章 type(e).name/命名参数/私有/优先级 | 中 |
| 37 | issue_37_spec_container_examples_20260911.md | 容器方法示例大小写/输出错误 11 处 | 中 |
| 38 | issue_38_spec_string_slice_errors_20260911.md | dict.slice/strict decode/字符串章杂项 | 中 |
| 39 | issue_39_spec_module_system_20260911.md | 模块导入回退/`;`/shebang/参数注解/编号 | 中低 |
| 40 | issue_40_spec_socket_module_20260911.md | setSockOpt 虚构+双模式误标 | 高 |
| 41 | issue_41_spec_http_module_20260911.md | http.get headers 虚构+全阻塞误标 | 高 |
| 42 | issue_42_spec_re_math_20260911.md | re UCP 失实+math 概括句 | 中 |
| 43 | issue_43_spec_fs_path_module_20260911.md | fs/path 行为失实族（BOM/touch/expandUser/sep…） | 高 |
| 44 | issue_44_spec_time_os_sys_20260911.md | time/os/sys/argv 行为失实族 | 中 |
| 45 | issue_45_spec_env_logging_20260911.md | 环境变量+logging 文档失实族 | 中低 |
| 46 | issue_46_spec_pty_debug_20260911.md | pty Windows 缺注册/上限/编号倒置 | 中 |
| 47 | issue_47_spec_coroutines_20260911.md | §13.3 vs §13.7 输入语义、SUSPENDED 漏 yield | 中 |
| 48 | issue_48_spec_builtin_functions_20260911.md | §18 内置函数/异常格式矛盾族 | 中 |
| 49 | issue_49_spec_exception_catalog_20260911.md | §26/§27 异常目录失实族 | 中 |
| 50 | issue_50_spec_runtime_arch_docs_20260911.md | §20–§22 架构文档漂移族（含标签表错位） | 高（文档） |

## 附录：崩溃复现命令（基线 `78cdcb41`）

```bash
# A1 (#28)：exit 139 段错误
printf 'class MyErr(Exception) {}\n' > /tmp/c1.al && ./output/bin/al /tmp/c1.al

# A2 (#29)：根级 EACCES → abort (exit 134)；子级 EACCES → 静默截断
mkdir -p /tmp/w3/z_locked /tmp/w3/z_ok && touch /tmp/w3/z_ok/g.txt && chmod 000 /tmp/w3/z_locked
printf 'import fs\nfor e : fs.walk("/tmp/w3") { <: e[0] }\n' > /tmp/c2.al
./output/bin/al /tmp/c2.al    # 仅产出 w3、w3/z_locked，z_ok 丢失，exit 0
printf 'import fs\nfs.walk("/tmp/w3/z_locked", function(p, d, f) { return true })\n' > /tmp/c2b.al
./output/bin/al /tmp/c2b.al   # terminate: filesystem_error Permission denied

# A3 (#30)：SystemExit 退出码不传播
printf 'import sys\ntry { sys.exit(3) } catch e { throw }\n' > /tmp/c3.al
./output/bin/al /tmp/c3.al    # RuntimeError: （空消息）exit 1
```
