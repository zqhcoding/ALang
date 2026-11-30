# Issue #361: [gc·高] native __finalize 内复活对象仍被级联释放（UAF）

- **分类**: GC（finalizer 契约）
- **风险**: 高（模块在 finalizer 里 RetainObject/SetAttr 自存后，对象被 FreeObject，持有者悬垂）
- **状态**: resolved（2026-11-30，本提交）：native `__finalize` 派发（FinalizeOrDefer/DeferSweepFinalize/CallFinalizer 三处）运行后重查 rc>0 则取消析构，对齐 method 形式复活语义；新增 `kFinalizeRanFlag`（sweepGrace bit 12）保证一次生命周期恰一次派发（复活对象的后续真实 drop 与完成级联不再重跑终结器，FreeObject 清旗）；sweep 腿复活时先 ClearDeadPartnerSlots 再取消。SPEC §17.1.2 写明复活规则（RetainObject 与属性槽自存均构成复活；属性槽真实引用使 SetAttr 自存构成单节点自环，纯 RC 不可回收，与用户自建环同型）。
- **证据**: A/B——修复前守卫断言 `holder.resurrected.value` 读到 AttributeError（对象被无条件释放、槽位复用）；修复后 tests/native_module/test_native_finalize_resurrect.al 两形态（RetainObject 自存 + SetAttrBorrow 自存）全过，断言复活对象属性可读、跨 collect 存活、终结器恰一次；金丝雀 leak objects=0（自存臂的自环由脚本解除后干净析构）。焦点回归 --only native_module,gc 七轮全 PASS（含 GC Stress/Cycle/Full-Forensics 轮）。
- **日期**: 2026-11-30

## 现象

native 形式 `__finalize`（模块对象经 `RegisterObjectMethodN("__finalize")`）在 rc 归零路径同步执行：`RunNativeFinalizer` 以 rc==0 运行模块代码，无保留单元钉住级联；finalizer 内 `api->RetainObject(ctx->obj)`（GcRef 0→1）或 `SetAttr` 自存复活对象后，控制流返回，`UnrefChildSlots + FreeObject` 无条件执行 → 复活的对象被释放，模块句柄/属性槽悬垂，后续使用 UAF（`[SLABDEAD]` 面）。method 形式（类内 `__finalize`）经队列保留单元有保护，native 形式没有。`ReleaseAll`（teardown）同面。

## 影响

依赖 finalizer 释放外部资源的模块在"finalizer 里再引用自己"这一合法写法下触发 UAF。

## 修复方向

native finalizer 运行期间持保留单元（或运行后重查 rc>0 则取消释放，对齐 method 形式的复活语义）；在 SPEC §17 finalizer 契约中写明复活规则。守卫：native finalizer 内 RetainObject 自存 + SetAttr 自存两形态，断言对象存活可再调用；ASan 干净。
