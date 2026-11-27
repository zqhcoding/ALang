# tofix_issue_82: 反射四个内建函数绕过私有成员保护

- **来源**: issue_82_reflection_private_bypass_20260923.md
- **根因**: getattr/setattr/hasattr/vars/dir 直达 FindObjectAttr/SetObjectAttr，无 CheckPrivateAccess
- **修复**: 反射内建统一过 CheckPrivateAccess（IsInternalObjectAccess 唯一允许表；vars/dir 剔除私有名）（0d1b50d6）
- **验证**: tests/module/test_reflection_private_bypass.al 通过（getattr/setattr/类实例四态拒绝）
- **验收**: 2026-09-27 审计方验收通过，按 §3.2.1 流程重命名为 tofix_issue_82_resolved.md 归档完成。
