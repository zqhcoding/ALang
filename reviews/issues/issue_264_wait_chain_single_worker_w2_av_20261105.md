#264 — [rt/Windows·中] test_co_wait_chain_native_stack 单 worker 模式确定性访问违例（w2 独有，基线即红）

- **类别**: M:N 运行时（wait 链 × native 栈 × 单 worker 调度，Windows 特有）
- **风险**: 中（单 worker 模式确定性崩溃 rc=0xC0000005；并行模式全绿；macOS
  arm64 ×3 全绿；**基线 1d2e3708 即 4/4 AV——早于本批全部提交**）
- **日期**: 2026-11-05
- **状态**: open（红方 bisect 取证立案；非本批引入，w2 门禁预期红挂账）

## 观测行为（实测）

`tests/coroutine/test_co_wait_chain_native_stack.al`（581e3439，2026-10-09
引入：wait 链原生栈耗尽 + 未终止调用静默丢弃守卫）：

- **Windows 主机 + `AL_CO_MN=0`（单 worker）**：**4/4 rc=0xC0000005
  （ACCESS_VIOLATION）**，输出为空（栈耗尽面的栈回溯不可写？未及任何输出）；
- Windows 主机并行轮（主/Forced-Parallel/Stress）：PASS；
- macOS arm64 release `AL_CO_MN=0` ×3：全 rc=0 PASS。

## bisect 证据（w2 实机构建）

| 锚点 | 构建 | 单 worker 直跑 |
|---|---|---|
| `1d2e3708`（批次真基线，2026-10-28）+ ea8ad8c7 编译修复 | 成功 | **4/4 AV** |
| `c00a89af`（LSP 批次后）+ ea8ad8c7/977292c5/3590ce9e 编译修复 | 成功 | **4/4 AV** |
| `3590ce9e`（本批头） | 成功 | **4/4 AV** |

（1d2e3708 裸树在 w2 缺 wingdi `GetObject` undef 编译不过——该雷由
ea8ad8c7 修复；探针构建仅叠加编译修复 hunk，无任何运行时语义差异。）

结论：AV 早于本批（#256/#257/#258、上游 GC 三笔、LSP 九笔）——本批 w2 门禁
将该测试挂预期红，不在本批修复范围。

## 根因方向（供跟进）

单 worker 形态下 wait 链的 native 栈耗尽路径在 Windows 上崩溃、无输出——
嫌疑按序：①栈耗尽哨兵在 Windows 的栈保护页/`_resetstkoflw` 交互；②wait 链
深度递归的 MSVC 帧布局差异（macOS 同深度绿）；③测试期望的静默丢弃路径在
Windows 走到了未定义分支。建议先在 w2 抓 AV 的异常地址与模块偏移（
`AL_VM_WATCHDOG=off` + WER dump 或 cdb `!analyze -v`），再对照
`581e3439` 的守卫断言面。

## 复现命令

```
# Windows 主机（<checkout> = 仓库根）
set AL_CO_MN=0
output\bin\al tests\coroutine\test_co_wait_chain_native_stack.al
# rc=-1073741819 (0xC0000005)，4/4 确定性；macOS 同命令 rc=0
```
