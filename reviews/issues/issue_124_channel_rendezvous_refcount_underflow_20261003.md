# Issue #124: [channel/内存安全] 会合与 channelSelect 交接路径的引用计数下溢（净 -1）：传输对象被提前释放，槽位复用后产生别名

- **分类**: 协程运行时（channel 原语 / 值生命周期）
- **风险**: 高。对象经零容量会合通道传输后被提前释放，而接收方仍持有引用，形成 UAF（释放后使用）；或者该内存被复用为其他对象，接收方读到错误类型的别名
- **日期**: 2026-10-03
- **状态**: resolved。2026-10-10 审计方验收通过：3 个模式的守卫测试全部通过，全量套件绿。原记录：修复 `d2944699`，把 rendezvous/select 交接路径的 pin 计数所有权配平；守护测试 test_co_channel_rendezvous_object 和 test_co_channel_select_object_handoff 连跑 3 轮全绿

## 现象（macOS arm64 release 构建，红测复现）

`co` 协程把对象发送过 cap-0 通道（容量 0，发送方先 park（挂起等待接收方）），
主协程 `recv` 会合取值后，测试逐轮分配同形对象复用内存。
第 49/50 轮的接收对象被提前释放，内存又被后续分配复用，
`received[0]["tag"]` 读到了已改为其他类型的槽位：

```
test_co_channel_rendezvous_object.al:40:24: TypeError: expected integer index for subscript, got: str
```

AL_CH_TRACE 证据（修复前，单轮 pin/unpin 序列）：

```
pin 0x...b08        # park: entry slot(+1) + pin(+1)
unpin 0x...b08      # 接收方取值: pin(-1)
unpin 0x...b08      # 发送方 resume: 再 unpin(-1)  ← 2 次 unpin 对 1 次 pin
```

净 -1：channel 侧 3 次 unref 对 2 次 ref。发送方的 resume 路径（send 重派发的
consumed 分支）无条件调用 `ChannelUnpin(mine->value)`，而会合取值路径没有
中和 entry value。

## 根因

下面三条取值/交接路径都没有遵守 refill 路径已建立的契约："pin 随槽位移动、
resume 看到 Void 就跳过 Unpin"：
1. `recv` 会合取值（vm.cc HandleChannelMethod "recv" 的 parked-sender 分支）
2. `channelSelect` recv case 的 `performRecv`（同型代码）
3. `channelSelect` send case 交接给 parked receiver 后立即 `ChannelUnpin(w.value)`（净 0），
   而接收方 resume 时又执行 unpin+erase（净 -1）。对比 direct send handoff 路径：pin 留给接收方 resume，计数平衡。

注：select 路径的下溢在 release 构建下被 pair-List 的 RC/sweep 分割
（~Object 不释放 listData）碰巧掩盖，表现为延迟释放而非崩溃，
但 CHTRACE 证明那里同样存在双重 unpin。

## 复现

```bash
output/bin/al tests/coroutine/test_co_channel_rendezvous_object.al   # 红（类型混淆）
AL_GC_THRESHOLD=500 output/bin/al tests/coroutine/test_co_channel_select_object_handoff.al
```

## 修复方向

会合与 performRecv 的取值处用 `w.value = Slot::Void()` 做中和（对齐 buffer-refill 4310 已建立的契约）；
select send case 去掉立即 Unpin，把 pin 留给接收方 resume，与 direct handoff 对齐。

## 关联

- `test_co_channel_rendezvous_object.al`（红→绿）
- `test_co_channel_select_object_handoff.al`（配合 .env AL_GC_THRESHOLD=500 做守护）
