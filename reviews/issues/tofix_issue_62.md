# tofix Issue #62: sys 模块初始化路径 strdup 泄漏（SysExecutable 中转孤儿）

- **修复**: 2026-09-15
- **对应 issue**: `issue_62_sys_init_strdup_leak_20260915.md`（低-中，原生模块资源生命周期）
- **状态**: tofix（待蓝军验收）

## 修复内容（issue 修复建议案 2：免 strdup 中转）

| 文件 | 变更 |
|---|---|
| `modules/sys/sys_adapter.cc` | 抽取 `static std::string SysExecutablePath()`（`_NSGetExecutablePath`/`GetModuleFileNameA`/`readlink` 三平台原逻辑）。`SysExecutable` 包装为 `MakeString` 槽（VM 接管所有权）返回给调用方；`SysPath` 直接消费 `std::string`，不再产生「创建后从未交给 VM」的中转槽 |

## 建议案 3 的家族审计（MakeString 孤儿面）

遍历 `modules/*/*.cc` 全部 `MakeString` 站点：其余站点全部进「转换宿主」（返回值 /
`SetAttr` / `DictPut` / `ListAppend` / `CallFunction` 参数），由
`ConvertLangSlotToVmSlot` 释放。**例外一处**：`ApiThrowTypedErrorEx` 字符串扩展属性
按值拷贝不释放原 strdup——独立成 **#63**（`issue_63_makestring_makebytes_orphan_leak_20260915.md`，
与 `ApiMakeBytes` 孤儿同单修复，根因是 MakeString/MakeBytes 未登记调用范围跟踪集合，
VM 侧机械修复覆盖整个孤儿类，含本单模式）。

## 验证记录

- **macOS**：sys 分类全过；`sys.executable`/`sys.path`/`sys.platform` 行为逐行核对。
- **Linux**（ASan+LSan）：`tests/functions/test_keyword_args.al`（`import logging`
  → sys，修复前 1×39B）→ **0 泄漏 rc=0**。
- 门禁全量终态见 `tofix_issue_63.md`。
