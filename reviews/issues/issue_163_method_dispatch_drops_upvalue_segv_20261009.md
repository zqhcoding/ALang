# Issue #163: [VM/致命] 方法表分派路径丢弃方法闭包 upvalues：函数内定义类的含自由变量方法被调用即空指针 SIGSEGV

- **分类**: VM（方法调用分派 × 闭包 upvalue 绑定）
- **风险**: 致命（13 行单文件即可确定性触发 SIGSEGV，rc=139，没有任何诊断信息。触发条件是函数体内定义类，并且方法引用外层函数的局部变量。SPEC §6.7.1 明确该读取「自动 upvalue」，§7 类定义不限作用域）
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 审计方验收通过（守卫 ×2 轮绿 + 全量套件 + benchmark 带内 6237d280 复核）。原记录 2026-10-10：分派路径绑定实例闭包 upvalues + 编译器方法作用域 extern 泄漏修复；守卫转绿，详见文末修复记录）

## 现象（实测，release 与 ASan 双构建一致）

```al
func makeBox() {
    x = 41
    class Box {
        func get() { return x }
    }
    b = Box()
    return [b.get(), Box]   # <- 此处崩溃
}
```

- 崩溃形态：`InstLoadUpvalue` 解引用 `E().frame_->upvalues[offset]`，而方法帧的
  upvalues 数组是 nullptr，fault addr 因此是 `0x0000000000000000`，rc=139。
  写侧（`extern x; x = v` 生成 `InstStoreUpvalue`）同样崩溃。
- 崩溃报告：`[ABORT] why: SIGSEGV`，backtrace `InstLoadUpvalue +48 → RunCoroSlice →
  RunCoroUntilDone → Run`；`[CRASH] vm frame` 显示故障协程即主协程。
- 在定义函数仍然存活时调用就会崩溃（`b = Box(); b.get()` 位于 `makeBox` 内部）。
  捕获本身是成功的（从 `makeBox` 活跃帧取到 `x` 的槽位，step-1 走正常路径），失败发生在调用。
- 捕获目标不存在时（定义函数已返回，名字又不在任何可达作用域）实例化当场抛
  `NameError: free variable 'x' not found`（干净失败，不属于本单范围）。
- 两条路径的对比：`f = b.get` 先取属性再调用（attr-callable 回退路径）正常返回 41，
  只有 `b.get()` 方法调用语法崩溃。两条路径的差别只在 upvalues 绑定。

## 复现测试用例

`tests/class/test_class_funclocal_method_freevar_call.al`（RED 守卫，文件已写入仓库）：
在定义函数内实例化并调用 `get`/`set`（`extern` 写），断言捕获值 41、写回 43、
外层 `x == 43`。当前 release rc=139（SIGSEGV）。守卫内含 attr-fetch 对照说明注释。
单文件、无模块依赖、确定性复现（每次运行必崩）。

生成器方法是同一个根因（2026-10-09 补测）：函数内定义类的生成器方法引用外层局部
（`func gen() { yield x }`），首次 `g.next()` 就出现同样签名的 SIGSEGV
（`InstLoadUpvalue`、fault addr 0x0）。生成器方法路径
`MakeGeneratorFromCall(methodCodeIndex, defModule, /*upvalues=*/nullptr, ...)`
（vm.cc:19077）显式传 nullptr，与四条方法表分派路径属于同一族问题。

## SPEC 引用

- §6.7.1（extern 的实际作用范围）：「父函数局部变量 | 读取（无 extern）| ✅ 自动
  upvalue」。也就是说，嵌套函数体（包括经由类属性和方法间接嵌套）读取外层局部时，
  应当通过 upvalue 解析。
- §7.1（类定义）：类定义位置没有作用域限制；§7.5.6 已有在类方法内实例化嵌套类的先例。
- §22（运行时正确性基线）：方法调用与取属性后调用应当语义一致，本例一个崩溃一个正常。

## 源码证据（根因，lang/c/vm/vm.cc）

1. 丢失绑定的分派路径：以下路径全部只取 `methodCodeIndex`，`PushFrame` 之后从不设置
   `E().frame_->upvalues`（`PushFrame` 默认把它置空）：
   - `InstCallMethod`（vm.cc:19087 `PushFrame`，19085–19149 整段无 upvalues 赋值）；
   - `InstCallMethodImm` / `InstCallMethodKw` / `InstCallMethodExplicit`
     （vm.cc:19227 / 19962 / 20468 同族）；
   - 生成器方法路径 `MakeGeneratorFromCall(methodCodeIndex, defModule, /*upvalues=*/nullptr, ...)`
     （vm.cc:19077）显式传 nullptr。
2. 对照：正确绑定的路径是普通函数调用 `CallCode`（vm.cc:1815 与 5765 两处
   `E().frame_->upvalues = upvalues`）和 attr-callable 回退（vm.cc:19002、19551）。
   全文件只有 4 处设置 `frame_->upvalues`，没有一处在方法表分派路径上。
3. 捕获侧是正常的：`InstDefineFunc`（vm.cc:14746-14821）在类初始化帧
   （`CodeClass` ≠ `CodeModule`）为含自由变量的方法创建闭包并挂接 upvalues 数组
   （vm.cc:14820）；`BuildClassInitVarsCache`（vm.cc:1686-1689）也正确拒绝缓存
   含自由变量的方法（"fresh closure per instance"）。闭包本身带 upvalues，
   只是方法表分派绕开了它。
