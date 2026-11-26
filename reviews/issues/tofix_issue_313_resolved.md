# tofix_issue_313 — 跨模块继承属性初始化器在实例化单元错误解析父单元符号（已完成）

- **状态**: resolved（2026-11-23 同会话修复落树 + 聚焦套件复验通过）
- **登记日期**: 2026-11-23
- **关联**: `issue_313_cross_module_attr_init_wrong_unit_20261123.md`（本档案与
  该单同提交落树）；守卫 `tests/class/cross_module_import/` 四项
  （`test_class_inherit_import_attr.al` 原始复现、`test_class_inherit_import_attr_oob.al`
  越界形状、`test_class_inherit_import_attr_chain.al` 同单元传递、
  `test_class_inherit_import_attr_midchain.al` 连续跨模块两跳）

## 定案

跨模块继承（父类在被导入模块）的**非字面量**属性初始化器（`pitch = K`，`K` 为
导入符号）由编译器把父类 init 指令段拷贝进子类字节码，段内 `Inst_LoadGlobal`
原样保留**父单元**的模块符号表偏移；实例化时 `InstNewObject` 以子类定义模块压
帧，`InstLoadGlobal` 用该偏移查**子类单元**符号表 → 偏移命中无关符号（静默绑定到错误
 符号，实测绑成类对象）或越界（legacy 路径抛 `IndexError: global symbol offset
out of bounds`）。同单元继承（偏移单元内自洽）与字面量/容器初始化器（常量补
丁路径）不受影响。规范（属性初始化器继承规则跨模块段）要求"子类实例化时按父
模块语义求值"。同一拷贝机制下，段内 pc 绝对跳转目标跨单元拷贝后同样错位
（跨模块路径随本修复一并消除）。

## 修复内容

- 编译器（`stmt_class.cc`）：跨模块来源不再拷贝指令段，改发
  `Inst_InheritAttrInit` 标记（操作数 = 本类属性符号索引）+ `StoreLocal`；
  模块局部代码引用（`DefineFunc/DefineClass/NewObject/CallDirect/…`）维持编
  译期 loud 拒绝不变。同单元拷贝路径保留，并在按名重映射组中加入标记 case，
  使同单元中间类自身的跨模块继承随链携带。
- VM（`class_ops.cc` 新增 `InstInheritAttrInit`）：按 MRO（DFS 从左到右、菱形
  去重）走基类链定位声明祖先的真实 init 段（含标记的组视为"亦为继承所得"继
  续上行），在祖先帧 + 祖先定义模块上下文中限定区间执行，结果经类初始化帧操
  作数栈写回属性槽。
- 缓存：`CompilerBuildId` 哈希 opcode 表，新指令使全部旧缓存（含旧拷贝段字节
  码）自失效重建，无遗留脏缓存。

## 复验（macOS arm64 release）

- 原始复现：修复前 `expected int 42, got class`（AssertionError，exit 1）→
  修复后 PASS；
- 聚焦套件：`class`（54）×2 轮（编译 + 缓存加载）全绿；
  `class/cross_module_import`（46）×3 轮（主/单 worker/forced-parallel）+
  缓存加载 ×2 轮全绿；`module` + `module_dedup`（46）×3 轮全绿；SPEC 全套
  （101）×3 轮全绿；C++ UT、GC Memory Suite、Cache Consistency Suite PASS；
- clang-format 23.1.1 全部改动文件格式干净。

## 遗留 / 下游收尾

- 模块局部代码引用（父类初始化器内调用父模块函数、构造父模块类）仍为编译期
  loud 拒绝——规范承诺与实现之间剩余的分歧，维持现状待后续立项；
- 同单元拷贝路径的段内 pc 绝对跳转目标错位为潜在伴生缺陷（条件表达式初始化器
  + 同单元继承），本轮未触碰，后续独立核实；
- 下游（FA/TIDE）：部署本修复后重跑菜单相关套件即可收尾；AUI
  `itemPitch = AU_PER_CELL_H` 场景现按定义模块语义求值。
