# tofix_issue_468 — 类的方法可以访问同类实例的私有成员（#468）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-21 开发方实现，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_468_private_visibility_semantics_20261210.md`

## 规格

已写入 SPEC §7.10（中英文同步）：

- 在一个类的方法内部，可以通过同一个类的其他实例访问私有成员，读取、赋值和调用方法都可以。
- "同一个类"指接收者对象的类链包含当前方法所属的类。父类的方法可以访问子类实例的私有成员；
  子类的方法访问父类实例的私有成员是运行期错误，抛出 `AttributeError`。
- 编译期检查：接收者是 `this`/`self` 或隐式裸名时放行；接收者没有静态类型信息时放行，由运行期
  检查决定；接收者是带类名注解的参数，并且注解的类可以确定既不是当前类也不是其派生类时，
  是编译错误。
- 类的外部访问私有成员仍然是编译错误。

## 实现

- 编译期（`lang/c/compiler/symbols.cc`）：`Compiler::IsPrivateAccess` 在当前代码是类方法时调用
  新增的 `ReceiverAllowsPrivateAccess`。接收者是当前方法的参数且带类名注解时，用
  `ClassNameChainContains` 沿 `baseClassNames` 判断注解类是否为当前类或其派生类；注解类在
  本编译单元中无法解析时不报错。当前代码不是类方法时，除 `this`/`self` 以外的接收者仍然报错。
- 运行期（`lang/c/vm/vm.cc`）：`VM::IsInternalObjectAccess` 增加一条判断，接收者的类链包含
  当前帧代码的 `parentClassCodeIndex` 时放行，类链的走法与 `VM::SlotMatchesClass` 相同。
- 顺带修正了一处既有疏漏：原先的运行期检查把当前帧的第 0 个局部变量一律当作 `this`，普通函数
  的第 0 个槽位是第一个参数，于是普通函数经第一个参数就能读到实例的私有成员。现在只有类方法
  的帧才做这个比较。
- 立即数形式的指令没有改动：`AttrImmFusionPass` 不把下划线开头的名字融合进立即数形式，编译器
  只为 `this.<属性>` 直接生成 `Inst_LoadAttrImm`，非 `this` 接收者的访问都到达通用的运行期检查。
  守卫中的热循环在 JIT 开启和关闭两种模式下结果一致。

## 守卫

- `tests/class/test_class_private_same_class_access.al`：带类名注解的参数（读取、赋值、调用方法）、
  无注解的接收者、父类方法访问子类实例、子类方法访问父类实例被拒绝、热循环。
- `tests/class/test_class_private_other_class_annotated_reject.al`（含 `.expected`）：接收者注解为
  另一个类，编译期报错。
- `tests/class/test_class_private_plain_function_reject.al`（含 `.expected`）：普通函数访问实例的
  私有成员，编译期报错。
- `tests/SPEC/7_class/10_private/test_same_class_private.al`：SPEC §7.10 的薄测试。

## 验证记录（macOS arm64，release 构建，2026-12-21）

- 三个直跑守卫在默认形态、`AL_CO_MN=0` 和 `--jit=disable` 下的结果都与预期一致。
- 聚焦套件 `bash tests/run.sh --only class,type_annot,error --fresh`：三轮各 219 项，class 与 type_annot 类目
全部通过；唯一的失败是 `tests/error/test_capture_ring_acceptance.al`，它属于 #523，与本次改动无关。

## 审计方验收记录（2026-12-30）

守卫 `tests/class/test_class_private_same_class_access.al` 直跑通过；跨模块同名类探针读码成立。
