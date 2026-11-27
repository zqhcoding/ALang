# tofix_issue_158: int(str) 溢出环绕

- **修复提交**: 050efd89
- **根因**: ParseInt64Literal 的 uint64 回退路径让 INT64_MAX+1 环绕成 INT64_MIN
- **修复**: 直接用 std::stoll 读取，并按 strtol 的 ERANGE 语义处理；任何进制都统一抛 ValueError
- **开发方验证**: 守卫 test_int_str_int64_wrap 转为通过；SPEC §18.6 两处同步更新
- **审计方验收（2026-10-10）**: 守卫用例连跑 2 轮，另加边界探针（INT64_MAX+1 与 0xFFFFFFFFFFFFFFFF 抛 ValueError，INT64_MAX 与 0x7FFFFFFFFFFFFFFF 正常返回）
