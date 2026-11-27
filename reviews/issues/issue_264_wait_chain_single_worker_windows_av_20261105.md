#264 — [rt/Windows·中] test_co_wait_chain_native_stack 单 worker 模式确定性访问违例（Windows 主机独有，基线版本同样失败）

- **类别**: M:N 运行时：wait 链、native 栈、单 worker 调度的交叉（Windows 特有）
- **风险**: 中。单 worker 模式确定性崩溃 rc=0xC0000005；并行模式全部通过；macOS
  arm64 ×3 全部通过；基线 1d2e3708 即 4/4 AV，说明问题早于本批全部提交
- **日期**: 2026-11-05
- **状态**: **resolved（2026-11-24 开发方确定根因并修复，Linux 主机实机验证）**

## 2026-11-24 根因定案与修复（开发方）

1. **Linux 主机带符号复跑**：nm 符号化的 64 帧全部是
   `RunCoroSlice → RunCoroUntilDone → HandleCoroMethod → InstCallMethodImm
   → InstLoadLocalCallMethodImm` 六帧循环，即 wait chain 的原生递归。最深帧
   死在 `RunCoroSlice+0x2c`（函数序言），地址即栈保护页，native 栈耗尽。
2. **为何 #165 的深度上限没拦住**：`kDefaultMaxWaitDriveDepth`（release
   64）按 clang 每级 ~90KB 标定；gcc 的 RunCoroSlice 单帧远大于该标定，
   64 级在 8MB 栈上先撞上保护页、后到上限。静态标定跨编译器失效。
3. **修复**：exec 绑定时捕获所在线程的栈底（平台查询：glibc
   pthread_getattr_np / Darwin pthread_get_stackaddr_np【按当前帧地址
   自选区间低端，Darwin 语义报高端】/ Windows GetCurrentThreadStackLimits），
   减去 1MB 余量记入 nativeStackFloor_；RunCoroUntilDone 的深度闸门在级数
   上限之外增加实际帧地址越底检查，命中即抛出同一可捕获
   RuntimeError（"wait chain too deep"）；越底时同时跳过 park 逃生门
   （park teardown 自身还要压帧）。守卫自校准：任何编译器、架构、构建
   组合都以实际栈的逼近程度为准。
4. **验证**：Linux 主机实机（原先 5/5 rc=139）单 worker rc=0 PASS，并行 rc=0
   PASS；macOS ASan 四形态（单 worker ×3 + 并行）rc=0；Linux 主机聚焦
   coroutine 四轮 177+177+176+176 全部通过（包括 #264 挂起的 single-worker
   轮转绿）。Windows 主机分支（同一栈底守卫的 GetCurrentThreadStackLimits
   路径）随下一次 Windows 实机门禁复核。

## 观测行为（实测）

`tests/coroutine/test_co_wait_chain_native_stack.al`（581e3439，2026-10-09
引入：wait 链原生栈耗尽 + 未终止调用静默丢弃守卫）：

- **Windows 主机 + `AL_CO_MN=0`（单 worker）**：**4/4 rc=0xC0000005
  （ACCESS_VIOLATION）**，输出为空。栈耗尽时栈回溯也无法写出？未产生任何输出；
- Windows 主机并行轮（主/Forced-Parallel/Stress）：PASS；
- macOS arm64 release `AL_CO_MN=0` ×3：全部 rc=0 PASS。

## bisect 证据（Windows 实机构建）

| 锚点 | 构建 | 单 worker 直跑 |
|---|---|---|
| `1d2e3708`（批次真基线，2026-10-28）+ ea8ad8c7 编译修复 | 成功 | **4/4 AV** |
| `c00a89af`（LSP 批次后）+ ea8ad8c7/977292c5/3590ce9e 编译修复 | 成功 | **4/4 AV** |
| `3590ce9e`（本批头） | 成功 | **4/4 AV** |

（1d2e3708 裸树在 Windows 主机因 wingdi `GetObject` 符号缺失编译不过。该问题由
ea8ad8c7 修复；探针构建仅叠加编译修复 hunk，无任何运行时语义差异。）

结论：AV 早于本批（#256/#257/#258、上游 GC 三笔、LSP 九笔）。本批 Windows 主机门禁
把该测试按预期失败记录，不在本批修复范围。

## 根因方向（供跟进）

单 worker 形态下，wait 链耗尽 native 栈的路径在 Windows 上崩溃且无输出。
嫌疑按序：① 栈耗尽哨兵与 Windows 栈保护页/`_resetstkoflw` 的交互；② wait 链
深度递归在 MSVC 下的帧布局差异（macOS 同深度通过）；③ 测试期望的静默丢弃路径在
Windows 走到了未定义分支。建议先在 Windows 主机抓取 AV 的异常地址与模块偏移（
`AL_VM_WATCHDOG=off` + WER dump 或 cdb `!analyze -v`），再对照
`581e3439` 引入的守卫断言。

## 复现命令

```
# Windows 主机（<checkout> = 仓库根）
set AL_CO_MN=0
output\bin\al tests\coroutine\test_co_wait_chain_native_stack.al
# rc=-1073741819 (0xC0000005)，4/4 确定性；macOS 同命令 rc=0
```

## 2026-11-20 审计方审计追加（Linux）

Linux 主机（Deepin/gcc，HEAD `4f6573c71` + cli 修复补丁）单 worker 实机复现了同族问题：

```bash
AL_CO_MN=0 output/bin/al tests/coroutine/test_co_wait_chain_native_stack.al
# rc=139 SIGSEGV（crash dump 落 alang_crash；dump 无符号——release 剥离，
# frame[2] 起为 libc/al 混合帧，行级归因待开发方带符号复跑）
```

- Linux 主机聚焦套件 --fresh single-worker 轮同样失败（445/447 之一）；
- macOS 同测试 rc=0（原观测不变）；
- 影响范围从 Windows 主机专属扩展为 Windows 与 Linux 双平台、单 worker 模式专属。
  这不是 Windows 事件环独有的问题，#214 抢占通道与深链嵌套泵的单 worker 形态嫌疑上升；
- 状态维持 open（归开发方 bisect 定位），Windows 与 Linux 两个门禁均把该测试按
  预期失败记录。
