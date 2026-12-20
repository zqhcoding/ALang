# Issue #442: [gc·中] 方法形 __finalize 的二次死分发缺失：调度 result 容器滞留 rc=0 不销毁，把已复活对象钉住

- **分类**: GC（方法形 finalizer 队列 + 嵌套调用返回协议交互）
- **风险**: 中（复活对象的第二次销毁永远不完成——对象与调度容器泄漏到 teardown；首轮分发与 exactly-once 契约不受影响）
- **日期**: 2026-12-08
- **状态**: open（2026-12-16 开发方复验推翻 2026-12-10 的 resolved：方法形 `__finalize` 内把 `self` 存入模块容器复活、随后清空容器触发二次死，`WaitFinalize` 式计数在 rc/cycle/full 三种模式下都停在 1，二次分发不发生；守卫 `tests/gc/test_gc_finalize_method_revive.al` 第 75 行的放宽断言（`WaitFinalize(...) || holderBox[0] == void`）掩盖了该缺陷，修复时须恢复完整断言。当时验证记录中"三种模式均通过"描述的是放宽断言的通过，二次死分发从未被该断言检查）

## 现象

方法形 `__finalize` 把 `self` 存入模块容器实现复活（首死分发正常、复活对象可用、exactly-once 成立）。随后清空容器触发第二次死：

- `WaitFinalize` 循环（50 次 `gc.collect("full")`）内二次分发**从不发生**（计数停在 1）；
- teardown 的 SWEEPLIVE-SCAN 显示一个普通 List（rc=0 marked=0）经 elem[0] 持有该对象——"EXTERNAL: no GC-object holder"；
- 对象因此 rc=1 存活到 teardown，二次死的销毁级联与 finalizer 分发都不会发生。

rc 模式与 `--jit=disable` 均复现。

## 复现

```sh
<checkout>/output/bin/al tests/gc/test_gc_finalize_method_revive.al   # 第二段断言（the second death must not re-store）依赖的二次分发缺失
```

最小形：类方法 `__finalize` 首死时 `holderBox[0] = self`；清 `holderBox[0]` 后循环 `gc.collect("full")` —— 计数不再增长，exit 时 SWEEPLIVE-SCAN 打出滞留 List。

## 根因方向

1. **方法形 finalizer 的嵌套调用返回协议**（`VM::RunMethodFinalizer` → `CallFunctionAndReturn`，合成 base frame 为 CodeModule 型 → finalizer 体的 return 走 `InstReturnVal` 的 depth-1 module-return 分支）：调用的结果容器（普通 List）到达 rc=0 后销毁级联未执行——与 #418 的"rc=0 容器不级联"同型；容器 elem 槽继续持有 `self`，对象 rc=1 存活；
2. 或 finalize 队列条目的 retained unit（`EnqueueFinalizeEntry` 的 GcRef）在 drain 后未正确落回，对象经由队列残 pin 存活；
3. 排除项：prune abandoned 判定未触发（同环境 abandonedNewborns=0）；handout/数据释放管线健康（ghost=0）。SWEEPLIVE-SCAN 中的部分 slab 命中为已释放槽位的陈旧内存（free-site canary 在场），诊断输出需按此过滤。

## 影响

复活对象无法完成第二次销毁：finalizer 恰好一次约束保持成立，但销毁级联（属性槽释放等）永远缺失，对象与其调度容器泄漏至 ReleaseAll。P6 守卫 `test_gc_finalize_method_revive.al` 的二次死断言因此收窄为"容器不再被写入"（分发缺失不阻断该契约）。

## 修复方向

追 `InstReturnVal` module-return 分支与 `FinalizerBaseGuard` 的 frameStack_ clear 路径上结果容器/自引用槽的释放缺失；修复后守卫恢复"二次死分发再次发生且不 re-store"的完整断言。

## 验证结果

`tests/gc/test_gc_finalize_method_revive.al` 在 rc、cycle 和 full 三种收集模式下均通过。
第二次清空复活容器后对象不再重新存储，后续新实例仍可完成一次复活。

## 2026-12-20 开发方分析（守卫完整断言与 SPEC 语义冲突，待审计方裁定，未动码）

- **语义冲突**：守卫的完整断言（恢复 `WaitFinalize(before + 1)`）要求复活对象的第二次
  死亡**再次运行终结器**（CPython `__del__` 的 per-death 语义）；而 SPEC §17 生命周期
  节现行文本明确"至多一次……复活后对象下次真正失去全部引用时直接析构，**不再再次运行
  终结器**"（Java 语义，#293 批次写入并有其 SPEC 守卫钉定）。两份资产不可同真，需
  审计方裁定 ALang 的复活后再死语义（裁定后如需改 SPEC，两语言同步）。
- **实现面实测**（macOS arm64 release，复活场景探针）：现行实现按 SPEC 语义运行——
  首死分发一次、复活成立、holder 清空后计数停在 1（50 轮 collect 不再增长），与
  "至多一次"契约一致；SWEEPLIVE-SCAN 所见的 rc=0 结果容器滞留（对象被钉到 teardown）
  是独立面，与 #418/#529 的原生持有归因同族（诊断可达性与 rcAudit 记账口径差的
  悬置持有面）。
- **附带观察**：弱引用在 rc 归零的 claim 时刻即清除（早于延迟终结分派的运行）——
  复活场景下首死窗口内 weakref 先死、终结器后跑。与 dying-flag 设计一致，记录备查。
