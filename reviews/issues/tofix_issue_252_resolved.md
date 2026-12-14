# tofix_issue_252: SPEC 复核小项清单（10 项归并单）逐项处置

- **状态**: tofix（2026-11-03 开发方处置：8/10 修复已合入仓库待验收；4 项转独立深挖；8 项勾销）
- **登记日期**: 2026-11-02
- **关联**: `issue_252_audit_drift_small_items_20261102.md`；守卫随各项修复一并提交

## 逐项定论

| # | 项 | 处置 | 提交 |
|---|---|---|---|
| 1 | dict 点号写静默丢失 | StoreAttr 写穿 dict entries（读路径既有语义的补全；类实例属性路径不变） | `2bc46d17`，守卫 tests/dict/test_dict_dot_write.al |
| 2 | RegexObject.subn 缺失 | 补注册（复用 DoSubstitute，返 [str, count]） | `a73e50f5` |
| 3 | Response.json() 依赖用户 import | 新增模块 API `EnsureNativeModuleLoaded`（结构体尾部追加，ABI 稳定）；装载核心从指令原样提取；cache 持一个引用使仅经包装装载的模块活到 VM 生命周期终；http Response.json() 自举 json | `a73e50f5`，守卫 tests/http/test_http_response_json_no_import.al |
| 4 | `>:` 引号分支主路径失效 | 转独立深挖。引号分支只是表层现象：管道 stdin 场景下，typed 读入预声明变量连普通 int 都不生效（行已被读入并解析，非法输入照常报错，但写入结果不可见）。嫌疑在 InstStdCin slot 解析与字节码 pass 的交互。随 stdin 路径专项（#24 同族）一并处理 | 文末复核节（7567a988） |
| 5 | bytes ignore 实为 replace | DecodeUtf8Bytes 增加 errors 参数（0 replace/1 strict/2 ignore），ignore 丢字节 | `d2b626c3`，守卫 tests/codec/test_bytes_decode_modes.al |
| 6 | signal 文案 EnableSignals | 改 enableSignals（实际 API 名） | dfc7d259 |
| 7 | 重复 kwarg warning 前缀 | error 前缀（行为不变） | dfc7d259，守卫 tests/functions/test_dup_kwarg_error_prefix.al |
| 8 | 命名函数字面量进实参表 | 勾销（SPEC 已固化该文法限制，无实现动作） | — |
| 9 | array linspace/ndarray/eye 错误类 | 参数错误一律 TypeError（ndarray/eye 缺参、linspace 非法 count） | dfc7d259，守卫 tests/array/test_array_signal_contracts.al |
| 10 | http timeout 非数值静默默认 | 类型检查（void 保持默认；其余引导性 TypeError，verb 入文案） | a872bbfc，守卫 tests/http/test_http_timeout_type.al |

## 验证

- 每项独立守卫 + 所在类别聚焦套件全绿（dict/codec/http/re/array/functions/signal）；
- item 3 装载重构经二分验证（提取本身无害，所有权链修正后全绿），
  cache 持引用语义使仅经包装装载的模块活到 VM 生命周期终。
