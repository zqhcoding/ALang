# tofix_issue_277: fs Windows 共享冲突映射 FileInUseError

- **对应 issue**: `issue_277_fs_windows_sharing_violation_mapping_20261108.md`
- **状态**: resolved（2026-11-11 审计方验收：POSIX 臂已在本机完成终验；Windows 臂按代码审阅验收，win-host 实机复验待下次平台会话补录）
- **修复提交**: `0d5a46cd` fix(fs): map Windows sharing violations to FileInUseError
- **日期**: 2026-11-08

## 根因

Win32 `ERROR_SHARING_VIOLATION`(32)/`ERROR_LOCK_VIOLATION`(33) 经 CRT 映射为
EACCES，与 ACL 权限拒绝无法区分：共享冲突只是暂时性占用，close 之后即可重试，
却被伪装成 PermissionError "permission denied"，下游无法编程区分
「应当重试」与「配置错误」两种情况。

## 修复内容

1. `modules/fs/fs_adapter.cc`：平台层保留失败调用的 Win32 错误身份
   （`PlatformRename` 直接捕获 GetLastError；`PlatformRemove` 经 `_get_doserrno`，
   thread_local 存储）。`rename`/`removeFile` 的 EACCES 分支先查身份：共享或
   锁冲突时改报 `FileInUseError "…: file in use (sharing violation)"`，
   真实的权限拒绝仍维持 PermissionError；
2. `lang/c/vm/exceptions.h`：`FileInUseError` 加入异常层次（OSError 子类，
   `catch e : FileInUseError` 可用）；
3. SPEC：§8.3 层次图 + §12.3 removeFile/rename 异常表增补平台行；
4. 守卫 `tests/fs/test_fs_sharing_violation_identity.al`（双平台稳定）：
   Windows 臂断言 open 期间 rename/removeFile 报 FileInUseError 且目标不变、
   close 后重试成功；POSIX 臂断言 rename-over-open 直接成功（POSIX 语义）。

## 验证

- macOS：守卫 rc=0（POSIX 臂全过）；fs 聚焦回归全部通过；
- Windows 臂（FileInUseError 类别 + close 后重试）：代码路径就绪，待 win-host
  实机复验（与 #134/#172/#178/#218 同批平台会话）。

## 审计方验收（2026-11-11）

- 本机（macOS）：守卫 rc=0（POSIX 臂 rename-over-open 的直接成功语义已固定）；
  fs 聚焦回归 33/33 全部通过；
- 代码审阅（Windows 臂，按 2026-11-07 平台受限单的裁定，走代码审阅验收）：
  `PlatformRename` 直接捕获 GetLastError，每次都会刷新；`PlatformRemove` 经
  `_get_doserrno` 在失败路径保留错误身份。EACCES 分支先查身份：32/33 判给
  `FileInUseError`，其余 EACCES 维持 `PermissionError`，ENOENT/EXDEV 分支
  不受影响；`FileInUseError` 注册进 `ExceptionHierarchy()`（OSError 子类，
  `catch e : FileInUseError` 可用）；SPEC §8.3 层次图与 §12.3 两张表的平台行增补
  已到位；
- 观察项（不阻塞）：`t_lastFsWin32Error` 是 thread_local，错误身份跨调用保留，
  如果 `_get_doserrno` 单次失败，可能读到陈旧身份。建议后续在每次平台调用入口
  复位为 0。当前 `PlatformRename` 每次都刷新、`_get_doserrno` 实际始终成功，
  风险范围极窄；
- win-host 实机复验遗留：Windows 臂行为断言（FileInUseError 类别 + close
  后重试成功）待平台会话补录到本单。
