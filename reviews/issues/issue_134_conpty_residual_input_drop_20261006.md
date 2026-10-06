# Issue #134 — [模块/pty·中高] Windows ConPTY 输入偶发丢失在 #133 修复后仍残留，下游 e2e 断言后冻结 75s+

- **分类**: 原生模块（`modules/pty/` Windows ConPTY 输入投递）+ 下游 ATUI 测试 harness 交互
- **风险**: **中高**（非确定性：修复 #133 的负载死锁后，空闲系统下仍反复出现单个按键/点击
  事件丢失；丢失发生在下游断言等待窗口中时，下游 e2e 实测 75s+ 无新输出、进程存活。
  注：写入侧背压实测已排除 `pty.write` 无界阻塞升级链，冻结形态指向读取/断言循环）
- **日期**: 2026-10-06
- **状态**: open（探针已落位：极简形态 0/16，需按窗口操作/重绘形态扩展探针）
- **发现途径**: 下游 FreeAccess/ATUI e2e（Windows，ConPTY），#133 修复二进制（14:33 构建，
  含 `da1_handshake`）之上继续观察：错误消息前半段已全部消除，但**按键/点击丢失仍每轮出现**，
  且挂起形态转移到了 harness 的输入写路径。

## 现状（#133 修复之后）

#133 的查询驱动应答已上线：输出读路径命中 DA1 查询即写 `ESC[?6c`，并取消启动盲爆发。
但按 `tofix_issue_133_resolved.md` 自述，启动盲爆发**仍保留为兜底**（~1s × 100ms tick），
且注明"残余盲写只会在 ConPTY 解析器内与用户按键相撞"——这正是本次观察到的丢失窗口候选。

## 实测证据（2026-10-06，空闲系统，修复二进制）

下游 e2e smoke（51 断言）三轮全部命中同一类丢失，位置集中在**启动后/进入目录/窗口操作后**
的首次按键注入：

1. **004 双胞胎**（RUN2/RUN3）：`Enter` 进入空目录 docs/ 后，断言等待 5s 仍见旧 cwd
   （`hdr(false)empty(false)r0(...C:/Users/.../fa_e2e_smoke_xxx...)r29(NOR 23B main.al...)`），
   即进入按键被吞、应用从未导航。
2. **c-wheel 挂死**（RUN3）：`FA-E2E-052 c-wheel-scrolled` FAIL 后，下一步 `WheelUp` 后
   harness 冻结（进程存活 500s+ 被工具强杀，输出停在 FAIL 一行）。初判为写阻塞，但
   `pty.write` 背压实测已排除写侧（见下），此处形态待读路径采样澄清。
3. **看护进程现场采样**（本轮，两例冻结）：
   - 例 A（010/012 两连败后冻结）：smoke 累计 CPU 99.17 且冻结期增量 ~0.05 → freeze 窗口内
     几乎不耗 CPU（与限时等待或阻塞读一致；写侧背压已排除，见下）。
   - 例 B（004 FAIL 后冻结 75s+）：smoke 每 3s 采样 CPU 增量 2.6~3.1（忙碌罚 75 秒但零新
     输出），App 子进程增量 0.5~1.1（存活、轻度活动）；冻结后 9s 复盘 smoke 仍 +2.77、app +0.84
     ——两侧进程都活着，但断言链不再推进。smoke 内全部等待点均已限时（WaitRow*/DrainFor 预算
     8s），唯一无界操作是 `pty.write`，故该"忙碌且无输出"窗口的解析器中必存在一个未被识别为
     超时的读/写组合，有待探针归位。

## 探针实测（2026-10-06，修复二进制，agent/pty_input_drop/driver.al）

独立探针已落位：`agent/pty_input_drop/driver.al`（ALang 原生，复用 in-tree
`tests/pty/app_liveness.al` fixture 为子进程，与下游 harness 同构：spawn → 等首帧
→ 注入单键 → 限时等待对键入的渲染响应；以 `KEY:<seq>:<ord>` 响应为活性判据，
输出增长不构成判据——对齐 #133 沉淀的 `test_pty_liveness_key_response.al`）。

两轮各 16 次注入（延迟 50/300/800/1500ms，覆盖启动盲写窗口 ~1s 内外部）：

