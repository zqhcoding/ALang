# Issue #488: [GC/低] upvalue 创建不计入 GC 触发量，已丢弃闭包的捕获值滞留

- **分类**: GC（回收触发条件）。
- **风险**: 低。不是泄漏：闭包被丢弃后，持有捕获值的失效 upvalue 在下一次回收轮次会被释放；但回收
  轮次目前只由容器分片分配推动，闭包密集而容器分配稀少的程序看不到回收轮次，捕获值的滞留时长
  不可预期。
- **日期**: 2026-12-16
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_488_resolved.md`）。原状态记录：tofix（2026-12-16 开发方修复，待审计方验收。修复记录见 `reviews/issues/tofix_issue_488.md`）

## 现象（实测）

捕获变量的闭包被丢弃后，其捕获的容器仍被失效 upvalue 持有，直到下一次回收轮次的后清扫阶段才
释放。回收轮次只由容器分片分配触发：只创建闭包、不分配容器的程序在丢弃闭包后，捕获值一直占用
内存。

macOS arm64、release 构建、rc 模式。创建并丢弃 5 万个捕获列表的闭包，读取 `gc.stats()["live"]`：
不推动分片分配时 live 不回落；随后分配一批临时字典触发回收轮次后回落到基线。

## 复现

把脚本存为文件，用 `output/bin/al <脚本>` 运行（rc 模式为默认，无需设置环境变量）：

```al
import gc

function MakeKeeper() {
    junk = [1, 2, 3]
    return function() {
        return len(junk)
    }
}

base = gc.stats()["live"]
i = 0
while i < 50000 {
    f = MakeKeeper()
    i += 1
}
# 此处没有任何容器分片分配，live 不回落。
<: "after closures dropped: live=" + str(gc.stats()["live"] - base) + "\n"

# 分配临时字典推动回收轮次，live 回落到基线。
k = 0
while k < 20000 {
    t = {"a": k}
    k += 1
}
<: "after container churn: live=" + str(gc.stats()["live"] - base) + "\n"
```

## 根因方向

`lang/c/vm/coro_types.h` 的 `UpvaluePool::NewUpvalue` 分配 upvalue 时不做 GC 触发记账；分配
入口（`lang/c/vm/gc.cc`）只在容器分片分配路径被调用。修复方向：upvalue 创建计入触发量，让闭包
密集的程序也能推动回收轮次。

## 影响

- 闭包密集程序的内存占用随丢弃闭包的捕获值滞留，滞留时长取决于无关的容器分配节奏。
- 守卫用例随修复提交，本单的复现命令内联在上文。
