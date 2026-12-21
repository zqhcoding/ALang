# Issue #492: [GC/中] full 模式不回收实例属性指回自身的单对象自引用

- **分类**: GC（full 模式孤岛判定；自环边处理）。
- **风险**: 中。full 是诊断模式，生产默认的 rc 模式按设计不回收环，不受影响。依据 full 模式做泄漏
  判断时，自引用对象会被误报为残留。
- **日期**: 2026-12-16
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_492_resolved.md`）。原状态记录：tofix（2026-12-16 开发方修复，待审计方验收。修复记录见 `reviews/issues/tofix_issue_492.md`）

## 现象（实测）

full 模式下，实例属性指回自身的对象在丢弃后全部残留。对照形状"列表把自身作为元素"能正常回收，
说明容器子槽上的自环可以回收，实例属性槽上的自环不行。

macOS arm64、release 构建、full 模式。创建 2000 个对象保持引用后统一丢弃，再用临时字典推动回收
轮次，读取 `gc.stats()["live"]` 相对创建前的变化：

| 形状 | full 模式 |
|---|---|
| 列表把自身作为元素 | 回收 |
| 实例属性指回自身 | 残留约 2300（2000 个对象加时序噪声） |
| 实例持有捕获它的闭包（issue_483 同族） | 残留约 2000 |

## 复现

把下面的脚本存为文件，用 `AL_GC_MODE=full AL_GC_THRESHOLD=5000 output/bin/al <脚本>` 运行；
换成 `AL_GC_MODE=cycle` 再跑一次可看到同样的残留：

```al
import gc
import time

class Node {
    link = void
}

function MakeSelfNode() {
    n = Node()
    n.link = n
    return n
}

function Churn(n) {
    k = 0
    while k < n {
        t = {"a": k}
        k += 1
    }
    time.sleep(0.05)
}

Churn(20000)
base = gc.stats()["live"]
kept = []
i = 0
while i < 2000 {
    kept.append(MakeSelfNode())
    i += 1
}
Churn(20000)
kept = void
r = 0
while r < 10 {
    Churn(20000)
    r += 1
}
<: "self-attr: live delta after drop=" + str(gc.stats()["live"] - base) + "\n"
```

## 根因方向

`lang/c/vm/core/gc_roots.cc` 的 full 模式孤岛判定在构建反向边时丢弃自环边（recordEdge 对起点等于
终点的边直接返回）。自引用对象的孤岛内没有任何内部持有者，判定把它当作外部可达保留。修复方向：
保留自环边，判定把自环视为孤岛内部引用，不产生外部可达的结论。

## 影响

- full 模式的泄漏判断对自引用形状误报。
- 依赖诊断模式回收环的程序在这类形状上持续占用内存。
- 守卫用例随修复提交，本单的复现命令内联在上文。
