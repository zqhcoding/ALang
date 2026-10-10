# tofix_issue_158 — int(str) 溢出环绕

- **修复提交**: 050efd89
- **根因**: ParseInt64Literal uint64 回退路径使 INT64_MAX+1 环绕为 INT64_MIN
- **修复**: std::stoll 直读 + strtol ERANGE 语义，任何进制统一 ValueError
- **红方验证**: 守卫 test_int_str_int64_wrap 转绿；SPEC §18.6 两处同步
- **蓝军验收（2026-10-10）**: 守卫 ×2 轮 + 边界探针（MAX+1 与 0xFFFFFFFFFFFFFFFF 抛 ValueError，MAX 与 0x7FFFFFFFFFFFFFFF 正常）
