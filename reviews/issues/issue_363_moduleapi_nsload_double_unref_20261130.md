# Issue #363: [api·高] EnsureNativeModuleLoaded 缓存命中路径无条件 GcUnref：第二次按需加载即释放模块命名空间

- **分类**: 模块 API（模块加载包装）
- **风险**: 高（同一进程第二次触发某原生模块按需加载，命名空间 rc 归 0 释放：缓存表悬垂、GC 根走查写已释放槽、后续调用 UAF）
- **状态**: resolved（2026-11-30，本提交）：`EnsureNativeModuleLoaded` 缓存命中路径改为返回带单元引用（GcRef 后返回），与两条创建路径所有权契约对称——import 路径的栈槽与 module-api 包装各自平衡手中这一单元，命中借用的形状不再消费缓存单元。
- **证据**: A/B——旧二进制守卫默认模式静默通过（释放后的槽被良性复用掩盖），`AL_DEAD_REF=1` 下复现 `[CRASH] why: dead-object unref (refcount path reached freed slab memory)`（第三次包装调用的 GcUnref 命中已释放命名空间）；修复后同一探针干净（parse=7），tests/native_module/test_native_ensure_module_cache.al（三次包装触发 + json.parse + collect 压力）全过。焦点回归 --only native_module 全轮 PASS。
- **日期**: 2026-11-30

## 现象

包装（`module_api.cc` EnsureNativeModuleLoaded 段）调用 `vm->EnsureNativeModuleLoaded(name)` 后无条件 `GcUnref` 包装引用。VM 侧：首次加载路径创建 GcRef + 缓存 GcRef，包装的 unref 平衡创建引用 → rc=1（缓存单元），正确。缓存命中路径返回**借用**指针（无单元），包装仍无条件 GcUnref → 消费掉缓存单元，rc=0 即释放。`nativeModuleCache_` 与 GC 根走查的裸指针随后悬垂；同进程第二次 `Response.json()`（http 适配器每次调用都触发 json 模块按需加载）即可命中。

## 影响

下游任何"每请求触发模块按需加载"的形状在第二次调用崩溃/腐蚀堆。

## 修复方向

包装改为"命中即借用不 unref"（VM 侧返回是否新建的标志，或包装先查缓存）；或在 VM 侧命中路径也返回带单元引用。守卫：api_probe 模块连续两次触发同一模块 EnsureNativeModuleLoaded，断言命名空间存活可调用；http Response.json() 双调用探针。
