# tofix_issue_454 — 类属性访问器（getter/setter）

- **状态**: tofix（2026-12-10 开发方实现；2026-12-12 按审计意见修订，待审计方验收）
- **对应需求单**: `reviews/issues/issue_454_class_property_accessors_20261210.md`

## 设计

语法是 `property name [= init] { get {...} set(v) {...} }`，写在类体内，`property` 是类体内的上下文关键字。

存储采用**隐式背衬槽**：property 名就是一个声明属性，占一个实例槽位。带初始化器时，初始化器是默认值，
构造时直写背衬槽，不经过 setter。构造时通过命名参数或位置参数传入的值经过 setter，与构造之后的赋值
相同；只有 getter 的属性，构造参数直写背衬槽。ALang 没有构造器，所以 setter 同时承担构造参数的校验。
只有在访问器方法体内，对同名属性的读写才在编译期改写为直接访问背衬槽，避免递归；类内其他方法和类外
代码都经过访问器。

访问器的实现分两种。方法体不含自由变量的访问器不占类符号和实例槽位：编译器只为它生成代码，分派句柄是
代码下标加上 `kAccessorViaCodeFlag`，运行时按类共享一个闭包。方法体含自由变量的访问器在类初始化时创建
实例闭包，存入一个隐藏的符号槽位，分派句柄是该槽位的下标。VM 在通用属性读写路径的前部按访问器分派
（`PropertyAccessorLookup`，镜像表 `getterSlotFlat`/`setterSlotFlat` 由 InternCodeSymbols 在每个会话重建），
调用入口是 `CallPropertyAccessor`。写路径覆盖 `this.attr = v`、方法内的裸名赋值、复合赋值、`setattr`
和原生模块的 `SetAttr`；读路径覆盖点号读取和 `getattr`。

优先级：声明方法 > 访问器 > 可调用的属性值；方法与访问器同名是编译错误。`weak` 与访问器互斥，两种声明
顺序都在编译期拒绝。`__get_` 和 `__set_` 是保留的方法名前缀。访问器随属性和方法表一起继承（同模块的
MRO、跨模块两条路径），派生类可以覆盖。

## 变更面

- 解析器：`parser.cc` 的 ParseProperty 在类体上下文中识别 property，在类外使用时给出引导错误；
  `ast_node.h`、`stmt.h`、`stmt.list`、`ast_node.cc`、`ast_visitor.h` 增加 `StmtType_Property`。
- 编译器：`stmt_class.cc` 的属性分支负责背衬槽注册、重复/weak/保留名字的检查、访问器代码的生成与方法体的
  编译、getter 必须含有 return 的检查和继承的三条传播路径；`expr_call.cc` 在类初始化器中把访问器属性的
  默认值编译为 void 占位；`compiler.h` 保存 Code 上的访问器名字集合、运行时分派镜像和访问器体内的旁路状态
  （`currentAccessorBypassName_`、`FlatAttrRegistrationAllowed`）；名字解析的各个登记点过滤访问器名字，
  访问器体内直接发射 `Inst_LoadAttrImm`/`Inst_StoreAttrImm`。
- VM：`attr.cc` 的 InstLoadAttr/InstStoreAttr 访问器分派（读写方向错误时给出引导消息）；`call.cc` 的
  SetObjectAttr 分派和 DelObjectAttr 拒绝删除；`class_ops.cc` 的 InstNewObject 在属性填充之后调用待处理的
  setter（`pendingSetterCalls`）；`jit_runtime.cc` 的 JitNewObject 做同样的处理。
- 融合：`bytecode_passes.cc` 的 AttrImmFusionPass 按父类的访问器集合跳过访问器名字。
- JIT：含访问器名字的循环不录制 trace，在解释器中执行；访问器体内直接发射的 Imm 形式可以录制。
- 缓存：`bytecode_cache.cc` 序列化和反序列化访问器的名字集合；`.alc` 缓存的失效由 build-id 的源码指纹覆盖。
- LSP：symbols、decl_walk、folding、selection 识别 property 成员（kSymbolKindProperty），支持访问器方法体的
  折叠和符号层级。
- SPEC：§7.1.3 访问器一节，§7.5.9 的优先级说明；SPEC_en 增加对应的一节。

## 验证记录（macOS arm64，2026-12-12）

- `tests/class/test_class_property_*.al`：只有 getter、只有 setter、双向、初始化器、继承的三种情况、
  方法同名冲突、保留前缀、与 weak 互斥的两种顺序、重复声明、类外声明、融合形态不绕过访问器。
- `tests/class/test_class_property_constructor_setter.al`：构造参数经过 setter，默认值直写背衬槽位。
- 聚焦回归：`--only class,jit` 162/162×3 轮。
