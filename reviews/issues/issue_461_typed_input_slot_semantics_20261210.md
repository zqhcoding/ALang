# Issue 461: [语言语法/中] >: 输入运算符的语义缺口族

- **分类**: 语言语法（I/O 运算符）。A 类真离群族。
- **风险**: 中。静默违背已声明类型约束。
- **日期**: 2026-12-10
- **状态**: resolved（2026-12-21，本提交：按 2026-12-20 甄别结论实现，修复记录见文末）

## 现状

1. `>:` 输入无视目标变量的类型注解（`height = 0.0` 后 `>: height` 输入 "3" 得 int 3），违反 §3.8 的注解约束（SPEC §4.8.2）。
2. `input()` 与 `>:` 的 EOF/解析失败行为不一致：input() EOF 返回 void、解析失败降级 str；`>:` EOF 抛 EOFError、解析失败抛 ValueError。

注：input() 已改为恒返回 str；`>:` 的类型槽读取语义尚未决定。

## 修复方向

`>:` 按目标注解解析（失败抛 ValueError）；或恒返 str 并引导显式转换。EOF/解析失败双形态统一。

## 验收建议

`tests/io/` 契约测试：带注解目标的解析行为、失败形态、EOF 契约。SPEC §4.8.2 同步。

## 2026-12-20 甄别结论（需求方裁定）

采纳（需求方确认）：目标变量带类型注解时 `>:` 按注解类型解析，不符抛 ValueError；
不带注解时保持按内容推断。理由：卷首与 §3.8 规定注解参与编译期类型校验，
§4.8.2 的"忽略注解"与之冲突；按内容自动解析的设计本身保留。
保留：`input()` 与 `>:` 的 EOF/失败形态差异——两个机制、契约不同，均有 SPEC 记载。

## 修复记录（2026-12-21）

按 2026-12-20 甄别结论实现：`>:` 目标带基本类型注解（int/float/str/bool 的声明或
带注解赋值）时按注解类型解析该行，不符抛 `ValueError`；无注解或注解不是基本类型
时保持按内容推断。实现为 `lang/c/vm/core/io/stdio.cc` 的 `ParseTypedInputLine`，
同步读与队列两条路径共用（`lang/c/vm/vm.h` 声明）。

细则（需求方 2026-12-21 裁定）：

1. 数值目标整行必须是一个字面量（允许首尾空白），尾部垃圾抛 `ValueError`；
   此前 `std::stod`/`stoll` 前缀解析会让 "3.5abc" 静默得 3.5，与"不符抛
   ValueError"矛盾，也与内置 int()/float() 的严格转换契约不一致。
2. str 目标整行原样保留，引号不做特殊处理。
3. 空行只在真正读到输入结束时才报 `EOFError`；带注解目标把空行当普通行
   （str 存空串，数值/bool 抛 `ValueError`），无注解目标保持此前的
   EOFError。非协程路径解析前统一剥行尾换行。
4. EOF 契约不变：队列结束/零字节同步读抛 `EOFError`。

守卫：`tests/io/test_input_typed.al`（带注解四类型 + 不带点 float 行 +
严格整行 + 空行 + 引号原样 + 无注解推断与空行 EOFError）、
`tests/io/test_input_typed_mismatch.al(.expected)`（未捕获 `ValueError`
退出码 1）、SPEC 镜像 `tests/SPEC/4_operators/8_io/2_input/test_io_input.al`
（feedInput 队列路径）。EOF 契约由既有 `tests/io/test_input_eof_file.al`
覆盖。验证：`bash tests/run.sh --only io,coroutine,builtin --spec --fresh`
四轮全绿（唯一红为 #525 既档 expected-red 守卫，与本单无关，A/B 基线复跑
5/5 同红证明既有）。SPEC §4.8.2 同步（解析规则、示例、对照表）。
