# tofix_issue_582 — VM 卸载原生模块时以错误类型 delete API 结构

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-29 开发方立单并修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_582_vm_native_api_delete_type_mismatch_20261229.md`

## 修复记录

修复内容、根因与开发方验证记录见发现单的“修复方向（已实施）”与“验证”两节；开发方没有单独建立修复单，本文件由审计方按发现单内容补建。

## 审计方验收记录（2026-12-30）

代码审读通过：`lang/c/vm/vm.cc` 的两处释放点与 `EmergencyReleaseAll` 均经 `ModuleApiState::From` 还原拥有者类型后释放，与 `new ModuleApiState` 配对。本单的缺陷面只在 Windows ASan 构建上可见，ASan 构建需要 #583 修复后才能在 Windows 构建主机上进行；macOS ASan 构建下导入原生模块的守卫（`tests/native_module/`）通过，无 new-delete-type-mismatch 报告。
