# tofix_issue_249 — os.popen/os.popenBytes 的 rb/wb 模式在 POSIX 启动失败

- **状态**: tofix（2026-11-02 修复已提交，待蓝军验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_249_popen_binary_mode_posix_20261102.md`；守卫 `tests/os/test_os_popen_modes.al`
- **定案依据**: 用户决策，参考主流实现。POSIX `popen(3)` 规范只接受 `r`/`w`；
  CPython `os.popen` 源码 `if mode not in ("r", "w"): raise ValueError`（全平台
  一致）；Go/Node 的进程管道没有模式串，底层传的就是字节。

## 定案

模式白名单放行了 `"rb"`/`"wb"`，但 POSIX `popen(3)` 拒绝 `b` 修饰符。
`os.popenBytes("printf a", "rb")` 在校验层放行后，在底层 spawn 处失败，
报出误导性的 `ProcessError: failed to spawn command`。管道本就按字节传输，
`b` 修饰符没有意义；二进制通道已由 `popenBytes` 承担。

## 修复

`modules/os/os_adapter.cc`（POSIX/Windows 共用同一校验层）：

- `IsValidPopenMode` 收窄为 `"r"`/`"w"`；
- `popen`/`popenBytes` 两处调用点都报引导性 ValueError：popen 提示
  "pipes are byte channels; use popenBytes for bytes"，popenBytes 提示
  "already a byte channel, no b modifier"。失败发生在入口校验而不是
  底层 spawn，双平台行为统一；
- SPEC §12.3.9 的模式行同步收窄，并注明先例（popen(3)/CPython）。

## 验证

- 守卫：`popen`/`popenBytes` × `rb`/`wb`/`rt`/`x` 全部命中引导性错误；
  `"r"`/`"w"` 正常路径不回归；
- `bash tests/run.sh --only os --fresh` 双轮 13 用例全部通过。
