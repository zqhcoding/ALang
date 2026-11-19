# tofix_issue_295 — 运行时模块 `module.symbol` 符号导入绑定命名空间对象 + 裸名导入不遵守同级文件优先（已闭环）

- **来源**: issue_295_import_runtime_module_symbol_binding_20261119.md
- **根因**: 两处独立缺陷——(1) 编译器 native 模块导入路径（fresh 与 cached-re-import 两个
  `emitNativeImport`）在 `isSingleSymbolImport` 时不发射 `Inst_LoadAttr`，符号部分被丢弃，
  别名绑定 `ImportNativeModule` 压栈的命名空间对象，调用点延迟抛
  `TypeError: expected callable slot, got: object`；(2) `FindModuleFile` 对
  `IsBuiltinNativeModuleName`（`gc`/`capability` 门面）在一切文件搜索之前返回哨兵路径，
  绕过 §13.1.2/§20.7.6 规定的"当前文件目录 → import 路径"的 `.al` 优先序，
  同名用户源码模块被静默遮蔽。
- **修复**: cba5b4fb —— (1) 两个 native 导入发射点在 `ImportNativeModule` 后补发
  `LoadAttr(symbolName)` 再 `StoreLocal`，与源码模块路径对齐：别名绑定符号值本身
  （§13.1.3），未知成员在 import 处抛与源码模块一致的 AttributeError（门面命名空间经
  `InitBuiltinNativeModule` 已注册真实成员，`LoadAttr` 直接命中）；(2) `FindModuleFile`
  对门面名先尝试 `.al` 搜索（同级文件优先），仅无命中时回落哨兵，跳过对其徒劳的
  `.alc`/`.so` 探测。
- **验证**: 守卫双绿（`tests/module/test_import_runtime_module_symbol.al`：
  `time.monotonicMs` 别名绑定为 function 且可调用、裸符号导入、`gc.stats` 别名
  （VM 注册成员路径）、未知成员 import 处抛错；`tests/module/test_import_sibling_shadows_runtime_module.al`：
  同级 `capability.al` 在点符号与裸名两种形式下均胜出）。聚焦回归
  `tests/run.sh --only module,module_dedup,cache,safety,native_module --with-suites`
  四轮 Overall PASS（含字节码缓存加载轮）。全量五轮运行仅 3 个与本缺陷无关的既有失败
  （`control_flow/test_forward_ref_top_level`：NameError 自 2026-09-13 起携带
  "did you mean" 建议后缀，断言为旧措辞；`graph/test_tensor`、`graph/test_graph_params`：
  在 tensor graph runtime 关闭的构建配置下崩溃）——三者均无 import 语句，
  与本次改动代码路径不可达，属既有状态非本次回归。
- **闭环**: 2026-11-19 修复会话内守卫转绿并按 §3.2.1 流程重命名为
  tofix_issue_295_resolved.md。
