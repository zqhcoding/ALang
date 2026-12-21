# Issue #454: [语言语法/中] 类属性访问器（getter/setter）

- **分类**: 语言语法（类成员 / 属性访问，SPEC §7.1.2、§7.5.9）。这是一张能力演进需求单，不是缺陷。
- **风险**: 中。现行为与当前 SPEC 一致；扩展涉及编译器、虚拟机、字节码缓存与语言服务，属于完整语言特性。
- **日期**: 2026-12-10
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_454_resolved.md`）。原状态记录：open

## 需求（目标语义）

允许在类体内为命名属性定义读取与赋值行为，普通读写语法自动走到用户代码：

```al
class Temperature {
    _celsius = 0.0

    property celsius {          # 语法形态待设计，此处表达意图
        get { return _celsius }
        set(v) {
            if v < -273.15 {
                throw "value below absolute zero"
            }
            _celsius = v
        }
    }
}

t = Temperature()
t.celsius = 25.0        # 走 setter
<: t.celsius            # 走 getter
```

语义要点（由 ALang 侧定夺，此处是需求意图）：

1. 读 `obj.attr` 走 getter；写 `obj.attr = v` 走 setter。写路径必须覆盖：
   `this.attr = v`、方法内的裸 `attr = v`、复合赋值 `obj.attr += 1`、`setattr` 内置、
   原生模块 `SetAttr`。
2. getter 与 setter 均可缺省：只有 getter 的属性不可写（赋值抛错，不是静默落成动态属性）；
   只有 setter 的属性不可读（读取抛 `AttributeError`）。
3. 继承规则与虚方法一致：访问器随方法表合并，派生类可覆盖；声明方法、访问器与同名
   数据属性三者的冲突优先级需要定义（现有规则：声明方法优先于同名可调用属性，SPEC §7.5.9）。
4. 与既有逐属性修饰符的关系需要定义，建议 `weak` 与访问器互斥并在编译期拒绝。
5. getter 内读同名属性必须直接读槽（绕过自身），避免无限递归。

## 背景与动机

通用 OOP 能力缺口：封装（对私有槽的受控读写）、赋值校验、计算属性（由其它属性派生，
如 `area` 由 `width` 与 `height` 求得）。当前只能用 `Get*/Set*` 方法约定，调用侧语法退化，
签名上也读不出属性形态。

下游 UI 框架（AUI）的声明式界面需要"属性赋值触发通知"：状态对象的每次赋值都要让界面
安排更新。没有访问器时只能用 `Get()`/`Set()` 方法容器（业界 signal/ref 风格），每个读写点
都要多一层方法调用；访问器可以让状态类在 setter 内完成通知，调用侧保持普通赋值写法。

## 现状（实现事实，2026-12-10 核对）

当前不存在任何属性读写拦截点：

- 属性读：`Inst_LoadAttr` / `Inst_LoadAttrImm` / `Inst_LoadLocalAttrImm` / `Inst_LoadAttrReturn`
  四条指令的处理函数直接读槽或哈希，不调用用户代码
  （`lang/c/vm/core/ops/attr.cc:48`、`:788` 起；`lang/c/vm/core/ops/call.cc:3152`、`:3252` 起）。
- 属性写：`Inst_StoreAttr` / `Inst_StoreAttrImm` / `Inst_LoadLocalStoreAttrImm` 直接写槽
  （`attr.cc:601`、`:866`；`call.cc:3197`）；复合赋值经读-改-写后重发 `Inst_StoreAttr`，
  无专用复合存储指令。`setattr` 内置与原生模块 `SetAttr` 走 `VM::SetObjectAttr`（`call.cc:790`）。
- 存储：声明属性在 `Object::flatAttrs` 槽位数组（`lang/c/vm/value_types.h:241`），下标取自
  类符号池的名字位置；动态属性在 `attrs` 哈希，未声明名写入会静默创建动态属性
  （`attr.cc:705-708`）。
- 现有逐属性钩子先例：`weak` 修饰符。类级名字集合 `classWeakAttrNames`
  （`lang/c/compiler/compiler.h:265`），所有读写点逐一查询并改变行为。访问器可按同一形态
  扩展：类级"访问器名字集合"，读写命中时分派到隐藏方法。
- 融合通道：`AttrImmFusionPass`（`lang/c/compiler/pass/bytecode_passes.cc:741`）把
  `LoadAttr(symIdx)` 重写为直接槽位读，`LoadLocalStoreAttrImmFusionPass`（`:1218`）融合
  读-写对。访问器属性必须从融合中排除（该 pass 已有按 `_` 前缀跳过的先例），否则用户
  getter/setter 会被融合绕过。
- JIT：trace 记录器枚举全部属性指令（`lang/c/jit/trace_recorder.cc:686-690`），访问器路径
  需要"不录制、退回解释器"或录制方法调用，二选一并测试。
- 字节码缓存：类体新成员形态需要进 `SerializeCode`（`lang/c/compiler/cache/bytecode_cache.cc:1726`）。
  编译器源码指纹（opcode 表 + 语义版本 + 编译器目录源指纹）会自动失效全部 `.alc`；
  stdlib 中只有 `logging.al` 一个 ALang 源码模块需随构建重编。
- 识别的特殊方法名目前只有 `__finalize`；无构造器方法、无运算符重载、无其它双下划线钩子。

## 影响分析

- 解析器：类体内新增成员形态（`property` 声明）。类体现在按普通语句解析，仅 `weak` 有
  类体内上下文拦截的先例，可在同一位置扩展。
- 编译器：`Compiler::CompileClass`（`lang/c/compiler/stmt_class.cc:78`）的成员分类循环；
  访问器编译为隐藏方法并登记方法表（`lang/c/compiler/compiler.h:233`）；符号池下标与
  槽位布局不变，构造期初始化器不受影响（含无默认值属性的关键字实参初始化）。
- 虚拟机：读写处理函数在命中访问器名字集合时按方法调用分派（`this` 绑定接收者）；
  flat-slot 快路径与内联缓存按名字集合旁路回通用路径。
- LSP：类成员符号、补全与层级需要识别访问器。
- SPEC：§7.1.2（类属性）与 §7.5（方法与属性调用）增补条款。

## 验收建议

`tests/class/` 下新增用例：

1. 仅 getter / 仅 setter / 双向三类属性；缺省方向的读或写报错形态明确，且不会静默落成
   动态属性。
2. 四条写路径（`this.attr = v`、裸 `attr = v`、`obj.attr += 1`、`setattr`）全部走 setter；
   getter 内对同名属性的直接读写不递归。
3. 继承：基类访问器在派生类生效；派生类覆盖访问器；声明方法与访问器同名的优先级按
   设计结论断言。
4. 非访问器类的读写性能与现状一致（flat 快路径不回退），用既有属性相关基准对比。
5. 融合后字节码不绕过访问器：覆盖 `Inst_LoadAttrImm`、`Inst_LoadLocalStoreAttrImm`
   融合形态。
6. JIT 路径按设计结论验证（录制或退回解释器）。
7. `weak` 与访问器组合的处理按设计结论覆盖。
8. SPEC 增补条款与实现一致。
