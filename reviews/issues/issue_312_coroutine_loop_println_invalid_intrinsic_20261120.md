# Issue #312 — [vm/coroutine] main 先结束时 loop 内 println 报 "invalid intrinsic"（协程内未被观察到的 fault）

- **类目**：vm（协程调度与内建指令派发）。缺陷类型：fault 未被捕获，最终以 RuntimeError 抛出
- **风险**：中。任何「协程循环内调用 println/print，而 main 不等待」的脚本都会在协程
  恢复时报 unhandled exception，退出语义受损（rc=1）
- **日期**：2026-11-20（在 #299 的审计仪器冒烟测试中发现。2026-11-23 从 #300 重编号，
  因为那个编号已被并发的 linux-gcc 构建中断票据占用）
- **状态**: resolved（2026-11-23 根因确认并修复 `4ec2da092`：stdout 所有权等待的 park
  把 pc 回退了两次，StdoutOwnershipWait 内部回退与调用点回退落在同一个 slice 上叠加，
  恢复点于是落在参数压栈指令上，重新压入参数后再次执行调用，读到的是旧的参数槽。
  契约改为 StdoutOwnershipWait 不回退，由调用点自己完成单次回退（InstStdCout 与
  intrinsic epilogue 各自负责）；故障形态 10/10 转绿，四轮套件全绿）

## 现象（实测）

```al
function A() {
    i = 0
    while i < 2 {
        println("loop-print")
        i += 1
    }
}
co A()
<: "main done\n"
```

main 打印 "main done" 之后运行结束，处于 READY 的协程恢复执行循环内的 println 时抛出
`RuntimeError: invalid intrinsic`，并以 "unhandled exception in coroutine" 上报，进程 rc=1。

对照：用 `time.sleep(0.2)` 让协程先完成，两行 loop-print 正常输出，rc=0；
协程内不在循环里的 println（`co A()` 直接调用函数体）也正常。触发条件是
main 先结束，并且协程从循环内部恢复执行 println。

## 复现命令

```bash
output/bin/al /tmp/aud3.al     # rc=1, invalid intrinsic
# 加 time.sleep(0.2) 在 co 之后 → rc=0
```

## 影响

- 协程恢复路径上的 println/print 派发在运行收尾阶段失效。intrinsic 校验所依赖的运行态
  数据在收尾之后是否被清空尚未确认；fault 没有被静默处理，而是以 RuntimeError 抛出；
- 与 #299 属于同一领域（退出阶段的协程与 native/intrinsic 状态）。修复时需要一并检查
  RunCoroSlice 收尾路径上的派发前置条件。

## 根因方向

- 协程 slice 恢复时，println 的 intrinsic 派发在运行收尾阶段（主协程已 DONE、调度器已
  停止）命中校验失败分支。疑似派发所依赖的 E() 运行态或 codes() 上下文在 Run 返回
  之后被清空或失效；
- 也可能是循环上下文的 intrinsic 预解析结果（loop 内指令缓存的派发槽）在协程恢复时
  已经失效。

## SPEC 引用

SPEC §16 协程（main 先结束时的 READY 协程处置）；内建指令派发契约。

## 源码证据

- 复现脚本共三份（/tmp/aud2-4，随进程退出已不存在）。stash 对照确认故障与
  `419832628` 的审计仪器无关，pre-audit 二进制同样报错。
