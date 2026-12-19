# tofix_issue_478_resolved — JSON 解码与 JSONC 编辑共用互斥解析入口，错误偏移取自该次解析的返回位置

- **对应缺陷单**: `reviews/issues/issue_478_json_parse_global_error_race_20261213.md`
- **验收**: 2026-12-19 审计方验收通过，转 resolved

## 根因与修复（开发方 2026-12-16）

json.parse 与 JSONC 编辑共用互斥解析入口，错误偏移改为取自该次解析的返回位置，不再读进程级全局错误状态；并发解析不再互相覆盖错误位置。

## 验收记录（审计方，macOS arm64 TSan 构建）

- `tests/coroutine/test_co_module_race_family.al`（json.parse 并发形状所在守卫）在 TSan 构建、`AL_CO_MN=2` 下 4/4 通过，零 ThreadSanitizer 报告。
- `--only json` 类目聚焦回归（release 构建双轮）无失败。

## 结论

TSan 复验维度通过，守卫全绿，转 resolved。
