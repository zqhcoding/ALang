# 434 — [compiler/medium] Recursive construction loses imported inherited defaults

## 修复记录

状态：tofix。根因是构造初始化校验与继承默认值载体就绪时序不匹配：字面量常量补丁、同模块段拷贝、跨模块继承初始化标记全部发生在方法体编译之后，方法/嵌套类编译期间构造该类时校验链三者皆空，误判继承属性无默认值。修复在基类合并阶段于类 Code 上提前记录继承属性默认值（字面量记父类常量，非字面量记 End 占位，裸属性不入表保持既有拒绝），顺序与命名两条构造校验路径在报错前消费该记录。同文件基类走 AST 默认值路径本就正确，不受影响。等待审计方回归验收。

- 分类：类编译（构造初始化校验的元数据时序）。
- 风险：中。合法写法在编译期被拒绝；同文件对照通过而跨模块失败，易误导为应用侧写法问题。
- 日期：2026-12-07。
- 状态：tofix，修复已落库待回归验收。

## 契约与实际结果

跨模块继承的类在自身方法里构造同类实例时，继承属性的 void 默认值被当成没有默认值。同文件定义基类时通过。无外部应用和原生依赖。

复现文件为 `tests/class/test_recursive_inherited_defaults.al`，基类位于同目录 `recursive_default_base.al`。基类仅声明 `_parent = void`；派生类 Child 方法返回 Derived()，入口断言返回值类型。预期退出码 0。

在 macOS arm64 使用部署解释器执行：

```sh
AL_MEM_DEBUG=0 TMPDIR=/tmp timeout 120 "$AL_BIN" tests/class/test_recursive_inherited_defaults.al
```

修复前实际退出码 1，诊断正文：

```text
initializer must provide value for attribute '_parent' (class 'Derived' has no default value)
```

错误指向 Child 内的 Derived()。入口构造不是报错位置。两个新文件不依赖已有缓存。对照将基类内联到同文件后，同一构造和断言通过。

## 同根因变种（修复时一并证实）

修复前用部署解释器探针证实同一时序洞的另外两个变种，修复后一并转绿：

- 跨模块基类属性为字面量默认值（`_seed = 41`）：字面量默认值只进 constants 表、不生成指令段，方法内构造同样误报 `initializer must provide value for attribute '_seed'`。
- 同模块孙辈链（Base 在他文件，Derived、Grand 在本文件）：孙辈的段拷贝同样发生在方法编译之后，`Grand()` 在自身方法内构造误报。

同文件对照与方法外构造始终通过，证明缺陷仅与继承默认值元数据的就绪时序相关，与写法合法性无关。

## 根因

`lang/c/compiler/stmt_class.cc` 的 CompileClass 中，跨模块基类属性以空 AST 默认值进入类属性表；继承默认值的实际载体——字面量常量补丁（constants 构建阶段）、同模块段拷贝与跨模块 `Inst_InheritAttrInit` 标记 + StoreLocal（init 指令发射阶段）——全部位于方法体编译之后。方法或嵌套类编译期间构造该类时，`lang/c/compiler/expr_call.cc` 的顺序与命名校验链（constants 命中 → 类初始化字节码 StoreLocal 命中 → weak）三者皆空，触发 frontend fatal。preliminary ClassInfo 只覆盖了 AST 默认值路径，未覆盖继承默认值的这两类晚到载体。

## 修复内容

- `lang/c/compiler/compiler.h`：类 Code 新增编译期元数据 `classInheritedAttrDefaults`（属性名 → Constant）。字面量条目存重 intern 到本类池的父类常量；End 型条目表示由 init 段在 NewObject 时填充。仅编译期使用，不参与字节码缓存序列化，缓存格式不变。
- `lang/c/compiler/stmt_class.cc`：新增 `RecordInheritedAttrDefault`，以父类已编译 Code 为准判定覆盖——父 constants 命中记字面量，父 StoreLocal 命中记 End 占位，皆无则擦除记录保持裸属性"必须提供值"契约；在跨模块导入循环与同模块拷贝循环两处调用，同模块多基类重复声明非空默认时擦除旧记录。
- `lang/c/compiler/expr_call.cc`：顺序构造与命名构造两处校验链在报错前查询该记录——字面量条目把记录常量拷入当前常量池并 LoadConst，End 条目推 void 占位，NewObject 时 init 字节码回填真实值。

裸属性（父链上任何位置都无默认值）不入表，原有 guiding-error 行为不变；`tests/class/test_class_bare_attr_must_provide.al` 等既有拒绝用例不受影响。

## 验证

- 工单复现 `tests/class/test_recursive_inherited_defaults.al`：修复前退出码 1（诊断与上文一致），修复后退出码 0。
- 新增守卫（修复前均为 RED，修复后 GREEN）：
  - `tests/class/test_class_inherited_default_literal.al`：跨模块字面量默认值的方法内/外部构造与命名构造形式，断言默认值本身正确（防占位化导致取值变 void），含同文件对照。
  - `tests/class/test_class_inherited_default_chain.al`：孙辈链方法内/外部构造。
- 聚焦回归 `bash tests/run.sh --only class --double --fresh`：两轮 67/67 全通过（源码编译轮 + .alc 缓存加载轮）。首跑未加 `--fresh` 时残留 checkpoint 混入 coroutine 取消窗口守卫的旧败记录（另案跟踪的开放缺陷），丢弃 checkpoint 后为干净双轮。

## 验收

审计方回归：三张守卫与工单复现退出码 0；覆盖跨模块与同文件对照、方法内部与外部构造、首次与缓存加载调用；类类别双轮零失败；裸属性拒绝契约不变。
