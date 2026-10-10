# Issue #124 — [channel/内存安全] 会合与 channelSelect 交接路径引用计数下溢（net -1）：传输对象提前释放/槽位复用别名

- **分类**: 协程运行时（channel 原语 / 值生命周期）
- **风险**: **高**（对象跨零容量会合通道传输后被提前释放，接收方仍持有引用 → UAF / 槽位复用别名）
- **日期**: 2026-10-03
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×3 模式 + 全量套件绿）；原记录：修复 `d2944699`：rendezvous/select 交接的 pin 所有权配平；守护 test_co_channel_rendezvous_object / test_co_channel_select_object_handoff ×3 轮绿）

## 现象（macOS arm64 release，红测复现）

`co` 发送对象过 cap-0 通道（发送方先 park），主协程 `recv` 会合取值后，逐轮复用同形分配。
49/50 轮的接收对象被提前释放并被后续分配复用，`received[0]["tag"]` 读到类型混淆槽位：

```
test_co_channel_rendezvous_object.al:40:24: TypeError: expected integer index for subscript, got: str
```

AL_CH_TRACE 证据（修复前，单轮 pin/unpin 序列）：

```
pin 0x...b08        # park: entry slot(+1) + pin(+1)
unpin 0x...b08      # 接收方取值: pin(-1)
unpin 0x...b08      # 发送方 resume: 再 unpin(-1)  ← 2 次 unpin 对 1 次 pin
```

净 -1：channel 侧 3 次 unref 对 2 次 ref。发送方 resume 路径（send 重派发的 consumed 分支）
无条件 `ChannelUnpin(mine->value)`，而会合取值路径未中和 entry value。

## 根因

三条取值/交接路径未遵守 refill 路径已建立的"pin 随槽位移动、resume 看到 Void 跳过 Unpin"契约：
1. `recv` 会合取值（vm.cc HandleChannelMethod "recv" 的 parked-sender 分支）
2. `channelSelect` recv case 的 `performRecv`（同型代码）
3. `channelSelect` send case 交接给 parked receiver 后立即 `ChannelUnpin(w.value)`（net 0），
   而接收方 resume 又 unpin+erase（净 -1）——对比 direct send handoff（pin 留给接收方 resume）平衡。

注：select 路径的下溢在 release 下被 pair-List 的 RC/sweep 分割（~Object 不释放 listData）偶然掩盖
（表现为延迟释放而非崩溃），但 CHTRACE 证明同样存在双重 unpin。

## 复现

```bash
output/bin/al tests/coroutine/test_co_channel_rendezvous_object.al   # 红（类型混淆）
AL_GC_THRESHOLD=500 output/bin/al tests/coroutine/test_co_channel_select_object_handoff.al
```

## 修复方向

会合/performRecv 取值处 `w.value = Slot::Void()` 中和（镜像 buffer-refill 4310 的契约）；
select send case 去掉立即 Unpin（pin 留给接收方 resume，对齐 direct handoff）。

## 关联

- `test_co_channel_rendezvous_object.al`（红→绿）
- `test_co_channel_select_object_handoff.al`（+ .env AL_GC_THRESHOLD=500 看护）
