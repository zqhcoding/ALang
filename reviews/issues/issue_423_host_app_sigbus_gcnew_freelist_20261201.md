# Issue #423: [vm/gc·中] 宿主应用 SIGBUS 于 GcNew<Object>：slab freelist 疑似被踩，写入者未定位

- **分类**: VM 运行时（slab 分配器 × 宿主长跑应用）
- **风险**: 中（单次观测、低频；崩点是读者不是写入者，真实破坏源未知）
- **日期**: 2026-12-01
- **状态**: open（2026-12-01 登记；诊断证据与 soak 计划内嵌，需宿主长跑复测）

## 现象（宿主应用实测，macOS arm64）

宿主应用（终端后端 + 定时器高频方法调用，M:N 并行）长跑中单次 SIGBUS（pid 33333），崩溃栈：

```
GcNew<Object> +0x38  <-  VM::GetFrameInfo(int)  <-  ApiGetFrameInfo  <-  VM::InstCallMethod
    <-  InstCallMethodImm  <-  RunCoroSlice  <-  RunCoroUntilDone  <-  VM::Run  <-  main
```

- fault addr `0x10cb9701e`（未对齐，尾字节 0x1e），fault qword 处值 `0x0000c31100000000`；
- 同刻 vm frame：`TerminalBackend::SetCursorVisible`（宿主脚本帧，pc=3，栈深 6/32）；
- 崩溃时 GC drain 高频空转（seq 481-512，全部 freed=0，pages=1007），slab 各桶 freelist 正常；
- 发布构建（AL_MEM_DEBUG 关闭），slab op 环为空，无 ASan/memdbg 证据链。

## 初步定性

`GcNew` 在取 freelist 节点/写对象头阶段踩到坏指针：fault 地址未对齐且落在堆区边界附近，指向
freelist 链路已被此前某次写入破坏，`GcNew` 是第一个踩雷的读者。`0x0000c31100000000` 形似被撕裂的
半写 slot 值（低半字为零、高半字非零），与跨线程无同步的 8 字节拆写模式相符。与 #420 同族：
该宿主应用当时正处于 VM 线程内联终结器 × worker 派发的锁序竞态环境（同一进程约 25 分钟前刚发生
#420 的 watchdog 互等形态）；#420 修复（native 终结器排队 drain）移除了该环境下最可疑的跨线程
slot 撕写源，但未证实即未闭环。

## 下一步（soak 计划）

1. 宿主应用换 #420 修复后二进制重跑等效负载长跑（≥2 小时），确认 SIGBUS 是否随 #420 闭环；
2. 若仍复现：ASan 构建（`bash build.sh -A`）+ `AL_MEM_DEBUG=1`（必要时 `AL_SLAB_TRAP=1`，
   POSIX）下 soak，用 `[SLABPOP]`/canary/`[SLABDBL]` 证据链定位写入者；
3. 若仅宿主环境可复现：按规约蒸馏树内守卫负载（终端后端等价物：定时器高频方法调用 + finalize
   churn），复现命令保留在本单内，不入树外驱动。

## 复现命令（中性化）

宿主应用路径以环境变量带入（`AL_BIN=<repo>/output/bin/al`、`FA_APP_DIR=<host app dir>`）；
树内等效守卫：`output/bin/al tests/socket/test_socket_finalize_mn_parallel_store.al`（#420 守卫，
覆盖并行 finalize churn）。

## 复核（2026-12-07）

审计方复核：宿主长跑（soak） prerequisites 不在本仓可驱动范围，状态无变化；待宿主应用按票内 soak 计划复测。
