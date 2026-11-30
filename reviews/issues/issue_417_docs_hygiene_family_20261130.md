# Issue #417: [docs·低] 文档/测试卫生家族（SPEC 计数与措辞漂移/注释指向已删接口/游离跟踪文件/测试错位/死名表）

- **分类**: 文档与测试卫生
- **风险**: 低（误导性文档与账目不一致；无运行时影响）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P5 批次）

## 家族清单

1. SPEC §22 函数指针计数 "78" vs 头实际 72（A0 后 9 删 3 增）；门控路径规则行未提 tilde 展开（票 334 引入的行为）。
2. 六处注释仍指向已删除接口：socket_adapter 两处 "(not plain CoroBlock)"、coro_types.h、module_api.cc "standard RegisterFunction machinery"、call.cc "ApiCoroBlock publication"、test_http_handler_yield_boundary.al 与 tests/ut/safepoint_pool 的 RunFunctionToCompletion 表述。
3. `reviews/issues` 历史票引述清单字段名笔误（"needs" vs 实际 "capabilities"，票 338 内）。
4. `tests/probe_stage.al`、`probe_stage_b.al`、`probe_wedge_w1/w3/w4.al`：5 个跟踪文件位于 tests/ 根，不符合 `tests/<category>/test_*.al` 布局（历史会话遗留；runner 不收集，但命名规范外）。
5. `tests/array/` 内 4 个测试实为内置 list 语义（test_list_methods_assert/minmax_typerank/slice_battery/store_oob）：应迁 tests/list/。
6. `token.cc` `_tokensStr` 缺逗号使 "InvalidStr""End" 拼接：数组比枚举少一项，`ToStr(TokenType_End)` 越界读（当前无调用方，潜伏）。
7. `method_names.h`：kSetMethods 含死名 to_list/to_string（dispatch 恰好对这两名抛错）；kStringMethods 含 rFind/rStrip/startswith/endswith（同名抛错）；漏 byteLen。
8. `tests/type_annot/test_annot_reassign_bypass.al` 缺 .expected（姊妹守卫均已带 EXIT_CODE=1）。
9. `instruction.list` TryEnter 打包注释写 `(catchPc << 20)` 实为 `<< 32`（代码一致，注释过期）。

## 修复方向

SPEC 行修正；注释更新到现行接口；probe 文件归位或删除（读内容定）；list 测试迁移；缺逗号修复；方法表清理（联动 #409）；.expected 补齐；注释修正。守卫：ToStr(End) 单测、方法表一致性断言。
