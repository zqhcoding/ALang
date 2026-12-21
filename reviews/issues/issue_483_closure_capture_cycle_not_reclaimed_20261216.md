# Issue #483: [GC/待定性] 经过闭包捕获变量的引用环在 cycle 与 full 模式下不回收

- **分类**: GC（环收集；闭包与 upvalue 持有的引用在环扫描中的处理）。
- **风险**: 中。生产默认的 rc 模式按设计不回收环，不受影响。受影响的是 cycle 与 full 两个诊断模式
  对这类环的回收，以及依据这两个模式得出的泄漏判断。
- **日期**: 2026-12-16
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_483_resolved.md`）。原状态记录：tofix（2026-12-16 开发方修复，待审计方验收。修复面为 full 模式；cycle 模式另行定性，见 `reviews/issues/issue_493_cycle_mode_closure_cycle_uncharacterized_20261217.md`。修复记录见 `reviews/issues/tofix_issue_483.md`）

## 现象（实测）

容器持有一个闭包，闭包又捕获了这个容器。容器不再被外部引用之后，环收集器在 cycle 与 full 模式下
都没有回收它。列表、字典和类实例都是这样。对照形状"列表把自身作为元素"能正常回收，说明环收集本身
在工作，残留只出现在经过闭包捕获变量的环上。

macOS arm64、release 构建。每种形状创建 2000 个对象并保持引用，然后统一丢弃，再分配一批临时字典
推动回收轮次，读取 `gc.stats()["live"]` 相对创建前的变化：

| 形状 | cycle 模式 | full 模式 |
|---|---|---|
| 列表把自身作为元素 | 回收 | 回收 |
| 列表持有捕获它的闭包 | 残留，五次测量约为 1480、1880、3750、4030、4030 | 稳定残留约 4000 |
| 字典持有捕获它的闭包 | 残留约 4300 | 残留约 4000 |
| 类实例持有捕获它的闭包 | 残留约 1400 | 残留约 2000 |

每个列表环包含两个被计数的对象（容器对象和它的数据对象），"约 4000"表示 2000 个环全部残留。
cycle 模式下残留的比例随回收轮次的时序变化。

## 复现

把下面的脚本存为文件，用 `AL_GC_MODE=cycle AL_GC_THRESHOLD=5000 output/bin/al <脚本>` 运行，
再把模式换成 `full` 运行一次：

```al
import gc
import time

function MakeSelfList() {
    box = [0]
    box.append(box)
    return box
}

function MakeClosureCycle() {
    box = [0]
    box.append(function() {
        return len(box)
    })
    return box
}

function Churn(n) {
    k = 0
    while k < n {
        t = {"a": k}
        k += 1
    }
    time.sleep(0.05)
}

function Measure(label, mk) {
    Churn(20000)
    base = gc.stats()["live"]
    kept = []
    i = 0
    while i < 2000 {
        kept.append(mk())
        i += 1
    }
    Churn(20000)
    kept = void
    r = 0
    while r < 10 {
        Churn(20000)
        r += 1
    }
    <: label + ": live delta after drop=" + str(gc.stats()["live"] - base) + "\n"
}

Measure("self-containing list", MakeSelfList)
Measure("closure capture cycle", MakeClosureCycle)
```

## 与可追踪容器的关系

已追踪的容器同样受影响。观察器闭包捕获了它所观察的容器时，这个容器在两种模式下都会残留，与容器是
直接登记还是经传播获得观察器无关，也与容器是否保持整数存储无关。

整数存储的已追踪列表在环收集中被当作叶子（`CanBeCycleMember`），不会成为回收候选。经过这种列表的环
必然经过它的观察器闭包，所以这一点没有造成额外的残留。登记观察器时把列表转出整数存储，目前也不会让
这类环变得可回收。

## 根因方向

未定位。`lang/c/vm/gc_children.h` 的注释写明，由 C++ upvalue 内存持有的引用在环扫描中只做可达性
遍历，不计入节点的内部边，经过闭包的环因此看起来总带一个外部引用。定性时需要核对试探删除对这类
引用的处理。SPEC 17.2.3 写明显式 collect 在任意模式下均可回收环，与实测不一致，需要一并处理。

## 影响

- 在 cycle 或 full 模式下用内存套件判断泄漏时，这类环会被报成残留。
- 依赖诊断模式回收环的程序，在这类形状上持续占用内存。
- 守卫用例随修复提交，本单的复现命令内联在上文。

## 修复处置（2026-12-17）

根因已在修复中定位：full 模式孤岛判定跳过 callable 槽，经闭包 upvalue 的引用单位不可见；修复后反向图记录经闭包的边，清扫在清槽级联与释放之间补一次失效 upvalue 重收。修复面限定为 full 模式，cycle 模式的残留维持既有行为，另行定性见 `reviews/issues/issue_493_cycle_mode_closure_cycle_uncharacterized_20261217.md`。完整根因与验证记录见 `reviews/issues/tofix_issue_483.md`。