4. 方法闭包缓存的注释（vm.cc:14709-14713）表明「无自由变量方法」走
   `cachedPlainMethodClosure` 共享路径，该路径的 upvalues 本来就是 nullptr，无害。
   含自由变量方法走慢路径创建带 upvalues 的闭包，但没有任何调用路径使用它。

## 危害

- 任何「函数内定义类，并且方法体引用外层局部」的用户代码，第一次方法调用就进程崩溃，
  没有错误消息也没有行号（SIGSEGV 原生崩溃）。
- 与 #118（co kwargs 静态解析分叉）属于同一域：编译器接受了该形态并生成
  `LoadUpvalue/StoreUpvalue` 字节码（`al -c` 证实 `K::m` 的首条指令是 `LoadUpvalue 0 (x)`），
  运行时却没有配套的调用路径支持。编译期与运行期的契约断裂。
- 下游影响：下游应用（FreeAccess 家族）大量使用工厂函数内定义类的形态
  （按需构造 handler 类），方法一旦引用工厂函数的局部变量就会崩溃（常见于配置捕获）。

## 修复方向（建议，供开发方定案）

- 最小修复：四处方法分派路径和生成器方法路径都从「实例侧方法闭包」
  （`obj->flatAttrs`/attrs 中的 `Slot::Function`）取 `callable->upvalues` 绑定到
  方法帧，与 attr-callable 回退路径对齐；或者在分派时回查
  `cachedPlainMethodClosure` 之外的实例闭包。
- 需要定案的语义问题：定义函数返回后再次实例化（`K = makeBox(); K()`）时，
  自由变量的捕获目标已经不存在，当前抛 NameError。要定案的是：类体在定义时执行并
  持久化方法闭包，还是在实例化阶段重新捕获。
- 关联：#164（attrs 源捕获悬垂）。若本单修复采用「绑定实例闭包 upvalues」方向，
  #164 的 attrs 悬垂写入方同样会到达方法调用路径（`mod.x` 动态属性命中时，
  方法闭包捕获 attrs 槽位），两单的修复需要协同。

## 修复记录（2026-10-10）

### VM 侧（lang/c/vm/vm.cc / vm.h）

1. 新增 `VM::FindMethodClosureWithUpvalues(obj, methodId)`：按接收者类布局
   `symbolIndexFlat[methodId]` O(1) 定位实例 flatAttrs 中的方法闭包
   （含自由变量的方法每实例新建闭包，`BuildClassInitVarsCache` 拒绝缓存的正是它们），
   找不到时再回退到 attrs 动态映射；返回带非空 upvalues 的闭包或 nullptr。
2. 五条分派路径在 `PushFrame` 之后绑定 `frame_->upvalues`，并用 `retainedCallable`
   保住闭包引用（对齐 `InstDoCall` 契约，防止调用期间 `~CallableExt` 释放数组）：
   - `InstCallMethod` 类方法路径；
   - 同函数生成器方法路径：`MakeGeneratorFromCall` 改为传入实例闭包的 upvalues
     （原来显式传 nullptr；生成器帧用 vars[0]=this 固定接收者，闭包跨挂起存活）；
   - `InstCallMethodImm` 内联缓存命中路径（interned id 在 PushFrame 之前解析，
     避免误用 callee 帧的常量池）；
   - `InstLoadLocalCallMethodImm` 内联缓存命中路径（同上）；
   - `InstCallMethodExplicit`（super 显式调用）。
   找不到实例闭包时（接收者是类对象，或者继承形态的定义作用域已经不存在）改为抛出
   带位置的 RuntimeError，不再 SIGSEGV。
3. `PushFrame` 补上 `frame.upvalues = nullptr` 复位：该字段原先不在复位清单里，
   帧槽复用会把上一占用者的数组留给从未绑定 upvalues 的调用。陈旧数组比空数组更危险，
   因为它静默给出错值，而不是确定性故障。class init 帧的捕获 step-2
   （`InstDefineFunc` 转发捕获）同样受益。
4. `InstLoadUpvalue`/`InstStoreUpvalue` 增加空数组守卫：任何遗漏的路径现在
   抛出可捕获的 RuntimeError（"closure binding missing on the call path"），
   而不是空指针解引用。

### 编译器侧（lang/c/compiler/compiler.cc，同域连带修复）

类方法体编译路径（CompileClassDef 的方法循环）缺少 `CompileFunction` 的
三个函数级状态边界（保存/清空/恢复），方法体内的 `extern x` 声明泄漏进
外层函数剩余语句的解析：

```al
func outer() {
    x = 41
    class Box { func set(v) { extern x; x = v } }
    b = Box()
    b.set(43)
    return x    # <- 误编译为 LoadGlobal 117 (x)（模块符号池被 AddGlobalSymbol('x') 污染），
}               #    运行期 NameError: undefined module symbol 'x'
```

修复后方法边界与函数边界一致（externDeclaredNames_/tryDepth_/enclosingTries_
三者都保存、清空、恢复）。后两者同时消除了一类同样成因的错误编译：
方法体内有 try、外层 return 时弹出的是外层的 handler。
最小复现的编译产物由 `LoadGlobal 117 (x)` 恢复为 `LoadLocal 0 (x)`。

### 验证

- 守卫 `tests/class/test_class_funclocal_method_freevar_call.al` 转绿
  （捕获 41、写回 43、外层 x==43 全部成立）；生成器方法自由变量复现
  （`func gen() { yield x }`，首次 next() 即崩的形态）验证通过。
- class、class/cross_module_import、functions 三类共 151 项，跑 2 轮全绿；
  gc、parser、error、exception 四类除 #164 与 #166 的既有 RED 守卫外全绿。
