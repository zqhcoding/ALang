# Issue #417: [docs·低] 文档/测试卫生家族（SPEC 计数与措辞漂移/注释指向已删接口/游离跟踪文件/测试错位/死名表）

- **分类**: 文档与测试卫生
- **风险**: 低（误导性文档与账目不一致；无运行时影响）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-06 修复落树，P5 批次；逐项处置见文末修复记录，两个新 UT 守卫转绿）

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

## 修复记录（2026-12-06）

1. SPEC 计数与门控路径行：以编译器 record layout 实测 ABI 头为权威——73 个函数指针成员（另有 version/vm/namespaceObj/heapFrame/resumeContext/pendingErrorTypeName/pendingErrorMsg 七个非函数字段），zh/en 两份 §22 的 "78" 同步改为 73；门控路径规则行补 tilde 展开语义（操作路径与存储的规则路径两侧都先展开 `~`/`~user` 再 weakly_canonical 比较，对齐 capability.cc CanonicalizePath 的现行行为），zh/en 同步。票据立单时的 "实际 72" 为当时快照，其后策略批次增删了指针，以重测数为准。
2. 六处陈旧注释：socket_adapter 两处 "(not plain CoroBlock)" 改为现行 CoroBlockWithCleanup2；coro_types.h 删除 plain CoroBlock 分支描述（该模块 API 已不存在，原生停车一律带 cleanup 包装）；module_api.cc "standard RegisterFunction machinery" → RegisterFunctionN；call.cc "ApiCoroBlock publication" → CoroBlockWithCleanup2 publication；safepoint_pool UT 的 "module-API" 表述改为 VM 内部入口描述。甄别补充：`tests/lsp/test_http_handler_yield_boundary.al` 已迁至 `tests/http/` 且无残留表述（该子项自然消解）；扫查中另发现 vm.h RunFunctionToCompletion 声明处的 "Made public for native module API" 同为陈旧表述（ABI 头无此指针，仅内部 exec/drive 路径与 C++ 测试架使用），一并修正。
3. 票 338 现象清单的扫描输出字段名 "needs" 改为实际输出的 "capabilities"（capability_scan.cc 实证）。
4. 5 个 tests/ 根游离探针（probe_stage/probe_stage_b/probe_wedge_w1/w3/w4）删除：为终窗关闭序列楔死族（已结案）的一次性跟踪探针，楔死形态的契约守卫已在 `tests/pty/test_pty_close_inflight_read.al` 长期保留。
5. 4 个内置 list 语义测试（test_list_methods_assert/minmax_typerank/slice_battery/store_oob）从 tests/array/ 迁至 tests/list/，两类目聚焦回归通过。
6. token.cc `_tokensStr` 缺逗号修复；新增 `tests/ut/token_names/`（链接 lexer 五个 TU）：断言 null 防御、每个枚举值都有唯一非空标签（表项数 = 枚举数）、End/InvalidStr 边界标签。
7. method_names.h 建议表清理：kStringMethods 去 rFind/rStrip/startswith/endswith，kSetMethods 去 to_list/to_string；甄别发现 kListMethods/kDictMethods 的 to_string 同为仅 stub 拒收形态，一并去除（表头注释补"仅 stub 拒收名不入表"约定）。byteLen 已在表内（立单后由既有修复补齐，无需改动）。新增 `tests/ut/method_names/`：断言死名缺席 + 现行名在场（含 len/length 双别名）。
8. 甄别：`tests/type_annot/test_annot_reassign_bypass.expected` 已存在（守卫提交 d9ae50db0 即已带上，内容为 `// EXIT_CODE=1` + 消息行），该子项无待办。
9. instruction.list TryEnter 打包注释 `<< 20` → `<< 32`（与 stmt_try_io.cc 实际打包一致）。

回归：`bash tests/run.sh --only list,array --with-suites` 三轮全绿（主轮 73/73 含新 UT 与 SPEC 子套件、单 worker 39/39、强制并行 38/38）；受影响 C/C++ 文件 clang-format 23.1.1 全部通过。
