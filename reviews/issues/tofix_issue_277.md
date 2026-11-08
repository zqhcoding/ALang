# tofix_issue_277 — fs Windows 共享冲突映射 FileInUseError

- **对应 issue**: `issue_277_fs_windows_sharing_violation_mapping_20261108.md`
- **状态**: tofix（代码落树；Windows 实机终验待 win-host 会话）
- **修复提交**: `0d5a46cd` fix(fs): map Windows sharing violations to FileInUseError
- **日期**: 2026-11-08

## 根因

Win32 `ERROR_SHARING_VIOLATION`(32)/`ERROR_LOCK_VIOLATION`(33) 经 CRT 映射为
EACCES，与 ACL 权限拒绝同槽——共享冲突（暂时性占用，close 后可重试）被伪装
成 PermissionError "permission denied"，下游无法编程区分「重试」与「配置错」。

## 修复内容

1. `modules/fs/fs_adapter.cc`：平台层保留失败调用的 Win32 错误身份
   （`PlatformRename` 直捕 GetLastError；`PlatformRemove` 经 `_get_doserrno`，
   thread_local 存储）——`rename`/`removeFile` 的 EACCES 分支先查身份：共享/
   锁冲突 → `FileInUseError "…: file in use (sharing violation)"`，真实拒绝
   维持 PermissionError；
2. `lang/c/vm/exceptions.h`：`FileInUseError` 加入异常层次（OSError 子类，
   `catch e : FileInUseError` 可用）；
3. SPEC：§8.3 层次图 + §12.3 removeFile/rename 异常表增补平台行；
4. 守卫 `tests/fs/test_fs_sharing_violation_identity.al`（双平台稳定）：
   Windows 臂断言 open 期间 rename/removeFile 报 FileInUseError 且目标不变、
   close 后重试成功；POSIX 臂断言 rename-over-open 直接成功（POSIX 语义）。

## 验证

- macOS：守卫 rc=0（POSIX 臂全过）；fs 聚焦回归绿；
- Windows 臂（FileInUseError 类别 + close 后重试）：代码路径就绪，待 win-host
  实机复验（与 #134/#172/#178/#218 同批平台会话）。
