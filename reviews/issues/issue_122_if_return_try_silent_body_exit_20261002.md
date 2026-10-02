# Issue #122 — [编译器/高] 顶层早退守卫假分支跳转回填错落至守卫体内 `return` 指令——模块静默退出、守卫测试假绿

- **分类**: 编译器（顶层 `if` 的 JumpFalse 回填 × 模块后部 `try` 参与补丁簿记）
- **风险**: **高**（静默假绿：rc 判定的守卫测试在体内语句从未执行的情况下仍 rc=0
  计 PASS，直接侵蚀套件完整性；无任何诊断输出）
- **日期**: 2026-10-02
- **状态**: resolved（2026-10-02 红方修复 `93dda20f` AST 相邻性配对 + 蓝军验收通过：守卫 RED→GREEN（BODY-EXECUTED）；跳转重映射与授权收窄审读通过；`tofix_issue_122_resolved.md`）

## 复现测试用例

- `tests/control_flow/test_if_return_try_body_execution.al` + `.expected`
  （**当前 RED**：结构镜像自服务端 TLS 守卫的触发骨架，期望终态为
  `BODY-EXECUTED` 输出；现状静默退出 → 套件双轮 FAIL）
- 发现路径：`tests/http/test_server_tls.al` 的 scratch 清理改造
  （reviews/issues/issue_119）——为补出口清理将测试体包入 try/finally 后，
  该测试立即从「全绿全过」变为「静默 rc=0、体内零语句执行」。

## 字节码证据（`al -c` 转储，决策性行内引用）

守卫形态均为：`if os.system("which openssl >/dev/null 2>&1") != 0 { <: "SKIP..."; return }`。

**失败版**（issue_119 改造后的 test_server_tls.al / 本单守卫同构）：

```
34:        21      CompareJumpFalseop=16777216 jump=25
41:0       25      ReturnVal          <- 守卫体 return 恰在 pc25
```

jump=25 **指向 return 指令本身**：运行期条件为假 → 跳到 pc25 → ReturnVal
→ 模块立即「正常」结束（rc=0），后续全部语句未执行。

**正常版对照一**（同构语句 + 数行 padding，probe9）：

```
        25      CompareJumpFalseop=16777216 jump=29
0       28      ReturnVal
        29      LoadIntrin ...     <- jump=29 越过 return，正确
```

**正常版对照二**（原版 test_server_tls.al，无 try）：

```
34:        21      CompareJumpFalseop=16777216 jump=25
39:0       24      ReturnVal          <- jump=25 = return 之后，正确
```

## 触发面实测（偏移敏感）

| 变体 | 结果 |
|---|---|
| try/finally 包体（改造版 TLS 守卫） | **触发** |
| try/catch 替换 finally | **触发** |
| try 体移入函数（守卫仍在顶层） | **触发** |
| try 置于模块最末（原版 + 尾部追加 try） | 不触发 |
| 顶层 if/else 反形（无早退 return，体含 try/finally） | 不触发 |
| 纯 fs 语句骨架 × 14 档 padding | 不触发 |
| 纯 http.server（无 TLS）骨架 × 6 档 padding | 不触发 |
| 触发骨架 ± 数行 padding | 临界翻转（probe3 失败 / probe7、probe9 通过） |

## 根因方向

`lang/c/compiler/compiler.cc` 顶层 `if` 关闭时对 JumpFalse 的回填：当
**if 体以顶层 `return` 结束**且**模块后部存在 try 块**参与补丁簿记时，
回填目标被写成 return 指令本身（应为 return 之后的第一条指令）。偏移敏感
表明回填时机/目标计算与 try 的 TryEnter/TryExit 补丁队列存在交叉污染。
优先排查阶段 5 引入的 `enclosingTries_`/`loopTryDepths_` finally 机制
（#52 同域）与顶层语句级 if 补丁路径的交互；修复后需以本单守卫 +
`al -c` 转储 jump 目标断言双验证。

## SPEC 引用

- §5.1（if 条件假分支不得执行体）、§18.1.1（顶层 return 语义：仅显式
  return 路径终止模块）——现状假分支直接落入 return，两处均违反。
- §18.1.5（try/finally：finally 必须在体执行后运行——失败版中 finally
  从未到达，同受此回填缺陷影响）。

## 危害评估

- **套件完整性**：任何「SKIP 早退守卫 + 体内 try」形态的 rc 判定测试都可能
  静默假绿——测试体从未运行仍计 PASS。本单即从 B1 改造（一个此前全绿的
  守卫）中当场抓获；
- 偏移敏感使触发面随任意无关代码长度变化漂移，不可靠「未复现」≠ 不存在；
- 用户面：顶层守卫 + try 是常见惯用法，静默截断后续全部语句且零诊断。

## 复现命令

```
timeout 120 bash tests/run.sh --test tests/control_flow/test_if_return_try_body_execution.al
# 预期（修复前）：FAIL——rc=0 但无 BODY-EXECUTED 输出
output/bin/al -c tests/control_flow/test_if_return_try_body_execution.al | grep -A2 CompareJumpFalse
# 对照 jump 目标与守卫体 ReturnVal 的 pc
```
