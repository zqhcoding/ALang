# Issue #277: [modules/fs/Windows/低] 共享冲突（ERROR_SHARING_VIOLATION）被 errno 映射为 PermissionError，与真实权限错误不可区分

- 分类: modules/fs（Windows errno 映射层）。这是一个错误分类缺陷。
- 风险: 低。功能行为本身正确（Windows 文件占用语义，非缺陷）。问题在错误身份混淆："文件被占用"是暂时性状态，close 后可重试；"ACL 权限不足"是配置问题。两种失败需要不同处置，但下游拿到的是同一个 PermissionError，且 message 均为 "permission denied"，无法编程区分。
- 日期: 2026-11-08
- 状态: resolved（2026-11-25 Windows 实机验收）。rename 与 removeFile 的 EACCES 失败点补一次独占
  CreateFileW 身份探测（不带 share 位打开目标）：命中 SHARING/LOCK_VIOLATION 即改写
  identity 记录，调用方既有判定随之归入 FileInUseError；真实 ACL 拒绝维持
  PermissionError。实机验收：`tests/fs/test_fs_sharing_violation_identity.al`
  在 Windows 主机三轮全部通过，fs 类目 34/34 再 ×3 轮全部通过（f0c3984f0）。

## 现象（Windows 11 实测）

```al
import fs
fs.writeBytes("D:/tmp/target.txt", "v1".bytes())
h = fs.open("D:/tmp/target.txt", "r")          # 长持句柄
fs.writeBytes("D:/tmp/tmp.txt", "v2".bytes())
try {
    fs.rename("D:/tmp/tmp.txt", "D:/tmp/target.txt")   # Win32: ERROR_SHARING_VIOLATION(32)
} catch e {
    print(type(e).name + ": " + e.message)
    # PermissionError: rename: permission denied
}
try {
    fs.removeFile("D:/tmp/target.txt")                  # Win32: 同上
} catch e {
    print(type(e).name + ": " + e.message)
    # PermissionError: removeFile: permission denied
}
h.close()
fs.rename("D:/tmp/tmp.txt", "D:/tmp/target.txt")   # ok（close 后恢复）
```

同脚本 macOS：`rename-over-open ok`（POSIX 允许替换打开中的文件）。行为差异本身
是平台标准语义；缺陷仅在错误类别映射。

## 根因

Win32 的 `ERROR_SHARING_VIOLATION` (32) / `ERROR_LOCK_VIOLATION` (33) 在
modules/fs 的 Windows errno 映射层与 `ERROR_ACCESS_DENIED`(5) 一道落入
EACCES → PermissionError 分支。三者语义不同：共享冲突是暂时性的资源占用
（占用句柄 close 即解除，可重试）；access denied 才是权限/ACL 配置问题。
当前 message 一律 "permission denied"，把占用伪装成了权限问题。

## 提案

映射层区分三类错误身份（优先级从低到高）：

1. 最小改：共享/锁冲突的 message 改为可辨认文案（如
   `"rename: file in use (sharing violation)"`），类别可仍归 PermissionError；
2. 建议：引入独立类别（OSError 子类，如 `FileInUseError`，或复用
   `OSError` + message 携带 win32 错误身份），下游按类别决定重试（占用）
   或报配置错（权限）；
3. 配套：SPEC fs 章节错误分类表补 Windows 平台行。

下游受益点：AUI 的 bigfile save（大文件保存）轮换（rename 覆盖可能撞占用）、日志轮转、
临时文件清理等"占用可重试"路径可以不再静默丢弃错误。

## 回归守卫

上例三段断言（open 期间 rename/remove 的错误类别断言 + close 后 rename ok）
可以在 `tests/fs/` 写成一个用例；POSIX 上 open 期间 rename 直接成功，无需条件
跳过（断言写为"成功或共享冲突类别"即可双平台稳定）。

## 2026-11-20 重开节（Windows 实机门禁，审计方）

实机断言（`output\bin\al tests\fs\test_fs_sharing_violation_identity.al`）：

```text
test_fs_sharing_violation_identity.al:42: AssertionError: rename over an
open file raised an unrelated error: rename: permission denied
```

- Windows 主机聚焦套件三轮全部失败，是稳定失败集成员；
- 根因方向：`PlatformRename` 走 `MoveFileExW(MOVEFILE_REPLACE_EXISTING)`，
  目标被 `fs.open` 句柄持有时 Win32 返回 ERROR_ACCESS_DENIED (5) 而非
  ERROR_SHARING_VIOLATION (32)。`fs_adapter.cc:240` 把 5 归入 EACCES 后，
  `FsLastWin32SharingViolation()`（只认 32/33）判定不成立，进入 PermissionError
  分支。identity 捕获本身在场（`t_lastFsWin32Error = wErr`），问题在于 Win32
  对「rename 覆写被占用目标」给出的错误身份与 remove 路径不同。
- 修复方向：rename 的 EACCES 分支在 FileInUseError 判定前补一次身份探测，
  即对目标 `CreateFileW` 独占打开（不含 share 位）：命中
  ERROR_SHARING_VIOLATION 说明目标确被持有，归入 FileInUseError；否则维持
  PermissionError（保真 ACL 拒绝语义）。或 MoveFileExW 前先探测目标占用。
- 教训记录：平台受限单以"代码审阅"作验收，这种做法在实机门禁下不可靠。
  Windows 错误身份一族问题（#261/#277/#283 的 pty 分支）应以实机断言为验收门槛。
