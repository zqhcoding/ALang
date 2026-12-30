# Issue #548: [jit·高] x86_64 SysV 零参回退调用的结果槽覆盖状态字，编译循环体被整体重放

- 类别：JIT（x86_64 SysV 调用帧布局）
- 风险：高（追踪循环内每次零参回退调用确定性地多执行一次循环体：多调用一次被调方、累加器多加一步）
- 日期：2026-12-22
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-22 开发方修复完成，待审计方验收）

## 现象（实测，Linux x86_64 gcc 12.3 release；macOS Rosetta x86_64 同数）

`tests/jit/test_jit_global_load_tag_guard.al` 在 x86_64 上失败：float 全局在
第 2000 次调用被改为 int 7，期望总量 10000.0，实测 10007；`FlipFloat` 的调用
计数 3003（应为 3000）。探针矩阵：翻转点在 500/1000/1500/1999 时多 1 次调用，
在 2000/2001/2500 时多 3 次；float→float 翻转（无类型守卫失败）同样多 3 次。
`--jit=disable` 全部精确。macOS arm64 原生构建同一负载全部精确。

## 根因（JITSTATS 与调用帧逐字节取证）

`AL_JITSTATS=1` 显示 x86_64 上 guardExits=10 与多出的 10 次迭代一一对应
（arm64 上 5 次守卫退出、0 次重放）。退出全部是 `CALL_METHOD_RUNTIME` 节点的
status!=0 侧出口，续接 pc 为循环头。

`TraceCompiler::CompileCallMethodRuntime`（x86 SysV）的调用帧：状态槽在
`[rsp+0x20]`，argv 从 `[rsp+0x28]` 开始，`reserved = 0x28 + argCount*8`；
调用返回后结果槽写在 `[rsp + reserved - 8]`。argCount==0 时 reserved==0x28，
结果槽正好落在状态槽上——被调方返回的原始 slot 位覆盖 status 双字，调用后
status 检查把返回值位读成失败，追踪侧退出到循环头，解释器从循环头重放已提交
的循环体（一次多余的被调调用 + 一次多余的累加）。每次这类退出多一次迭代，
退出次数由 churn/淘汰策略决定（每负载 1 到 3 次）。arm64 经寄存器传 status
（无栈槽）不受影响；Win64 的 argv 基址本来就是 0x30，同样不受影响。

临时诊断（AL_JITDBG）确认：`JitCallMethodRuntime` 所有失败路径均未命中
（status 恒为 0），但编译站点仍读到非零——即覆盖而非真实失败。

## 修复

`argvBase` 两个 ABI 统一为 0x30（状态槽 0x20 之后、argv 之前留出一个槽），
结果槽落在死掉的 argv 槽位或 argCount==0 时位于状态槽之上。守卫
`tests/jit/test_jit_fallback_call_no_replay.al` 钉住翻转与不翻转两种形状的
精确总量与调用计数。

## 复现

```sh
<checkout>/output/bin/al tests/jit/test_jit_global_load_tag_guard.al
# x86_64：float global total 10007, want 10000.0（修复前）
AL_JITSTATS=1 <checkout>/output/bin/al <探针>   # guardExits 与多余迭代对应
```

## 验证记录（2026-12-22）

- macOS Rosetta x86_64 修复前：四个负载 10012.5/10021/7271/10522.5、调用数
  3001/3003/3003/3003、guardExits=10；修复后全部精确、guardExits=5、
  healthyExits=2，与 arm64 原生一致。
- Linux 主机（gcc 12.3）修复前同数；修复后守卫直跑 PASS（bundle 验证轮）。
- arm64 原生：jit 类目 89 用例 `--fresh` 7 轮 0 失败。
- 与 #543 发现 1（`JitStoreAttrFloat` 寄存器错位）同属 x86_64 SysV 调用帧
  编译缺陷家族，站点不同，分立记录。
