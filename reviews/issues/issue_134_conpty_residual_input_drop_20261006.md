# Issue #134: [模块/pty·中高] Windows ConPTY 输入偶发丢失在 #133 修复后仍存在，下游 e2e（端到端测试）断言后进程冻结 75s+

- **分类**: 原生模块（`modules/pty/` Windows ConPTY 输入投递）+ 下游 ATUI 测试 harness 交互
- **风险**: 中高（非确定性。修复 #133 的负载死锁后，空闲系统下仍反复出现单个按键/点击事件
  丢失。丢失发生在下游断言等待窗口中时，下游 e2e 实测 75s+ 无新输出、进程存活。
  注：写入侧背压实测已排除 `pty.write` 无界阻塞升级链，冻结形态指向读取/断言循环）
- **日期**: 2026-10-06
- **状态**: open（2026-10-10 W6 实机复核：driver_repaint.al 单轮 0/46 不复现（repaint 0/16、
  burst 0/8、resize/early 0）。与"负载/时序相关，无法内树确定性复现"的定性一致，单轮既不能
  确证也不能否证。OS 级 ConPTY 宿主缺陷的定性维持，最终结论待下游 FA harness 会话。
  原记录：2026-10-07 完成根因定位，结论为 OS 级 ConPTY 宿主缺陷。零 ALang 代码的原生对照
  子进程以同一种形态出现同样的丢失；记录模式直读证明注入按键从未成为子进程的控制台输入
  记录，丢弃点在 conhost 输入管道内部，本仓库内没有可修复的代码。缓解措施经实测确认：
  帧合并为单次输出写使丢失率 25%→4.3%（约 6 倍，z≈4.5），但无法归零。探针已归并为套件
  守卫 `tests/pty/test_pty_conpty_startup_key_delivery.al` 与
  `tests/pty/test_pty_conpty_repaint_key_delivery.al`（零 ALang 对照件放入
  `tests/pty/conpty_drop/`），证据内嵌本单）
- **发现途径**: 下游 FreeAccess/ATUI e2e（Windows，ConPTY）继续观察，运行于 #133 修复
  二进制（14:33 构建，含 `da1_handshake`）之上：错误消息前半段已全部消除，但按键/点击丢失
  仍每轮出现，且挂起形态转移到了 harness 的输入写路径。

## 现状（#133 修复之后）

#133 的查询驱动应答已上线：输出读路径命中 DA1 查询即写 `ESC[?6c`，并取消了启动时的盲发
爆发写入。但按 `tofix_issue_133_resolved.md` 自述，启动盲爆发仍保留作保底处理
（~1s × 100ms tick），且注明"残余盲写只会在 ConPTY 解析器内与用户按键相撞"。这正是本次
观察到的丢失窗口候选。

## 实测证据（2026-10-06，空闲系统，修复二进制）

下游 e2e 冒烟（smoke）套件（51 断言）三轮全部命中同一类丢失，位置集中在启动后/进入目录/
窗口操作后的首次按键注入：

1. **004 双胞胎**（RUN2/RUN3）：`Enter` 进入空目录 docs/ 后，断言等待 5s 仍见旧 cwd
   （`hdr(false)empty(false)r0(...C:/Users/.../fa_e2e_smoke_xxx...)r29(NOR 23B main.al...)`），
   即 Enter 按键被丢弃，应用从未导航。
2. **c-wheel 挂死**（RUN3）：`FA-E2E-052 c-wheel-scrolled` FAIL 后，下一步 `WheelUp` 后
   harness 冻结（进程存活 500s+ 后被工具强制终止，输出停在 FAIL 一行）。初判为写阻塞，但
   `pty.write` 背压实测已排除写侧（见下），此处形态待读路径采样澄清。
3. **看护进程现场采样**（本轮，两例冻结）：
   - 例 A（010/012 两连败后冻结）：smoke 累计 CPU 99.17，冻结期增量约 0.05，说明 freeze
     窗口内几乎不耗 CPU，与限时等待或阻塞读一致（写侧背压已排除，见下）。
   - 例 B（004 FAIL 后冻结 75s+）：smoke 每 3s 采样 CPU 增量 2.6~3.1，忙碌 75 秒但零新
     输出；App 子进程增量 0.5~1.1（存活、轻度活动）。冻结后 9s 回顾，smoke 仍 +2.77、
     app +0.84，两侧进程都活着，但断言链不再推进。smoke 内全部等待点均已限时（WaitRow*/
     DrainFor 预算 8s），唯一无界操作是 `pty.write`，因此该"忙碌且无输出"窗口内必存在一个
     未被识别为超时的读/写组合，有待探针定位。

