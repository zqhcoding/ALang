# Issue #247 — [fs/语义] `fs.exists("")` 返回 true（空路径被静默解析为 cwd）

- **类目**：fs / 语义
- **风险**：中（空串守卫判断失效；`fs.isDir("")`/`fs.open("", "r")` 同病）
- **日期**：2026-11-02
- **状态**: resolved（2026-11-03 蓝军验收通过：test_fs_empty_path.al 直跑绿 + 双轮套件绿；状态行 2026-11-16 审计对齐）

## 现象（实测）

```al
import fs
<: fs.exists("")     # true（预期 false）
<: fs.isDir("")      # true
f = fs.open("", "r") # 打开的是当前目录
```

SPEC §12.3.6 明确 `fs.exists("")` 返 `false`。

## 根因方向

`modules/fs/fs_adapter.cc` `ResolvePath()`（`:390-470`）：`weakly_canonical("")`
解析为当前目录，空串特判缺失。

## 修复方向

`FsExists`/`FsIsdir`/`FsIsfile`（及 `open` 路径参数）对空串直接返回
false / 抛 `ValueError`，不做 cwd 替换。
