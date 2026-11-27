# tofix_issue_159: float(str) 下溢误拒

- **修复提交**: 98a2d704
- **根因**: IEEE 的下溢（1e-400 可以表示为 0.0）被当成非法输入，抛出 ValueError
- **修复**: strtod 重新解析后判断 errno：下溢返回 0.0，次正规返回原值，上溢仍然抛 ValueError
- **开发方验证**: 守卫 test_float_str_underflow_reject 转为通过；SPEC §18.6 同步更新
- **审计方验收（2026-10-10）**: 守卫跑 2 轮，另加边界探针（1e-400 返回 0、5e-324 保真、1e309 抛 ValueError）