## 探针实测（2026-10-06，修复二进制，startup 探针，现已归并为 tests/pty/test_pty_conpty_startup_key_delivery.al）

独立探针（原 `agent/pty_input_drop/driver.al`，已归并为上述守卫；ALang 原生，复用 in-tree
`tests/pty/app_liveness.al` fixture 作为子进程，与下游 harness 同构：spawn，等首帧，
注入单键，限时等待对键入的渲染响应。以 `KEY:<seq>:<ord>` 响应为活性判据，输出增长不构成
判据，对齐 #133 形成的 `test_pty_liveness_key_response.al`）。

两轮各 16 次注入（延迟 50/300/800/1500ms，覆盖启动盲写窗口 ~1s 的内外两侧）：

- 空闲负载（默认）：0/16 丢失
- 轻度并发（`AL_PROBE_CHURN=1`，后台分配 churn（反复创建并丢弃对象）协程）：0/16 丢失

结论：极简「spawn→单键」形态不复现残留丢失。丢失依赖更完整的 harness 交互形态：首帧前的
DA1 交互、多帧渲染节奏、窗口/导航操作触发的重绘与输入写交错、与盲写保底窗口的精确相撞
时刻。极简探针无法命中该窗口。据此收敛机制假设并追加探针形态。

## pty.write 背压实测（2026-10-06，Windows ConPTY）

为检验假设 3 的升级链前提（"输入丢失 → `pty.write` 无界阻塞 → 永久挂起"），
以停读输入的 ConPTY 子进程直接测量 pty.write 的阻塞行为。子进程 raw mode、
首帧后完全停读 stdin（对齐 harness 冻结形态）：

| 写形态 | 结果 |
|---|---|
| 单次 4MB / 8MB / 16MB | 分别 3.4s / 6.7s / 13.4s 返回，无无界阻塞 |
| 子进程已退出后写 8KB | 0ms 返回 |
| 40 × 8KB 连写（停读期间） | 累计 257ms，逐包线性，无塌陷 |

结论：`pty.write` 对 ConPTY 停读/退出子进程均不会无界阻塞（16MB 内始终返回）。
假设 3 的"输入丢失 → 写永久阻塞"升级链站不住。RUN3 轮 500s 挂死更可能在
harness 读取侧或 ConPTY 解析器的非写路径，需要在冻结现场采样读路径，而不是
归因于写。

## 机制假设（按证据强度排序）

1. **写读交错（窗口操作/重绘期）**：丢失全部出现在「进入目录/窗口操作后的首次
   按键」或「连败断言后的下一步输入」。即应用处于持续重绘状态时，键入写被 ConPTY
   解析器在输入路径上与输出排空交错，按键被丢弃。极简探针（无窗口操作、注入键即
   得到响应）命中率为零，与本假设自洽。
2. **残余盲写相撞**（#133 tofix 自述）：启动保底爆发窗口（~1s）内注入的按键与
   DA1 应答写在同一 ConPTY 输入管道相撞而被丢弃。仍是候选（开机附近丢失偏多），
   两者可并存。
3. **harness 侧无界点**（下游联合责任，ATUI 侧记录）：`harness.al` 的
   `Send/Key/Click/Wheel*/Paste` 全部同步 `pty.write` 无超时。上一版假设"输入
   一旦丢失，等待升级为挂死"。背压实测已排除写阻塞升级链（单次 16MB、
   写后退出、40 包连写均返回），故该点从"挂死成因"降级为"读路径澄清后复查"。
   冻结实例（例 A 冻期 CPU 增量 ~0.05、例 B 忙碌读 75s 零输出）指向 harness
   读取/断言循环而非写入，需在 ATUI 侧记录读路径采样。

## 扩展探针实测（2026-10-07，driver_repaint.al + fixture_repaint.al）

扩展驱动放入同目录（`driver_repaint.al` + `fixture_repaint.al`），判据与极简探针一致：
注入后出现 `KEY:<seq>:<ord=107>`，且 seq 越过注入前的基线值 floor。ConPTY spawn 模式的
同步序列也会渲染 KEY 行，floor 保证只有注入之后的响应才计入判据。四形态：

