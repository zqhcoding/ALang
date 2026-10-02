# Issue #118 — [编译器×协程/低-中] `co` kwargs 静态解析与运行期实际被调者分叉（遮蔽/重绑定三形态）+ co spawn 缺参无元数检查（既有）

- **分类**: 编译器（CompileCo kwargs 分支）× 协程创建（SpawnCoroFromStack）；F-2 为 co spawn 既有缺口
- **风险**: **低-中**（F-1 形态 A 为静默错误绑定——kwargs 名义校验与实际被调函数分叉时协程按错误函数启动且无任何诊断；发现于 2026-10-02 对 #117 修复批次 `c7d32c3f` 的蓝军审计，非 #117 守卫覆盖面）
- **日期**: 2026-10-02
- **状态**: resolved（2026-10-02 蓝军验收通过：四守卫 3 模式全绿 + 假阳性探针 4/4 + 15+1 写入站点穷举核对；两观察项记录于验收节不阻塞；`tofix_issue_118_resolved.md`）

## 复现测试用例

- `tests/coroutine/test_co_kwargs_shadow_reject.al` + `.expected`（F-1 形态 A：当前 rc=0 静默错绑 `shadow:1`，RED）
- `tests/coroutine/test_co_kwargs_rebind_reject.al` + `.expected`（F-1 形态 C：当前以旧签名误拒 `has no parameter named 'b'`，RED）
- `tests/coroutine/test_co_spawn_missing_arg_reject.al` + `.expected`（F-2：当前延迟报 `variable 'b' used before initialization`，RED）
- 既有正向守卫 `test_co_call_kwargs.al`（3 模式全绿，不受本单影响）

## 最小复现

F-1 形态 A（参数遮蔽同名模块函数，参数名巧合一致 → **静默错绑**）：

```al
function g(a) { return "module-g:" + str(a) }
function wrap(g) {
    h = co g(a=1)          # 静态按模块 g(a) 校验并产出 1 实参
    return h.result
}
print(wrap(function(x) { return "shadow:" + str(x) }))
# 实测输出 shadow:1（运行期启动的是遮蔽后的匿名函数）；
# 期望：编译期引导错误（或与普通调用一致的作用域链解析）
```

F-1 形态 B（遮蔽 callee 元数不同 → 误导性运行时错误）：同上但遮蔽函数 0 参 →
`TypeError: coroutine arguments size(1) should not exceed parameters size(0)`（kwargs 校验用的是模块签名，报错对象却是运行期被调者）。

F-1 形态 C（模块级重绑定 → 编译期误拒）：

```al
function g(a) { return "old:" + str(a) }
g = function(a, b) { return "new:" + str(a) + str(b) }
h = co g(a=1, b=2)         # 编译错误：function 'g' has no parameter named 'b'
print(h.result)            # 而普通调用 g(a=1, b=2) 正确输出 new:12
```

F-2（co spawn 缺参无检查，**既有缺口**，与 kwargs 无关）：

```al
function f(a, b) { return str(a) + str(b) }
function drive(fn) { h = co fn(1); return h.result }
print(drive(f))            # 延迟报 variable 'b' used before initialization（指向 f 体内）
                           # 普通调用 fn(1) 在调用点报 missing required argument 'b' for f
```

## 根因方向

- **F-1**：`lang/c/compiler/compiler.cc` `CompileCo` kwargs 分支（~9567 行）仅查
  `funcNameToCodeIndex_` 即按该 Code 做 de-kwargs，缺失普通调用路径的两道防护——
  局部绑定优先（`localIndex != -1` 分支，~7944 行，走运行时派发）与重绑定感知。
  运行期 `CallExprHandler` 压栈的是作用域链解析后的实际槽（遮蔽/重绑定后的新值），
  `Inst_Co → SpawnCoroFromStack` 按该槽启动——静态校验与运行期被调者分叉。
  修复方向：kwargs 分支先做与 `CallExprHandler` 同源的作用域链解析，凡非「模块级
  函数符号」绑定（局部/参数/闭包捕获/重绑定）一律给引导性编译错误（与既有
  method/intrinsic 拒绝同族）；备选方案为运行时 kwarg 匹配（与普通调用 DoCallKw
  对齐，改动面大，交所有者定案）。
- **F-2**：`lang/c/vm/vm.cc` `SpawnCoroFromStack` 非方法分支只查超出方向
  （`argsSize > paramsSize` → TypeError），缺参方向既不填默认值也不报错，缺参槽
  保持未初始化，故障延迟到被调函数体首次读参时以 `variable used before
  initialization` 呈现（观察点重抛）。修复方向：spawn 点补缺参检查，消息对齐
  普通调用的 `missing required argument 'N' for F`；有声明默认值时按普通调用
  契约填充（交所有者定案）。

## SPEC 引用

- §13.1（co 语义：接受任意求值为函数的调用表达式——遮蔽形态下「名义校验对象」
  与「实际启动对象」不一致，违反语义自洽）
- §6.3.5 / §6.4（关键字实参解析与缺参错误契约：普通调用在调用点报
  missing required argument）
- §13.1 由 #117 修复补写的 kwargs 支持声明（本单为其未覆盖面的补充）

## 危害评估

- 形态 A 静默错绑：kwargs 语法给出的「按名传参」承诺失效，程序按错误的函数/参数
  语义运行且零诊断——正确性问题，触发条件为名字遮蔽 + 参数名巧合，低频但难排查。
- 形态 B/C 误导性诊断：报错对象（旧签名/运行期被调者）与真实根因（静态解析假设
  失效）不符，误导排查方向。
- F-2 延迟诊断：错误位置在被调函数体而非 spawn 点，函数链深时定位成本高。

## 审计关联

- 2026-10-02 蓝军审计 `c7d32c3f`（#117 修复）：修复本体（模块级函数 kwargs 支持 +
  其余形态引导错误 + SPEC §13.1 同步）验证通过，守卫 3 模式全绿；本单为审计发现
  的未覆盖面。#117 维持 resolved。
