# Issue #312 — [vm/coroutine] main 先结束时 loop 内 println 报 "invalid intrinsic"（协程未观察 fault）

- **类目**：vm（协程调度 × 内建指令派发）/ 缺陷（fault 逃逸为 RuntimeError）
- **风险**：中——任意「协程循环内 println/print 且 main 不等待」的脚本在协程
  恢复时报 unhandled exception；退出语义受损（rc=1）
- **日期**：2026-11-20（#299 审计仪器烟测时发现；2026-11-23 自 #300 重编号——该号已被并发的 linux-gcc 构建中断票据占用）
- **状态**: resolved（2026-11-23 根因定锤并修复 `4ec2da092`：stdout 所有权
  等待 park 的双重 pc 回退——StdoutOwnershipWait 内部回退 + 调用点回退在同
  一切片叠加，恢复落在参数压栈指令上重推参数，重执行调用读到旧参数槽。
  契约改为 StdoutOwnershipWait 不回退、调用点自持单次回退（InstStdCout /
  intrinsic epilogue 各自负责）；故障形态 10/10 转绿 + 四轮套件全绿）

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

main 打印 "main done" 后运行结束，READY 协程恢复执行循环内 println 时抛
`RuntimeError: invalid intrinsic`，以 "unhandled exception in coroutine"
上报，进程 rc=1。

对照：`time.sleep(0.2)` 让协程先完成 → 两行 loop-print 正常输出，rc=0；
协程内非循环 println（`co A()` 直接调用体）→ 正常。即触发条件为
「main 先结束 + 协程从循环内恢复执行 println」。

## 复现命令

```bash
output/bin/al /tmp/aud3.al     # rc=1, invalid intrinsic
# 加 time.sleep(0.2) 在 co 之后 → rc=0
```

## 影响

- 协程恢复路径的 println/print 派发在运行收尾态失效（intrinsic 校验依赖
  运行态数据，收尾后被清空？），fault 未被静默化而是逃逸为 RuntimeError；
- 与 #299 同域（退出期协程 × native/intrinsic 状态），修复时需一并审视
  RunCoroSlice 收尾路径的派发前置条件。

## 根因方向

- 协程 slice 恢复时 println 的 intrinsic 派发在运行收尾态（主协程已
  DONE、调度器停止）命中校验失败分支——疑似派发依赖 E() 运行态或
  codes() 上下文在 Run 返回后被清空/失效；
- 或循环上下文的 intrinsic 预解析（loop 内指令缓存的派发槽）在协程恢复
  时失效。

## SPEC 引用

SPEC §16 协程（main 先结束时的 READY 协程处置）；内建指令派发契约。

## 源码证据

- 复现脚本三份（/tmp/aud2-4，进程内已消亡）；stash 对照确认与
  `419832628` 审计仪器无关（pre-audit 二进制同报错）。
