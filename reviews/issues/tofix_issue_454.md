# tofix_issue_454 — 类属性访问器（getter/setter）落地

- **状态**: tofix（2026-12-10，开发方实现落树，待审计方验收）
- **对应需求单**: `reviews/issues/issue_454_class_property_accessors_20261210.md`

## 设计定案

语法形态 `property name [= init] { get {...} set(v) {...} }`（类体内上下文关键字，仿 `weak` 拦截位）。

存储设计采用**隐式背衬槽**：property 名即声明属性（占 flat 槽位，构造期命名/位置初始化直写槽位——ALang 无构造器模型的文档化差异）；仅访问器体内同名裸读写编译期改写为直通槽位形式（防递归），类内其它方法与类外一律走访问器。

访问器编译为隐藏方法 `__get_x`/`__set_x`（真实方法进方法表，`_` 前缀自动入 privateMethods），实例闭包存于背衬槽随类初始化写入；VM 读写在通用属性路径最前部按访问器分派镜像（`getterSlotFlat`/`setterSlotFlat`，InternCodeSymbols 每会话重建）调用 `CallSlotFunction`。四条写路径（this.attr/裸名/复合赋值/setattr+原生 SetAttr）与全部读路径统一覆盖。

优先级定案：声明方法 > 访问器 > 可调用属性值；方法与访问器同名编译错误。weak 与访问器互斥编译拒绝（两声明顺序均覆盖）。`__get_`/`__set_` 用户方法前缀保留。继承随属性/方法表合并传播（同模块 MRO、跨模块两路），派生覆盖生效。

## 变更面

- 解析器：`parser.cc` ParseProperty + ParserCode 类体上下文拦截（类外定位引导错误）；`ast_node.h/stmt.h/stmt.list/ast_node.cc/ast_visitor.h` 新 `StmtType_Property`。
- 编译器：`stmt_class.cc` 属性分支（背衬槽注册、重复/weak/保留名校验、隐藏方法预创建与体编译、getter 必须含 return、继承三路传播）；`compiler.h` Code 访问器名集合 + 运行时分派镜像 + `currentAccessorBypassName_` 旁路状态 + `FlatAttrRegistrationAllowed`；名字解析七处登记点过滤（expr_name/expr_binary/expr_call/stmt_assign）+ 访问器体旁路直发 `Inst_LoadAttrImm`/`Inst_StoreAttrImm`；`CompileProperty` 游离声明引导错误。
- VM：`attr.cc` InstLoadAttr/InstStoreAttr 访问器分派（读写方向错误引导消息）；`call.cc` SetObjectAttr 分派 + DelObjectAttr 拒删；`vm.h` PropertyAccessorLookup/CallPropertyAccessor。
- 融合防线：`bytecode_passes.cc` AttrImmFusionPass 按父类访问器集合跳过（登记过滤为主、pass 检查为辅的双层防线）。
- JIT：`control.cc` IsJitTraceableLoop 扫描对含访问器名的循环返回 false（含访问器循环退回解释器；无访问器循环不受影响；访问器体自身的直发 Imm 形式仍可录制）。
- 缓存：`bytecode_cache.cc` 访问器名集合序列化/反序列化 + 字符串池；`bytecode_cache.h` kCompilerSemanticsVersion 4→5。
- LSP：symbols/decl_walk/folding/selection 识别 property 成员（kSymbolKindProperty），accessor 体折叠与符号层级。
- SPEC：§7.1.3 新增访问器条款（原 7.1.3 顺延为 7.1.4）、§7.5.9 优先级链补注。

## 验证记录（macOS arm64，2026-12-10）

- 新增 `tests/class/test_class_property_*.al` 十件：方向矩阵（仅 get/仅 set/双向/初始化器/构造绑定）、四写路径 + 复合赋值 + setattr + setter 体非递归、继承三态（基类生效/派生覆盖/单侧覆盖缺省方向）、方法同名冲突编译错误、保留前缀编译错误、weak 互斥两顺序编译错误、重复声明编译错误、类外声明引导错误、融合形态不绕过（fused this.attr/裸名/复合赋值/嵌套函数写全走 setter）。
- 聚焦回归：`--only class` 67/67×3 轮、`--only functions,operators,jit` 174/174×3 轮全绿。
- 基准对比与全量套件在终门禁统一执行（见 `reviews/mainstream_deviation_audit_20261210.md` 第 9 节）。
