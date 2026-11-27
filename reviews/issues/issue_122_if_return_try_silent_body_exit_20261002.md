# Issue #122: [编译器/高] 顶层早退守卫的 JumpFalse 回填落到守卫体内的 `return` 上：模块静默退出、守卫测试假绿

- **分类**: 编译器问题，涉及顶层 `if` 的 JumpFalse 回填，以及模块后部 `try` 块参与补丁簿记时的交互
- **风险**: 高。静默假绿：以 rc（进程退出码）判定的守卫测试，在体内语句从未执行的情况下仍以 rc=0 计 PASS，直接破坏套件可信度；全程没有任何诊断输出
- **日期**: 2026-10-02
- **状态**: resolved。2026-10-02 开发方修复完成，提交 `93dda20f`，修复方式是 AST 相邻性配对。审计方验收通过：守卫测试由 RED 转 GREEN（输出 BODY-EXECUTED）；跳转重映射与授权收窄审读通过。处理记录见 `tofix_issue_122_resolved.md`

## 复现测试用例

- `tests/control_flow/test_if_return_try_body_execution.al` + `.expected`
  （当前为 RED：测试结构复制自服务端 TLS 守卫的触发骨架，期望终态是输出
  `BODY-EXECUTED`；现状是进程静默退出，套件两轮均 FAIL）
- 发现路径：`tests/http/test_server_tls.al` 的 scratch 清理改造
  （reviews/issues/issue_119）。为了给出口补清理，把测试体包进 try/finally，
  之后该测试立刻从全部通过变成静默 rc=0、体内零语句执行。

## 字节码证据（`al -c` 转储，关键行原文引用）

守卫形态均为：`if os.system("which openssl >/dev/null 2>&1") != 0 { <: "SKIP..."; return }`。

失败版（issue_119 改造后的 test_server_tls.al，本单守卫与它同构）：

```
34:        21      CompareJumpFalseop=16777216 jump=25
41:0       25      ReturnVal          <- 守卫体 return 恰在 pc25
```

jump=25 正好指向 return 指令本身。运行期条件为假时跳到 pc25，命中 ReturnVal，
模块立即以「正常」方式结束（rc=0），后续全部语句未执行。

正常版对照一（同构语句，中间插入数行 padding，probe9）：

```
        25      CompareJumpFalseop=16777216 jump=29
0       28      ReturnVal
        29      LoadIntrin ...     <- jump=29 越过 return，正确
```

正常版对照二（原版 test_server_tls.al，无 try）：

```
34:        21      CompareJumpFalseop=16777216 jump=25
39:0       24      ReturnVal          <- jump=25 = return 之后，正确
```

## 触发面实测（偏移敏感）

| 变体 | 结果 |
|---|---|
| try/finally 包裹测试体（改造版 TLS 守卫） | 触发 |
| 用 try/catch 替换 finally | 触发 |
| try 体移入函数（守卫仍在顶层） | 触发 |
| try 放在模块最末尾（原版 + 尾部追加 try） | 不触发 |
| 顶层 if/else（无早退 return，体含 try/finally） | 不触发 |
| 纯 fs 语句骨架，14 档 padding 各试一次 | 不触发 |
| 纯 http.server（无 TLS）骨架，6 档 padding 各试一次 | 不触发 |
| 触发骨架上加减数行 padding | 临界翻转：probe3 失败，probe7、probe9 通过 |

## 根因方向

`lang/c/compiler/compiler.cc` 中，顶层 `if` 语句关闭时会对 JumpFalse 做回填。
当 if 体以顶层 `return` 结束，且模块后部存在参与补丁簿记的 try 块时，
回填目标被写成 return 指令本身；正确目标应是 return 之后的第一条指令。
偏移敏感说明回填时机与目标计算同 try 的 TryEnter/TryExit 补丁队列之间存在交叉污染。
优先排查阶段 5 引入的 `enclosingTries_`/`loopTryDepths_` finally 机制
（#52 同域）与顶层语句级 if 补丁路径的交互。修复后要做两项验证：本单守卫
正常运行，且 `al -c` 转储中的 jump 目标断言正确。

## SPEC 引用

- §5.1（if 条件为假时分支不得执行体）、§18.1.1（顶层 return 语义：只有显式
  return 路径终止模块）。现状是假分支直接跳进 return，两处均违反。
- §18.1.5（try/finally：finally 必须在体执行后运行）。失败版中 finally
  从未到达，同样受这个回填缺陷影响。

## 危害评估

- **套件完整性**：任何「SKIP 早退守卫 + 体内 try」形态、以 rc 判定的测试都可能
  静默假绿，即测试体从未运行仍计 PASS。本单就是在 B1 改造（一个此前全绿的
  守卫）过程中当场捕获的；
- 偏移敏感使触发面随任意无关代码的长度变化而漂移，单次「未复现」不代表缺陷不存在；
- 对用户的影响：顶层守卫 + try 是常见惯用法，静默截断后续全部语句，且没有任何诊断。

## 复现命令

```
timeout 120 bash tests/run.sh --test tests/control_flow/test_if_return_try_body_execution.al
# 预期（修复前）：FAIL——rc=0 但无 BODY-EXECUTED 输出
output/bin/al -c tests/control_flow/test_if_return_try_body_execution.al | grep -A2 CompareJumpFalse
# 对照 jump 目标与守卫体 ReturnVal 的 pc
```
