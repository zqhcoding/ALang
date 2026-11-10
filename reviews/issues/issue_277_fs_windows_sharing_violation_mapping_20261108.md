# Issue #277 — [modules/fs/Windows/低] 共享冲突（ERROR_SHARING_VIOLATION）被 errno 映射为 PermissionError，与真实权限错误不可区分

- **分类**: modules/fs（Windows errno 映射层）——错误分类缺陷
- **风险**: **低**：功能行为本身正确（Windows 文件占用语义，非缺陷）；问题在错误身份混淆——"文件被占用"（暂时性，close 后可重试）与"ACL 权限不足"（配置性）两种需要不同处置的失败，下游拿到的是同一个 PermissionError 且 message 均为 "permission denied"，无法编程区分
- **日期**: 2026-11-08
- **状态**: **resolved（2026-11-11 蓝军验收：POSIX 臂本机终验 + Windows 臂按代码审阅验收；win-host 实机断言补录遗留）**——`0d5a46cd` FileInUseError 映射，见 tofix_issue_277_resolved.md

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
EACCES → PermissionError 分支。三者语义不同：共享冲突是**暂时性资源占用**
（占用句柄 close 即解除，可重试）；access denied 才是**权限/ACL 配置**问题。
当前 message 一律 "permission denied"，把占用伪装成了权限问题。

## 提案

映射层区分三类错误身份（优先级从低到高）：

1. **最小改**：共享/锁冲突的 message 改为可辨认文案（如
   `"rename: file in use (sharing violation)"`），类别可仍归 PermissionError；
2. **建议**：引入独立类别（OSError 子类，如 `FileInUseError`，或复用
   `OSError` + message 携带 win32 错误身份），下游按类别决定重试（占用）
   或报配置错（权限）；
3. **配套**：SPEC fs 章节错误分类表补 Windows 平台行。

下游受益点：AUI 的 bigfile save 轮换（rename 覆盖可能撞占用）、日志轮转、
临时文件清理等"占用可重试"路径可停止吞错。

## 回归守卫

上例三段断言（open 期间 rename/remove 的错误类别断言 + close 后 rename ok）
可在 `tests/fs/` 落一个用例；POSIX 上 open 期间 rename 直接成功，无需条件
跳过（断言写为"成功或共享冲突类别"即可双平台稳定）。