- **repaint**：16 轮，fixture 以 ~50fps 全屏重绘（每帧 `[H[KRPLT…` + `[8Brplt…` 两行），
  注入单键（延迟 50/300/800/1500ms 各 4 轮），host 全程读流；
- **burst**：8 轮，重绘中连写 `"kk"`（导航形态：进目录键 + 下一步键），两键都须渲染；
- **resize**：8 轮，`setSize(30,100)` 后立即注入（窗口操作形态，空闲 fixture）；
- **early**：14 轮，spawn 后 150~1050ms 扫描注入（空闲 fixture，覆盖启动窗口）。

三轮全量复跑（46 注入/轮 ×3）：

| 形态 | run1 | run2 | run3 | 合计 |
|---|---|---|---|---|
| repaint | 6/16 | 6/16 | 2/16 | 14/48 |
| burst | 2/8 | 3/8 | 1/8 | 6/24 |
| resize | 0/8 | 0/8 | 0/8 | 0/24 |
| early | 0/14 | 0/14 | 0/14 | 0/42 |

丢失与「子进程持续 stdout 重绘」强相关：resize/early（无重绘）三轮全零；repaint/burst
每轮必现（burst 形态 keysSeen=1：双键丢一留一）。丢失在 d=50~1500ms 均匀分布，与 ~1s
启动盲写窗口无相关性。机制假设 2 由此排除为独立主因，假设 1（重绘期交错）成立。

## 根因定位（2026-10-07，OS 级 ConPTY 宿主缺陷；用原生对照做 A/B（对照）实验排除 ALang 运行时）

对照子进程 `tests/pty/conpty_drop/native_child.c`（MSVC 编译，同目录 `build_native.bat`）：
其中零 ALang 代码，纯 Win32 逐项镜像 fixture。EnableRaw 写入相同的 raw 位（清
LINE/ECHO/QUICK_EDIT/PROCESSED、加 VT_INPUT，对齐 `lang/c/vm/vm.cc` EnableRaw）；
重绘字节与帧间隔相同（20ms/帧）；StdinReadyCallback VT 读路径逐行镜像
（WaitForSingleObject + HasCharInputOnConsole + 单发 ReadFile）；重绘线程 × 读线程
对应原来的双协程并发。驱动不变（`AL_TEST_BIN` 指向对照子进程）：

| 对照 | 读机制 | 形态 | 丢失 |
|---|---|---|---|
| 原生对照 | VT ReadFile（镜像 readRaw 路径） | repaint | 2/16 |
| 原生对照 | ReadConsoleInput 记录直读（`AL_NATIVE_CHILD_MODE=rec`） | repaint | 3/16 |
| 原生对照 | VT ReadFile | burst | 3/8 |

结论链：

1. 零 ALang 代码，同驱动、同注入、同判据，仍然出现同样的丢失。readRaw/event loop/输入
   队列/协程调度全部排除，丢失不在 ALang 运行时。
2. 记录模式（绕过 VT→字节转换，直接 `ReadConsoleInput` 消费 KEY_EVENT）同样丢，说明
   注入按键从未成为子进程的控制台输入记录。丢弃点在 ConPTY 宿主（conhost VtIo 管道）
   内部：子进程处理输出、负载较高时，输入管道的字节在记录创建之前就被丢弃。
3. 应用侧双向不可观测：WriteFile 输入管道始终返回成功，丢弃前无任何痕迹，也没有 ACK
   通道。进程内既无法检测也无法规避。
4. resize/early 零丢失，说明窗口操作本身不触发。触发条件是重绘输出与注入并发。

定性：Windows ConPTY 宿主级缺陷。#133 记录的 DA1 应答相撞是同一丢键窗口的特例
（输出路径应答处理与输入解析相撞）；本单证明触发范围更广，任何持续的输出处理负载都会
触发。`modules/pty`、`lang/c/vm` 没有可修复的代码。

## 缓解实测（2026-10-07，帧合并为单次输出写；窗口收窄约 6 倍，不能归零）

帧合并探针（`AL_PROBE_ONEWRITE=1`，fixture 与原生对照同标志）：每帧两行合并为单次
输出写（~90B 一次写）替代两次写。机制：ConPTY 的丢键窗口与输出操作的交错次数相关，
减少输出操作次数即可收窄窗口。

