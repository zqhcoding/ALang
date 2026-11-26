# Issue #313 — [编译器/VM/高] 跨模块继承时，非字面量属性初始化器在实例化单元解析父单元符号（静默错绑或越界崩溃）

- **分类**: 编译器（类继承指令段拷贝）/ VM（类初始化执行）
- **风险**: 高。触发即产生静默错误数据：基类字段被绑定成无关符号的对象。FA/TIDE
  菜单路径上出现连锁失败（FA 11 项、TIDE 13 项）。下游 AUI 的
  `itemPitch = AU_PER_CELL_H` 是典型触发形状
- **日期**: 2026-11-23
- **状态**: resolved（2026-11-23 同会话修复并验证：跨模块非字面量初始化器改发
  `Inst_InheritAttrInit` 标记，实例化时在声明祖先的定义模块上下文求值。原始复现
  `got class` → PASS；class/cross_module_import/module/SPEC 全套聚焦轮全部通过，
  C++ UT / GC Memory / Cache 一致性套件通过。修复档案
  `tofix_issue_313_resolved.md`）

## 现象（实测）

跨模块继承（父类定义在被导入模块中）时，父类的非字面量属性初始化器（如
`pitch = K`，`K` 为 `import mod.K as K` 导入的模块级符号）在子类实例化时被
解析到子类单元的模块符号表上：

- 偏移落在子类单元符号表范围内时静默错绑：属性值变成该偏移上的无关符号
  （实测绑到了类对象，`type(v).name == "class"` 而非 `"int"`）；
- 偏移超出子类单元符号表时崩溃：
  `[AL3001] IndexError: global symbol offset out of bounds: <n>`。

同单元继承、字面量/容器初始化器（常量补丁路径）不受影响。

复现：`tests/class/cross_module_import/test_class_inherit_import_attr.al`
（提交 7e755d443，修复前实测 AssertionError `expected int 42, got class`）；
越界形状守卫 `test_class_inherit_import_attr_oob.al`；传递链守卫
`test_class_inherit_import_attr_chain.al`（同单元中间类）、
`test_class_inherit_import_attr_midchain.al`（连续两跳跨模块）。

## 根因

编译器把父类非字面量初始化器的指令段拷贝进子类类字节码
（`lang/c/compiler/stmt_class.cc` 原 `default: break;  // Stack-only or globally
indexed: copy verbatim` 分支）：

1. 段内 `Inst_LoadGlobal` 原样保留父单元的模块符号表偏移（重映射 switch 只
   处理 `LoadConst` 与 `LoadLocal/StoreLocal` 的按名重映射）；
2. 实例化时 `InstNewObject` 以子类的定义模块压入类初始化帧（`class_ops.cc`），
   `InstLoadGlobal` 用该偏移查
   `codes_[frame->moduleObject->classCodeIndex].symbols`（`load_store.cc`），即
   子类单元的符号表。结果是名字错位（静默错绑）或偏移越界（落到 legacy 路径抛
   IndexError）；
3. 同理，段内 pc 绝对跳转目标在拷贝后也会错位。这是同一拷贝机制的潜在伴生缺陷，
   跨模块路径随本修复一并消除；同单元拷贝路径维持原状。

规范要求（`SPEC_zh.md` 属性初始化器继承规则，跨模块继承段）：
"子类实例化时按父模块语义求值"。

## 修复

- 编译器（`stmt_class.cc`）：跨模块来源不再拷贝指令段，改发
  `Inst_InheritAttrInit` 标记（操作数 = 本类属性符号索引）+ `StoreLocal`；
  模块局部代码引用（`DefineFunc/DefineClass/NewObject/CallDirect/…`）维持编译期
  明确报错拒绝不变。同单元拷贝路径保留，并在按名重映射组中加入标记 case，
  使同单元中间类自身的跨模块继承可以随链携带。
- VM（`class_ops.cc` 新增 `InstInheritAttrInit`）：按 MRO（method resolution
  order，方法决议顺序；DFS 从左到右、菱形去重）走基类链，找到声明祖先类字节码中
  该属性的真实 init 段。带标记的组视为"亦为继承所得"，继续上行查找。该段在祖先帧
  与祖先定义模块上下文中限定区间执行，结果经类初始化帧操作数栈写回属性槽。
- 缓存：`CompilerBuildId` 哈希 opcode 表，新指令使全部旧缓存（含旧拷贝段字节码）
  自动失效并重建，不遗留脏缓存风险。

## 复现测试

`tests/class/cross_module_import/`：
`test_class_inherit_import_attr.al`（原始复现，修复前该用例失败）、
`test_class_inherit_import_attr_oob.al`（越界形状）、
`test_class_inherit_import_attr_chain.al`（同单元中间类传递）、
`test_class_inherit_import_attr_midchain.al`（连续跨模块两跳）。
