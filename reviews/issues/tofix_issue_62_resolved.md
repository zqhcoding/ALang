# tofix Issue #62 resolved: sys 模块初始化路径 strdup 泄漏（SysExecutable 中转孤儿）

- **开发方修复**: 2026-09-15
- **对应 issue**: `issue_62_sys_init_strdup_leak_20260915.md`（低-中，原生模块资源生命周期）
- **状态**: resolved（2026-09-16 审计方验收通过）

## 修复内容（issue 修复建议案 2：免 strdup 中转）

| 文件 | 变更 |
|---|---|
| `modules/sys/sys_adapter.cc` | 抽取 `static std::string SysExecutablePath()`（`_NSGetExecutablePath`/`GetModuleFileNameA`/`readlink` 三平台原逻辑）。`SysExecutable` 包装为 `MakeString` 槽（VM 接管所有权）返回给调用方；`SysPath` 直接消费 `std::string`，不再产生「创建后从未交给 VM」的中转槽 |

## 建议案 3 的同类站点审计（MakeString 未交接的孤儿）

遍历 `modules/*/*.cc` 全部 `MakeString` 站点：其余站点全部进「转换宿主」（返回值 /
`SetAttr` / `DictPut` / `ListAppend` / `CallFunction` 参数），由
`ConvertLangSlotToVmSlot` 释放。**例外一处**：`ApiThrowTypedErrorEx` 字符串扩展属性
按值拷贝不释放原 strdup——独立成 **#63**（`issue_63_makestring_makebytes_orphan_leak_20260915.md`，
与 `ApiMakeBytes` 孤儿同单修复，根因是 MakeString/MakeBytes 未登记调用范围跟踪集合，
VM 侧机械修复覆盖整个孤儿类，含本单模式）。

## 开发方验证记录

- **macOS**：sys 分类全过；`sys.executable`/`sys.path`/`sys.platform` 行为逐行核对。
- **Linux**（ASan+LSan）：`tests/functions/test_keyword_args.al`（`import logging`
  → sys，修复前 1×39B）→ **0 泄漏 rc=0**。
- 门禁全量终态见 `tofix_issue_63.md`。

## 审计方验收（2026-09-16）

1. **代码审核通过**：`SysExecutablePath()` 返回 `std::string`（纯 C++ 值，三平台分支原逻辑平移）；`SysPath` 不再经过 MakeString，`SysExecutable` 以 owned MakeString 包装返回——「不交给 VM 的值不过 MakeString」纪律的本单实例。
2. **行为验证**：macOS release 全量 **845/845 + SPEC 357/357，0 失败**；`import sys` 直/间接（经 logging）触发场景在泄漏门禁下 0 泄漏（门禁终态数据见 `tofix_issue_63.md`）。
3. **纪律契约化**：所有权规则写入 SPEC §21.6 与 AGENTS.md（`cf4f4ddc`），后续模块作者可循。
4. 修复提交：`1b4c5dcb`（历史重写前为 `f82351a7`）。
