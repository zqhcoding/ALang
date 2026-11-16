# Issue #249 — [os/平台] `os.popen`/`os.popenBytes` 的 `rb`/`wb` 模式在 POSIX 上启动失败

- **类目**：os / 跨平台
- **风险**：中（SPEC 声明支持四种模式，POSIX 实测两种直接抛 ProcessError）
- **日期**：2026-11-02
- **状态**: resolved（2026-11-03 蓝军验收通过：test_os_popen_modes.al 直跑绿 + 双轮套件绿；状态行 2026-11-16 审计对齐）

## 现象（实测）

```al
import os
os.popenBytes("printf a", "rb")   # ProcessError: popenBytes: failed to spawn command
os.popen("echo hi", "wb")         # ProcessError（同样失败）
# "r" / "w" 正常
```

## 根因方向

`modules/os/os_adapter.cc:100-106` 校验放行四种模式后，`:350/:363`（同步）
与异步 worker 将模式串**原样**传给 POSIX `popen(3)`——macOS/POSIX 的
`popen` 拒绝 `b` 修饰符。Windows `_wpopen` 行为需另测。

## 修复方向

进入 `popen(3)` 前规范化模式（`rb`→`r`、`wb`→`w`，Windows 侧相应处理），
或在 POSIX 上显式拒绝 `b` 并把 SPEC 收窄为 r/w。二选一后同步 SPEC。
