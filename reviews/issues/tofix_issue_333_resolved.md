# tofix_issue_333: fs.open 的 mode 能力分类

- **状态**: resolved（2026-12-07 审计方验收：守卫 test_capability_fs_open_write.al 直跑 PASS）
- **根因**: `lang/c/vm/capability.cc` 的 `GateNativeCallStr` 把 `open` 放进读族，
  一律按 `CheckFsPath(path, false)`（`fs.read`）检查。`fs.open` 支持全部 fopen 写模式，
  只持 `fs.read` 授权的门控运行可以打开写句柄，再经 `fh.write` 写入任意可读路径，
  `fs.write` 门控被完整绕过。
- **修复**（`lang/c/vm/capability.cc:531`）:
  - 从读族移除 `open`，改为按 mode 分类：
    - mode 含 `w`/`a`/`x`/`+`：强制 `CheckFsPath(path, true)`（`fs.write`）。
    - mode 含 `r` 或 `+`：追加 `CheckFsPath(path, false)`（`fs.read`）。
  - 授权在打开时完成；句柄方法不再单独检查。
  - `SPEC_zh.md` §16.7 `fs.open` 与 §20.3 能力表同步；`SPEC_en.md` 本次补齐对应行。
- **守卫**:
  - `tests/SPEC/20_governance/3_capability_gates/test_capability_fs_open_write.al`
    （持 `fs.read` 打开 `w` 模式必须抛 `CapabilityError`）。
- **验证**:
  - 守卫直跑 rc=0。
  - `bash tests/run.sh --fresh --only fs,cli`：fs 34/34 全过，cli 仅三张既有 RED 守卫
    失败，与本单无关。
- **残留项（不在本单范围）**: 句柄方法 `fh.write`/`fh.writeBytes`/`fh.truncate`
  不计入 `--max-fs-bytes` 配额。对象方法没有 `NativeFuncExt` 能力元数据，配额当前是
  量级控制；open 时的 `fs.write` 授权仍是安全边界。若需要精确配额，另立单给对象方法
  补元数据并在句柄派发路径累计字节。
- **验收门槛**: 能力门控矩阵中 `fs.open` 的读/写模式臂全部按上述分类判定；
  既有读写族守卫无回归。
