# Issue #248 — [os/API] `os.spawn` 句柄 `exited()` 返回 int 0/1 而非 bool

- **类目**：os / 返回类型
- **风险**：中（`p.exited() == true` 恒假，因为 ALang 中 `1 == true` 为 false）
- **日期**：2026-11-02
- **状态**: resolved（2026-11-03 蓝军验收通过：test_os_spawn_edges.al 直跑绿 + ASan 轮绿；状态行 2026-11-16 审计对齐）

## 现象（实测）

```al
import os
p = os.spawn(["sh", "-c", "true"])
p.wait()
<: p.exited()            # 1（int）
<: p.exited() == true    # false —— bool 判断恒失败
```

SPEC §12.3.9 句柄方法表声明 `exited() -> bool`。对照 `pty:poll()` 返回
真 bool（`type(p.poll()).name == "bool"`）。

## 根因方向

`modules/os/os_adapter.cc:1384-1386` `OsSpawnExited` 返回 `api->MakeInt(1/0)`。
Windows 适配（`os_adapter_win.cc`）同型返回需一并核查。

## 修复方向

改为 `MakeBool`；补 `type(p.exited()).name == "bool"` 断言。