| 帧形态 | 丢失合计（repaint+burst） | 丢失率 |
|---|---|---|
| 两写帧（ALang 3 轮 + 原生 3 轮） | 28/112 | 25% |
| 单写帧（ALang 2 轮 + 原生 2 轮） | 4/94 | 4.3% |

约 6 倍下降（双比例 z≈4.5，p<0.001）。但不能归零：单写帧 ALang 第二轮仍 3/16+1/8，
窗口收窄但仍然存在（单次 ~90B 输出写仍可与注入键在 conhost 内相撞）。下游 TUI / ATUI
harness 的实用缓解即此：把帧缓冲为单次输出写，可数倍降低按键丢失率。彻底消除需要
应用级 ACK+重试，或上游（Windows Terminal/conhost）修复。

## 机制假设判定（2026-10-07 回填）

1. **写读交错（窗口操作/重绘期）**：证实（OS 级）。重绘形态丢失稳定复现（14/48），
   交错点在 conhost 内部而非应用读路径（原生对照与记录模式两步排除）。
2. **残余盲写相撞**：排除为独立主因。丢失在 d=50~1500ms 均匀分布，与 ~1s 启动窗无
   相关性。作为 #133 已知的 DA1 特例仍成立，但不是本单主触发。
3. **harness 侧无界点**（下游联合责任，ATUI 侧记录）：维持原判。写侧背压已排除；
   冻结现场的读/断言循环采样属 ATUI 侧工单，本单范围（ConPTY 输入丢失）就此完成。



## 复现命令（Windows；结果依赖主机的负载与时序，无法在内树确定性复现）

```bash
# 下游证据的最短复现：完整 e2e 套件在修复二进制上跑三轮，观察 004/010/012/052 是否再现
# （本机 2026-10-06 每轮至少命中 1 处，且 RUN3 以 c-wheel 位置 500s 挂死）。
cd <freeaccess-checkout>
AL_MODULE_PATH=<atui-checkout>/native/lib <alang>/output/bin/al.exe tests/e2e/smoke.al

# 极简守卫：spawn+单键形态（原探针蒸馏为套餐守卫；--test 单测运行）
cd <alang>
tests/run.sh --test tests/pty/test_pty_conpty_startup_key_delivery.al   # idle 快档
AL_PROBE_CHURN=1 tests/run.sh --test tests/pty/test_pty_conpty_startup_key_delivery.al
# 原矩阵手跑（4 延迟 x 4 轮）：AL_PROBE_SWEEP=full output/bin/al.exe <守卫文件>
# 2026-10-06 实测：两轮均 0/16 丢失——极简形态不复现，丢失需完整 harness 交互形态

# 重绘/连发守卫（2026-10-07 扩展四形态蒸馏；all 快档=repaint 2+burst 2，full=46 注入 ~4min）
tests/run.sh --test tests/pty/test_pty_conpty_repaint_key_delivery.al
# 实测（三轮，full 矩阵）：repaint 14/48 丢、burst 6/24 丢、resize 0/24、early 0/42

# 原生对照（零 ALang 子进程，根因归位关键步骤；对照件与构建脚本在 tests/pty/conpty_drop/）：
cmd /c tests\pty\conpty_drop\build_native.bat      # MSVC 编译 native_child.exe
AL_PROBE_CHILD=tests/pty/conpty_drop/native_child.exe \
  output/bin/al.exe tests/pty/test_pty_conpty_repaint_key_delivery.al
# 实测：repaint 2/16 丢（VT ReadFile）、3/16 丢（记录模式 AL_NATIVE_CHILD_MODE=rec）、burst 3/8

# 缓解对照（帧合并单写）：
AL_PROBE_ONEWRITE=1 output/bin/al.exe tests/pty/test_pty_conpty_repaint_key_delivery.al
# 实测：ALang 两轮 4/48、原生一轮 0/46——丢失率 25%→4.3%（~6 倍），不能归零
```

关键判据：以"按键注入后的应用输入响应"为活性判据（对齐 #133 固化的
`tests/pty/test_pty_liveness_key_response.al`）；输出增长不构成判据（pty 流控）。
## 2027-01-01 复核（Windows 构建主机，当前树）

本单的两个套件守卫各连续运行 10 轮，全部通过（退出码 0）：`tests/pty/test_pty_conpty_startup_key_delivery.al` 0/10 判负，
`tests/pty/test_pty_conpty_repaint_key_delivery.al` 0/10 判负。本单的最终结论仍待下游端到端测试会话，状态不变。
