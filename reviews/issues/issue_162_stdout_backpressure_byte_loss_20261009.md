# Issue #162 — [vm/stdout/高] stdout 协作写在 pty 积压下尾部写静默丢失，且慢读端退化为涓滴活锁

- **分类**: VM I/O（stdout 协作写 `WriteStdoutCooperative` × 事件循环 drain/resume × shutdown 释放路径）
- **风险**: **高**——所有以 `<:` 重输出且读端慢于写端的进程（SSH 会话、自动化采集、CONPTY 桥、测试 harness）受影响：尾部数据静默丢失（确定性）、长时间传输退化为涓滴不可完成（活锁）。下游 FreeAccess TUI 端到端实测出现间歇性帧损坏与 harness 解码崩溃。
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 蓝军验收通过（反压守卫 69s 双腿 ×2 轮绿 + RestoreStdoutAtExit 退出冲刷核验）。原记录 2026-10-09：形态 1 实测根因为内核级：macOS pty slave 上
  O_NONBLOCK write 成功后立即 exit，tty outq 中未转移的字节被丢弃——VM 侧的
  非阻塞翻转从不恢复即暴露窗口；形态 2 实测为内核粒度而非丢失唤醒活锁：
  pty slave outq 上限 1024 B，每 park/drain/resume 周期恰推进 1024 B，吞吐
  = 1024 × 读端节奏。修复 = `VM::RestoreStdoutAtExit`（退出前冲洗 parked
  余量 + fd 1 翻回阻塞）；守卫按内核上限重定标并移入 tests/io/）

## 修复记录（2026-10-09）

**判别实验（C 级，`/tmp` 下多次重复，结论确定）**：

| 场景（pty slave，1024 B 预填后写 11 B 尾部，立即 exit） | 尾部到达 master |
|---|---|
| write 为阻塞模式 | ✓ 送达（3/3） |
| O_NONBLOCK + 直接 exit | **丢失**（5/5） |
| O_NONBLOCK + 退出前 sleep 50 ms（不翻标志） | **丢失**（3/3，排除纯时序） |
| O_NONBLOCK + 退出前 fcntl 翻回阻塞 | ✓ 送达（3/3，含延迟 50 ms 后翻转） |
| O_NONBLOCK + 退出前 tcdrain | ✓ 送达（3/3） |

**形态 1 修正**：原工单归因「~272-300 只 free 不写」——实测 parked-remainder
丢失是次要缺口；主因是上表的内核行为（非阻塞写成功 ≠ 数据已可读，退出即弃）。
两处一并修复：`VM::RestoreStdoutAtExit()`（vm.cc）在 `~VM`（正常完成路径）与
`EmergencyReleaseAll`（exit()/未捕获异常/oom 路径）挂点——先翻回阻塞（该翻转
本身触发内核转移未写完的 outq 尾部），再以阻塞模式冲刷所有 parked writer 的
余量（与 legacy 阻塞写语义一致）。

**形态 2 修正**：原工单归因「park/resume 衔接重复劳动/惊群」——排除。实测每
周期推进量恒为 1024 B = macOS pty slave outq 上限（C 实验：空 outq 上 128 KB
write 仅接受 1024 B；master 单次 read ≤ 1024 B，cooked/raw 同）。吞吐 =
1024 B × 读端节奏，50 ms 节流读端下上限 ~19 KB/s（96 KB/5s），工单中
100 KB/5s 塌缩阈值在 macOS 上物理不可达。VM 机制本身已达内核上限、无丢失唤醒。

**守卫同步**（授权：本单「修复后转绿作为回归守卫」）：
`tests/pty/test_pty_stdout_backpressure.al` → `tests/io/test_stdout_backpressure_pty_reader.al`
（io 类别预算 90s/ASan 300s，跟随 test_stdout_park_pty_slow_reader 先例）：
stall 轮保持 3 × 4 MB（多 MB parked 余量 + 尾部完整性）；throttle 轮 2 × 768 KB、
读端节奏 50→25 ms（内核上限 ~36 KB/s，~24 s/轮，预算内）；速率看门狗地板
100 KB/5s → 60 KB/5s（缺陷形态 <8 KB/5s 与内核上限之间，双向 3 倍余量）。

**验证**：守卫 45/45 断言双轮 PASS（实测 70.8 s，预算内）；stall 尾部与
throttle 全载荷（含 END 尾行）逐字节完整（0 missing / 0 dup）。

## 现象

子进程以 `<:` 分 64 段突发 8 MB 固定 64 字节记录（`"B" + 9 位序号 + 54 字符 hex 填充`，无
LF/TAB，cooked 模式 OPOST 为 no-op，流字节精确）；父进程经 pty 主端按两种节奏读取并对账。

