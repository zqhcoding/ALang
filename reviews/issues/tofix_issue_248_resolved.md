# tofix_issue_248: os.spawn 句柄 exited() 返回 int 而非 bool

- **状态**: tofix（2026-11-02 修复合入主干，待审计方验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_248_spawn_exited_bool_20261102.md`；守卫 `tests/os/test_os_spawn_edges.al` shape 7

## 定案

SPEC §12.3.9 句柄方法表声明 `exited() -> bool`，实现却返回 `MakeInt(1/0)`。
ALang 中 `1 == true` 为 false，所以 `p.exited() == true` 恒假，基于该判断的
观测/看护代码会静默走错分支（type() 断言也失败）。

## 修复

- `modules/os/os_adapter.cc` `OsSpawnExited`：`MakeInt` → `MakeBool`；
- `modules/os/os_adapter_win.cc` `OsSpawnWinExited`：同型修复（双平台一致）；
- 内部 `__exited` 标记属性保持 int（win 快路径按 `LANG_SLOT_INT` 读取，
  不属于对外契约）。

## 验证

- 守卫 shape 7：wait 前后 `type(p.exited()).name == "bool"`、
  `p.exited() == true`、`!= false` 全断言；
- `bash tests/run.sh --only os --fresh` 双轮 12/12 全绿。
