# tofix_issue_159 — float(str) 下溢误拒

- **修复提交**: 98a2d704
- **根因**: IEEE 下溢（1e-400 可表示为 0.0）被当非法输入抛 ValueError
- **修复**: strtod 重解析判 errno：下溢→0.0、次正规原值、上溢保留 ValueError
- **红方验证**: 守卫 test_float_str_underflow_reject 转绿；SPEC §18.6 同步
- **蓝军验收（2026-10-10）**: 守卫 ×2 轮 + 边界探针（1e-400→0、5e-324 保真、1e309 ValueError）