- 空闲负载（默认）：**0/16 丢失**
- 轻度并发（`AL_PROBE_CHURN=1`，后台分配 churn coroutine）：**0/16 丢失**

**结论**：极简「spawn→单键」形态不复现残留丢失。丢失依赖更完整的 harness
交互形态（首帧前的 DA1 交互、多帧渲染节奏、窗口/导航操作触发的重绘与输入写
交错、盲写兜底窗口的精确相撞时刻），极简探针命中不到该窗口。据此将机制假设
收敛并追加探针形态。

## pty.write 背压实测（2026-10-06，Windows ConPTY）

为检验假设 3 的升级链前提（"输入丢失 → `pty.write` 无界阻塞 → 永久挂起"），
以停读输入的 ConPTY 子进程直接测量 pty.write 的阻塞行为。子进程 raw mode、
首帧后完全停读 stdin（对齐 harness 冻结形态）：

| 写形态 | 结果 |
|---|---|
| 单次 4MB / 8MB / 16MB | 分别 3.4s / 6.7s / 13.4s 返回，无无界阻塞 |
| 子进程已退出后写 8KB | 0ms 返回 |
| 40 × 8KB 连写（停读期间） | 累计 257ms，逐包线性，无塌陷 |

结论：`pty.write` 对 ConPTY 停读/退出子进程均**不无界阻塞**（16MB 内恒返回）。
假设 3 的"输入丢失 → 写永久阻塞"升级链站不住；RUN3 轮 500s 挂死更可能是
harness 读取侧或 ConPTY 解析器的非写路径，需在冻结现场采样读路径而非归因写。

## 机制假设（按证据强度排序）

1. **写读交错（窗口操作/重绘期）**：丢失全部出现在「进入目录/窗口操作后的首次
   按键」或「连败断言后的下一步输入」——即应用处于持续重绘、键入写被 ConPTY
   解析器在输入路径上与输出排空交错时被吞。极简探针（无窗口操作、注入即出）
   命中率为零，与本假设自洽。
2. **残余盲写相撞**（#133 tofix 自述）：启动兜底爆发窗口（~1s）内注入的按键与
   DA1 应答写在同一 ConPTY 输入管道相撞被丢弃。仍是候选（开机附近丢失偏多），
   但两者可并存。
3. **harness 侧无界点**（下游联合责任，ATUI 侧记录）：`harness.al` 的
   `Send/Key/Click/Wheel*/Paste` 全部同步 `pty.write` 无超时。上一版假设"输入
   一旦丢失，等待升级为挂死"——**背压实测已排除写阻塞升级链**（单次 16MB、
   写后退出、40 包连写均返回），故该点从"挂死成因"降级为"读路径澄清后复查"。
   冻结实例（例 A 冻期 CPU 增量 ~0.05、例 B 忙碌读 75s 零输出）指向 harness
   读取/断言循环而非写入，需在 ATUI 侧记录读路径采样。

## 复现命令（Windows，host 相关——负载/时序相关，无法内树确定性复现）

```bash
# 下游证据的最短复现：完整 e2e 套件在修复二进制上跑三轮，观察 004/010/012/052 是否再现
# （本机 2026-10-06 每轮至少命中 1 处，且 RUN3 以 c-wheel 位置 500s 挂死）。
cd D:/repo/freeaccess
AL_MODULE_PATH=D:/repo/atui/native/lib D:/repo/alang/output/bin/al.exe tests/e2e/smoke.al

# 探针（已落位）：极简 spawn+单键形态，空闲与并发各跑一轮（每轮 ~1min）
cd D:/repo/alang
D:/repo/alang/output/bin/al.exe agent/pty_input_drop/driver.al        # idle
AL_PROBE_CHURN=1 D:/repo/alang/output/bin/al.exe agent/pty_input_drop/driver.al
# 2026-10-06 实测：两轮均 0/16 丢失——极简形态不复现，丢失需完整 harness 交互形态
```

关键判据：以"按键注入后的应用输入响应"为活性判据（对齐 #133 沉淀的
`tests/pty/test_pty_liveness_key_response.al`）；输出增长不构成判据（pty 流控）。