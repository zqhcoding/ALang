# tofix Issue #63: MakeString/MakeBytes 孤儿槽泄漏（调用范围跟踪集合收口）

- **修复**: 2026-09-15
- **对应 issue**: `issue_63_makestring_makebytes_orphan_leak_20260915.md`（低-中，VM 原生 API 资源生命周期）
- **状态**: tofix（待蓝军验收）

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/vm/module_api.cc` | `ApiMakeString`：strdup 结果登记进 `s_langSlotOwnedStrings`；`ApiMakeBytes`：`LangBytesBuffer` 同样登记。`ConvertLangSlotToVmSlot` 的 STRING/BYTES 转换分支与 `CleanupLangSlotArgs` 的 BYTES 分支补 erase（消费即「释放+注销」） |

生命周期闭环：消费（转换为 VM 槽 / 参数清理）即释放+注销；范围末
`CleanupUnconsumedArgs`（本就覆盖 throw / 错误返回 / 正常返回三种原生调用退出路径）
释放剩余登记项；`s_freedLangResources` 阻断与已转换资源的双重释放；集合语义天然
防同一槽重复入参；静态字面量手工槽不受影响（从不登记）。

## 验证记录（Linux Deepin 8C，ASan+LSan + macOS arm64）

1. 探针组 0 泄漏：`tests/fs/test_fs_errors.al`（ThrowFsErrnoError `.path`，修复前
   1×39B）、`tests/functions/test_keyword_args.al`、`tests/socket/test_hold_listener_exit.al`、
   `tests/socket/test_hold_udp_exit.al`。
2. MakeBytes 修复后 macOS 全量 `bash tests/run.sh` 0 失败；fs 三泄漏测试
   （test_fs_copy/test_fs_readBytes/test_fileobj_behavior）独立复跑过。
3. 泄漏门禁全量复跑终态：（待门禁完成后填写）。

## 关联

- 根因类与 #62 同族（MakeString 孤儿），机械修复同时覆盖 #62 的模式；#61 的
  容器句柄修复验证阶段暴露本单。
