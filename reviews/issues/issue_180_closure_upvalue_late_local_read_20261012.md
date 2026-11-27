# Issue #180: [compiler/中] 闭包读取"闭包创建之后才赋值"的父函数局部：编译期 NameError，违背 §6.7 读取自动解析；且跨编译单元行为不一致（更大单元中编译通过、上值运行期为 void）

- **问题编号**: 180
- **问题分类**: 编译器缺陷（闭包上值解析：偏离了读取自动解析的 SPEC 规定，同时跨编译单元行为不一致）
- **风险等级**: 中（"先定义回调、后初始化其捕获状态"的常见模式无法编译，报错为误导性的 NameError；同一形态在更大的编译单元中却编译通过，运行期捕获槽为 void，行为随编译上下文不同而漂移）
- **日期**: 2026-10-12
- **状态**: resolved（2026-10-13 审计方验收通过：三守卫 ×3 模式 9/9 + 七项边界探针（函数局部类方法交叉面/裸前向调用/深度2传递/use-before-init 可捕获 NameError/extern 豁免/for-in 豁免/方法作用域同名属性不捕获）+ 门禁 1141/1119/247 全绿；原记录 3b5f6131 全体扫描 + 编译顺序修正 ea87af3d：小单元 NameError 与大单元 void 上值同根（未构造 Code 元素上的预扫描过滤读），看护 tests/functions/test_closure_upvalue_late_parent_local_binding.al + test_closure_many_functions_compile_order.al）

## SPEC 中预期行为引用

`A_LANG_SPECIFICATION.md` §6.7（外层变量解析）：

- "读取自动解析、写入需 `extern`"：闭包和嵌套函数读取名字时会自动解析到
  外层作用域，也就是"父函数局部或模块全局"；
- "赋值是否创建局部变量，只取决于是否声明了 `extern`，与该名字在同一函数内
  此前的出现方式无关"：局部性由赋值这个事实决定，与出现位置无关；
- §6.7 的 `MakeCounter` 闭包示例：闭包读取父局部 `i`（声明在闭包之前）按
  活绑定语义工作。

即：名字 `sc` 是父函数的局部（父函数体内有无 `extern` 的赋值），闭包内的
读取应解析到该局部（活绑定），回调在赋值之后被调用时应看到当前值。

## 实际观察（实测，部署二进制 2026-10-12）

最小复现（返回回调与注册回调两个形态，均确定性编译失败）：

```al
class Box2 {
    n = 21
    function Top() { return n }
}

function MakeLate() {
    g = function (w) {
        return sc.Top() + w        # ← 编译错误指向此处
    }
    sc = Box2()                    # 父局部：在闭包表达式之后赋值
    return g
}

f = MakeLate()
<: f(1)
```

```
closure_late.al:16:16: NameError: not defined symbol: 'sc'.
            return sc.Top() + w
```

- 期望：编译通过；`f(1)` 在 `sc` 赋值之后调用，返回 22（活绑定）。
- 实际：编译期报 `NameError: not defined symbol: 'sc'`，读取没有被解析到父函数局部。
- 对照组：把 `sc = Box2()` 移到闭包表达式之前，一切正常（活绑定成立），
  说明触发条件就是"赋值出现在闭包之后"。

跨编译单元不一致，这是第二种表现：完全相同的形态（闭包体读 `sc0`、`sc0 =
app.screen` 在闭包之后）嵌入 ATUI 下游的大编译单元（ut_app 套件，约 900
行、多模块导入）时编译通过，但闭包运行期该名字解析为 void，于是对该名字
的方法调用抛 `TypeError: expected object slot for LoadAttr, got: void`。
也就是说，同一语义形态在小单元被编译期拒绝，在大单元编译通过但上值为 void，
解析行为随编译上下文漂移，这本身就是编译器的确定性缺陷。

## 根因方向

闭包上值收集似乎只扫描闭包表达式之前的父作用域绑定：之后才赋值的父
局部没有被登记为上值（小编译单元直接报编译期 NameError；大单元回落到
模块全局或 void 槽位）。修复方向有两个：上值收集按父函数的完整局部变量集合
解析读取，与声明位置无关；或者按 SPEC 把"前向读取"变成明确的编译期诊断。
两种做法都必须跨编译单元一致，并且不能在运行期以 void 的形式暴露出来。

## 影响

- "先定义回调、后初始化其捕获状态"（先注册回调，再初始化捕获状态，最后启动）的
  常见代码组织无法编译，而且报错信息（NameError，行号指向闭包体）会把人
  误导为"符号不存在"，而不是"需要调整声明顺序"；
- 更严重的情况：嵌入大编译单元时静默编译通过，运行期上值为 void。生产
  代码在重构（把初始化语句移到闭包之后）时可能毫无察觉地引入运行期损坏。

## 复现命令

```bash
cd <alang checkout>
AL_MODULE_PATH=native/lib output/bin/al tests/functions/test_closure_late_upvalue_read_compile_error.al
# → 编译期 NameError: not defined symbol: 'sc'（负例 pin，含 .expected）
```

负例基线用例：`tests/functions/test_closure_late_upvalue_read_compile_error.al`
（+ `.expected`）。修复后这个用例应改为正例（编译通过、输出 22/22），或者保留为
显式前向引用诊断的形态，以修复选定的语义为准。两条路线都可以接受，但
必须消除跨编译单元的行为漂移。
