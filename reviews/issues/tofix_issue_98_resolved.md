# tofix_issue_98: 生成器两处与 SPEC 的偏差

- **根因 1**: type() 的 SlotObject 分支只识别 list/set/dict/类/模块，同步原语与生成器包装对象全部落入 "object" 保底分支（SPEC 13.9.1 要求返回 "generator"，13.12 要求 "channel"，13.13 要求小写的原语名）
- **修复 1**: type() 增加 generator/chanData/mutexData/atomicData/waitData/scopeData 六个分支
- **根因 2**: 已终结的生成器重复调用 next() 时走 ThrowCoroFault（RuntimeError 包裹形态），与首次 next() 抛出的原始类形态不一致（SPEC 13.9.1："后续 next() 同样抛该异常"）
- **修复 2**: 新增 ThrowGeneratorFault：结果为 SlotException 时从 ExceptionInfo 重建原始异常，保留类、消息、extAttrs 和 panic；裸值故障沿用 faultMessage。DriveGeneratorStep 的两处抛出点改用该函数
- **验证**: tests/coroutine/test_generator_type_and_refire.al（六个类型名；首次与重复 next() 的异常类和消息逐字一致，连跑 ×3 轮；裸值故障的重复形态一致；StopIteration 重复契约）
- **验收**: 待审计方回归
