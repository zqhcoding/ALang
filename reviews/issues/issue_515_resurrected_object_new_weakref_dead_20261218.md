# Issue #515: [GC/低] 终结器复活的对象上新建的弱引用不工作

- **分类**: GC（弱引用登记表与终结器复活路径的交互）。
- **风险**: 低。复活本身是受支持的行为（SPEC 17.1.2），复活后对象的弱引用出路静默失效。
- **日期**: 2026-12-18
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_515_resolved.md`）。原状态记录：tofix（2026-12-18 开发方修复，守卫同提交）

## 现象（实测）

macOS arm64 Release。`__finalize` 把对象写回可达容器（`sink.append(this)`）实现复活：

- 复活成功：容器收到对象，`tag` 可读，对象继续可用；
- 复活前建立的弱引用：rc 模式读到 `void`（dying 标志在终结器运行前置位、节点已清空，与主流一致）；
- **复活后新建的弱引用：同样读到 `void`**。dying 标志只在 `FreeObject` 清除，复活使对象不再走到
  `FreeObject`，其整个剩余生命周期内所有弱引用升级都被拒绝。

代码路径：`lang/c/vm/gc_unref.h` 在终结器运行前置位 `kWeakDyingFlag` 并清空节点；
`lang/c/vm/gc_registry.cc:139-142` 只在 `FreeObject` 清除该标志；复活使对象不再走 `FreeObject`。

## 影响

- 弱引用完备性原则（#500）在复活场景失效：开发者为复活对象建立弱观察的标准做法不工作。
- 与主流不一致：Python 中复活前旧弱引用失效、复活后新建弱引用正常。

## 修复方向（已实现）

两条复活路径在确认对象存活后清除 dying 标志：

- 原生终结器内联路径（`gc_destroy.cc` 的 `refcount > 0` 复活分支）；
- 方法形终结器排队清空路径（`DrainPendingFinalizes` 的队列单位释放后，`refcount > 0` 时清除）。

旧弱引用保持失效（节点已在 dying 时刻清空，与主流一致）；dying 标志的清除在分片锁外做即可，
竞态方向只会多拒绝一次升级，对象存活时后续升级都成立。cycle 模式下候选捕获窗口会推迟弱侧清理，
复活使旧弱引用保持解析（模式相关行为，守卫以诊断输出记录，不作为断言契约）。

## 复现

```al
import time
sink = []
class Phoenix {
    tag = 0
    function __finalize() {
        sink.append(this)
    }
}
a = Phoenix()
a.tag = 5
wp = weakref(a)
a = void
time.sleep(0.05)
k = 0
while k < 20000 { t = {"a": k}; k += 1 }
<: str(sink[0].tag)      # 5，复活成功
<: str(wp.get())         # void，旧弱引用已死
w2 = weakref(sink[0])
<: str(w2.get() != void) # 修复前 false（缺陷），修复后 true
```

守卫 `tests/gc/test_gc_weakref_resurrect.al` 覆盖上述断言与真实二次死亡。
