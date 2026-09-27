# tofix Issue #88: [设计评审] `open` 列于 §18.6 内建函数表却需先 import fs

- **定案与修复**: 2026-09-27（Owner 定案：不做别名，只保留 `import fs` + `fs.open(...)`）
- **对应 issue**: `issue_88_design_open_builtin_import_paradox_20260923.md`
- **状态**: tofix（待蓝军验收）

## 定案

采用 issue 修订提案的**方案 (b) 移出内建**：`open` 不再是内建别名，文件
打开统一 `import fs` 后使用 `fs.open(...)`（Go 式一致性，消除"两头不靠"）。

## 修复实现

1. **调用即引导**：编译器符号池保留 `open` 为**索引占位**
   （`VM::InstLoadIntrin` 以符号池下标 switch `IntrinsicType` 枚举——
   移除池项会使后续全部内建错位，实测 `format` 被解析成 `bool`；占位
   方案同时保持 kCacheVersion=1 下既有 .alc 兼容）。调用分派改为抛
   引导性 `NameError`：`open() is not a builtin; import fs and use
   fs.open(...)`。
2. **SPEC §18.6**：概述行删除 `open()` 例外注记、补「文件打开不设内建
   别名」说明；I/O 表与内建函数表删除 `open` 行。
3. **fs.open 路径不变**：`fs.open` 返回的 FileObj 契约与既有测试全数
   保留。

## 守卫同步（tofix 流程内）

`tests/builtin/test_builtin_new_interfaces.al` Test 20 由裸 `open` 别名
用法改写为 `fs.open` 正用 + 裸 `open()` 引导性 NameError 断言。

## 验证记录（红方）

- fs.open 读写删往返正常；裸 `open("/tmp/...")` 抛引导性 NameError。
- 全量套件 1012/1012 + SPEC 379/379 双轮全绿（含 ut/http_serve 的
  HttpHvServeQueue 新签名适配）。
