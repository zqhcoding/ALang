# tofix_issue_130: ThrowCoroFault 丢 value/extAttrs

- **修复提交**: 见本工单内 faultExtAttrs 记录
- **根因**: 故障投递时丢弃 value/extAttrs，sys.exit(7) 经 .result 观察时 .code 丢失
- **修复**: faultExtAttrs 落帧 + ThrowCoroFault 重建 extAttrs
- **开发方验证**: 看护 test_co_fault_result_typed_attrs 连跑 3 轮全部通过
- **审计方验收（2026-10-10）**: 守卫 ×3 模式，全量套件全部通过
