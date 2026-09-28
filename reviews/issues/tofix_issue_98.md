# tofix_issue_98 — 生成器两处 SPEC 偏差

- **根因 1**: type() 的 SlotObject 分支只识别 list/set/dict/类/模块，同步原语与生成器包装对象全部落入 "object" 兜底（SPEC 13.9.1 要求 "generator"、13.12 要求 "channel"、13.13 小写原语）
- **修复 1**: type() 增加 generator/chanData/mutexData/atomicData/waitData/scopeData 六分支
- **根因 2**: 终态生成器重复 next() 走 ThrowCoroFault（RuntimeError 包裹形态），与首次 next() 的原始类形态不一致（SPEC 13.9.1 "后续 next() 同样抛该异常"）
- **修复 2**: 新增 ThrowGeneratorFault——SlotException 结果从 ExceptionInfo 重建原始异常（类/消息/extAttrs/panic 保留），裸值故障沿用 faultMessage；DriveGeneratorStep 两处改用
- **验证**: tests/coroutine/test_generator_type_and_refire.al（六个类型名 + 首次/重复 next() 类与消息逐字一致 ×3 轮 + 裸值故障重复形态一致 + StopIteration 重复契约）
- **验收**: 待蓝军回归