**形态 1 —— 尾部写静默丢失（stall：父进程在 BEGIN 后停止读取 2 s，读端随后放空）**

| 轮次 | 载荷（8,388,608 B） | 尾部 `END:8388613`（11 B） | child 退出码 |
|---|---|---|---|
| stall r1 | 完整（positional walk + seq census：0 missing / 0 dup） | **丢失** | 0 |
| stall r2 | 完整 | **丢失** | 0 |
| stall r3 | 完整 | **丢失** | 0 |

三轮均为恰好 11 字节缺失（total 8,388,613 == 8,388,624 − 11）——**最后一条 `<:` 的全部
字节在 VM 退出路径上被静默丢弃**，载荷新鲜无损。丢的是"最后一条写"而非固定偏移，指向
退出/释放路径而非流中间。

**形态 2 —— 吞吐塌缩为涓滴（throttle：父进程每 50 ms 读一次，持续反压）**

| 轮次 | 60 s 内到达 | 位置 | child 状态 |
|---|---|---|---|
| throttle r1 | 95,237 B（≈1.1%） | record ~1488 后 | 存活，速率 < 100 KB / 5 s 窗口，永不完成 |
| throttle r2 | 95,237 B | 同上 | 同上 |

健康期对照：单次读可得 ≥ 64 KB（≈1.3 MB/s，8 MB 应在 ~7 s 内完成）；塌缩后每个
park/drain/resume 周期仅推进 ~1 KB（≈70 倍劣化），child 永不退出（60 s 截断时
`poll()` 仍为存活）。早先更长窗口的跑次塌缩起点在 0.57–1.15 MB 间漂移（时序相关），
但塌缩本身每轮必现。

**下游端到端佐证（FreeAccess TUI 套件，同机制）**：间歇性帧中间乱码（`՚%3`/`VƔ+0h`/
`-ڍϿ̈RТ` 插入状态栏文本）、以及 harness 解码器在错位续字节上 `chr(1423584)` 崩溃；
同一棵树间隔数分钟一红一绿（时序敏感），与字节级捕获对照互证。

## 判别证据（排除法）

- **编码器无辜**：字节级捕获对照（读端全力放空时抓取 19,525 B 原始流）UTF-8 严格走查
  0 缺陷，回放渲染逐像素正确——帧编码与内容正确，丢失只发生在积压条件下。
- **harness 解码器无辜**：将捕获流以 single/4096/999/777/逐字节五种分块喂
  `ReplayModel`，全部渲染正确（跨 chunk 的 UTF-8 与 ESC pending 机制工作正常）。
- **`pty:write` 无辜**：原生 pty 写路径"loops write() until all bytes are sent"
  （见 `tests/pty/test_pty_cjk_write.al`），与 `<:` 路径形成不对称——缺陷定位于
  stdout print 路径独有的 park/resume/drain 机制。

## root-cause 方向

stdout 协作写机制（`lang/c/vm/vm.cc`）：

1. **形态 1（尾部丢失）**：`<:` 在 EAGAIN 时把余量挂入 `coroNativeContext` 并 park
   （`WriteStdoutCooperative`，vm.cc ~16287-16315）；VM 退出/`EmergencyReleaseAll`
   释放 parked ctx（~272-300，"shutdown-safe wrapper"）时**只 free 不写**——最后一条
   写若恰逢 park，其余量随退出蒸发。子进程 `exit(0)` 前的末条 `<:` 命中该窗口即
   复现形态 1（当前用例 3/3 确定性触发）。
2. **形态 2（涓滴活锁）**：park → `StdoutWritableCallback`（~1073-1102，回调线程
   `CompleteParkedStdoutWrites` 直接 drain）→ `CoroUnblock` → 协程指令重执行
   "continues from st->off" 的循环中，每次唤醒的实际推进量塌缩至 ~1 KB/周期。怀疑
   回调线程已写进度（`st->off`）与恢复侧重执行写入的衔接存在重复劳动/回退/惊群
   （watch ensure/dismiss 与 `stdoutBlockedCoros_` 的原子性注释多处自证其险），
   需用计数器/日志量化每周期 `off` 前进量定位。
3. **附带排查**：~16317-16319 EPIPE 路径"drop the remainder"属 master 关闭的合理
   语义，但需确认其不会被其他 errno 误触发放大丢失。

## 复现

```bash
timeout 200 al tests/pty/test_pty_stdout_backpressure.al
# 当前预期：exit 1，stall ×3 尾部 11 B 丢失 + throttle ×2 塌缩；
# 修复后预期：全 PASS，测试转绿常驻套件作为回归守卫。
```

场景参数（用例内可调）：载荷 64 × 128 KB；stall = BEGIN 后 2 s 不读；
throttle = 每 50 ms 读一次；速率看门狗 = 5 s 窗口 < 100 KB 判塌缩。
