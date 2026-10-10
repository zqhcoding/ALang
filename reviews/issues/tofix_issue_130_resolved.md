# tofix_issue_130 — ThrowCoroFault 丢 value/extAttrs

- **修复提交**: 见单内 faultExtAttrs
- **根因**: 故障投递丢弃 value/extAttrs，sys.exit(7) 经 .result 观察 .code 丢失
- **修复**: faultExtAttrs 落帧 + ThrowCoroFault 重建 extAttrs
- **红方验证**: 看护 test_co_fault_result_typed_attrs ×3 轮绿
- **蓝军验收（2026-10-10）**: 守卫 ×3 模式 + 全量套件绿
