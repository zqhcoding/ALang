# tofix_issue_132 — 属性名与导入模块同名后，模块引用被编译为幻影局部槽位（编译器作用域/名字解析）

- 根因:
  函数级符号池（`code.symbols`/`symbolIndex`）同时充当两个角色：既是局部槽位表，又是 `LoadAttr`/`StoreAttr`
  操作数名池。函数体内 `obj.style` 属性读会把属性名 `style` 经 `AddSymbol` 注册进当前函数符号池；
  此后名字解析在"当前作用域命中"分支直接发射 `LoadLocal`——指向一个从未被写入的帧槽位（幻影局部）。
  运行期读到调用帧残留值：为 str 时报 `TypeError: expected object slot for LoadAttr`，为对象时则静默
  错绑。顶层不受影响（模块级 `style` 是真实导入绑定）。既有代码已在 scope-chain 捕获路径用
  `localDeclNames` 守卫同类污染（真实局部才可捕获），但当前作用域的四条实体解析路径与裸名读取
  漏了同样的守卫。
- 修复:
  - 新增 `Compiler::FindRealLocalIndex`：仅当池内符号是本作用域真实声明（形参/赋值目标/for-in 元素/
    catch 绑定/import/嵌套声明/this，即 `localDeclNames`）才返回槽位索引，属性名占位一律视为未命中。
  - 四处模块/对象实体解析改走该守卫：属性写目标三级解析第 1 级（CompileAssign）、跨模块类实例化
    `mod.Class(...)`、模块命名空间函数调用 `mod.func(...)`、通用 `obj.method(...)`（原类属性名特判块
    被该守卫完全覆盖，已删除）。未命中即按原顺序落回 FindGlobalSymbolIndex——`import style` 的绑定
    在模块池，LoadGlobal 命中命名空间对象。
  - CompileName 裸名读取增加模块绑定守卫（phantomModuleRef）：函数作用域内、非真实局部、且名字在
    `importedNamespaceToModule_` 中注册时跳过 LoadLocal，落回 scope-chain/LoadGlobal。仅限模块绑定名，
    不触碰"先引用后赋值"的 LoadName 延迟解析设计（该设计后续的读取依赖非 localDeclNames 的池条目，
    走 LoadLocal 再经 FindLoadedName 回落）。
- 验证（Windows x64 release）:
  - 最小复现 min.al：`fn: THREW ...LoadAttr, got: str` → `fn: no throw`（顶层对照行为不变）；
    narrow2.al 五变体（属性读 + 类实例化 kw/无 kw、内联拼接、bottom kw）A–E 全部 ok。
  - 新增守卫测试 `tests/module/test_module_name_attr_collision_scope.al` +
    夹具 `tests/module/style.al`（类实例化 / kw 实例化 / 模块函数调用 / 裸名绑定四形状 + 顶层对照）。
  - 聚焦回归 module / class / class/cross_module_import / functions / exception：196 × 2 轮全部通过。
  - 全量套件 3 轮：单 worker 轮 1041/1041、stress 轮 208/208 全部通过；并行轮 1054/1055，唯一失败
    `gc/test_co_reuse.al` 是调度敏感的 flake（间歇性不稳定用例，跨轮不一致标记，standalone 复跑
    5/5 通过，与编译器改动无关）。
- 状态: resolved（2026-10-05）
