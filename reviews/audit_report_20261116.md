# 审计方报告: 2026-11-16

范围：全部问题单修复情况审计（台账 × 票据文件 × 守卫三向核对）+ 2026-11-11 后
实现提交审计（29e9586e..c381833c 共 71 提交）+ ASan 聚焦门禁（13 类目 + SPEC/UT/
mem 子套件 × 七模式轮）。构建状态遵守会话约束：主仓 release、审计仓 ASan，
均 `-i` 增量编译到 HEAD c381833c。

## 1. 修复验收（resolved ×2）

| 单 | 修复提交 | 验收证据 | 裁定 |
|---|---|---|---|
| #282 native wait × in-flight round 悬挂链双 free | `ecf42914` | **高危单「已修未录」**：修复、issue 文件、守卫 `test_co_safepoint_uvchurn.al` 三者与 2026-11-11 同提交写入仓库，但状态行保持 open、无 tofix 档案、台账无行。三处修复内容与单内根因方向逐条对应（ExecutorNativeWaitEnd 删 collecting_ 早退 / GcGuard 到达区分 pending-inflight / UpvaluePool 收锁两阶段 reap）；守卫 ASan 直跑 PASS，coroutine 类目四模式轮绿 | resolved（档案补建 `tofix_issue_282_resolved.md`） |
| #287 终端 pane 关闭挂死（SysMon abort / 协程栈 BUS） | `68a33f5e` + `c7ba7cc9` | 契约守卫 `test_pty_close_inflight_read.al` 6 断言 + `test_pty_close_stuck_writer_bounded.al` ASan 直跑 rc=0；负控探针 probe_stage/probe_stage_b/probe_wedge_w1-w4 全有界；pty/socket/coroutine 四模式轮绿。**文件层修复**：单据曾以 `issue_287_open.md` 建档（状态字段入文件名，违反命名协议），关单 rename 后永久票缺失，已补建 `issue_287_pty_terminal_pane_wedge_20261116.md`；archive 内陈旧 issue_100 引用改指 issue_286（该修复现属 recvArmed 单） | resolved（票文件补建） |

复核确认无回归的关单（守卫直跑 rc=0）：#281 抛出暂存释放（mem_suite
exception_rethrow 在 ASan 构建以新末态 live 上限判据 PASS：final 1368 / 220 轮）、
#283 codec NUL、#284 bytes 自拼接、#286 recv-on-peer-reset。

## 2. 台账核对（hygiene 批）

- **31 张 resolved 票的 issue 文件头状态行与台账对齐**：#199 #200 #203 #204 #205
  #206 #208 #209 #210 #212 #213 #214 #215 #216 #225 #226 #229 #236 #242–#252
  #254 #255——多数自 2026-10-27/11-03 验收后头行未刷新（程序化三向核对：
  summary 状态列 ↔ issue 头状态行 ↔ tofix 档案存在性）；
- summary #190 表行 tofix→resolved（2026-11-11 已验收、表行漏刷）；
- #25 行补「单据合并于 tofix 档案、无独立 issue 文件」协议偏差注记（#181 先例）；
- `tofix_issue_281_resolved.md` 按协议补建（修复记录原仅存单内 2026-11-13 节）；
- #282/#285 台账补行（#282 转 resolved 见上；#285 为 11-14 既有立案漏登）。

## 3. 11-11 后实现提交审计（71 提交）

**逐 diff 深审（与内存安全直接相关的改动）**：

- `ecf42914`（#282 修复）：屏障双漏洞关闭论证成立（in-flight 等待不触堆、
  guard 临时对象由 native-held refs 注册表覆盖；两阶段 reap 锁外 delete 级联
  无重入死锁）。验收见 §1；
- `8393ab2b`（#281 修复）：InstThrow 栈顶 move + 显式释放暂存槽，Exception 自持
  副本进 transport 记录；全仓 TrThrow 调用点排查结论复核成立；
- `888daa4b`（safepoint 到点 data-release 批 splice）：与 FlushNewbornBatch 同一
  「轮转一次锁」纪律，审计样本增加字段（flags）仅供只读现场排查；
- `68a33f5e` + `c7ba7cc9`（#287 修复）：有界回收子进程（WNOHANG 截止 + DrainMasterQuiet
  先于挂断）/ 读侧 ctx 登记（对称写侧、取消位 + 50ms 切片 poll）/ 暂存唤醒统一
  CancelStagedNativeWake / VM 侧 park-install 吊销陈旧模块暂存项
  （RevokeStaleModuleWakes 与 CancelStagedNativeWake 锁序逐字一致）。审读通过，
  **但未同步 resume_free UT 桩 → #291**；
- `54491c21`（#286 修复）：recvArmed 单次交付闸门：四个挂臂点、全部终态化站点
  （成功/EOF/错误/超时/清理）与 accept 交付同款闸门，connect 路径保持 0（早
  RST 等内核）。审读通过，守卫 10/10（开发方）+ 直跑 rc=0（本轮）；
- GC 系列拆分与显式 collect（`d2f42a53` 零逻辑变更声称 / `62b87c10` / `448e27ec` /
  `1ab3ded0` / `3568ff70` / `0fb66de9` / `84b11b2c` / `1ae007ce`）：diff 审读通过，
  **但 ASan 维度暴露 §4 的三张新单**；
- canary/计数器/alloc-site 系列（`3300094b` `e99d0b90` `efe3b786` `bd5e150f`
  `26018863` `37a5cd9d` `b3459f44` `309bfcbf` `5aa7a3bf`）：以现场排查与观测设施为主，
  11-14 release 基准表证明热路径零可测成本（在案）；ASan 慢构建下的预算判定
  见 §4 mem_suite 节；
- 功能批次（socket bytes/accept、http SSE 逐请求流上下文：shared_ptr 所有权
  模型正确、fs copyFile/mkDir、os isatty、json float 保真双 marker、time strftime
  动态缓冲、pty wait 双模式、module-api GetAttr flatAttrs）均带 SPEC 同步与
  守卫/行为固定测试，套件对应类目本轮全绿。

## 4. 新立案（4 张，全部 ASan 门禁暴露——gc 系列的 release 门禁盲区）

| 单 | 风险 | 要点 |
|---|---|---|
| **#289 弱容器包装对象提前释放** | **高** | `test_gc_weak_containers.al` ASan 3/3 确定性 use-after-poison @ `WeakWrapperDead+0x40`。**立案当日开发方闭环 `f57d8f28`**：真根因=包装注册表 wrapperFor 裸借用 × prune 死键向量析构放掉最后单位（崩溃轮无任何 collect，rc 路径释放——审计方单内 collect 语义假设经开发方探针修正）。审计方复验：test_gc_weak_containers rc=0（原 3/3 UAP 消除）+ 新守卫 wrapper_map_ownership（修复前必红精确崩序）+ weak_container_stress 全 rc=0；档案 `tofix_issue_289_resolved.md` 补建 | **resolved**
| **#290 rcAudit 审计游走读封毒内存** | 中 | 同上提交加固：DiagRound 子边/rc-diff 走查与三处 collector 登记表读取前封毒探测（命中记 corrupt 继续走：让审计报告损坏，而不是毒崩），两守卫 SIGABRT→断言红（expected-red TODO 头在案）。**工具卫生问题已处理；残余 = freed-but-linked 节点 + 弱容器 key referent 延迟释放造成的固定对象记账记录不一致（#268 家族）**，strict corrupt==0 断言待 consume 路径实现完成后转绿 | **partial（open 维持）**
| **#288 双 sanitizer 运行时实例** | 中 | libhttp/libhv 经 fab392bd（11-03）把运行时依赖 @loader_path 化 + `output/lib` 打包副本，主二进制与其余模块 @rpath 解析 CLT 原件；stdlib logging 顶层 import http → logging(16)/http(~50)/socket(2) 类目在 ASan 无预载直跑整类 abort、build.sh 包装环境（verify_interceptors=0）下 logging 仍 BUS "nested bug"——**当前无环境能让这三类目在 ASan 通过**；ut/cli 4 项（打包件冷启动）同源。判别实验：暂移打包副本 + 预载 → ASan 问题消失。门禁盲区：ASan 聚焦类目集不含这三类、release 门禁无 ASan |
| **#291 resume_free UT 桩缺 SetAttr** | 低 | `68a33f5e` 在 PtyRead 恢复路径新增 `__readCtx` 注销写点（api->SetAttr），UT 桩未实现 → 空函数指针调用 SEGV（pc=0，帧链已符号化 PtyResumeErrorCase）；修复 = 桩补 no-op SetAttr |

**关联观察（未单独立单，移交开发方并入 #289/#290 修复验证）**：

- GC Full-Forensics 轮 7/73 失败（全为 ~480s 超时挂死）：closure_container_churn /
  coro_cancel_frame_churn / coro_rethrow_queue_ref / list_method_receiver_park_churn /
  mn_channel_forin_park / mn_send_park_forin / slab_cache_walk_select_cancel；
  其中 coro_cancel_frame_churn 直跑（默认模式）rc=0——属 full+stress 组合下的
  收敛性问题；
- mem_suite 双 FAIL_BUDGET：deep_return_forest（602s / 84 轮 / 峰值 10.5GB /
  `[SWEEPKEEP] cls=list rc=1 kept: holder island rooted outside the mark roots`
  307.9 万对象——#281 签名在 scales 上重现）与 intern_key_escape（600s /
  92 轮 / 峰值 11.2GB）；两者在 11-11 ASan 门禁（18/19，仅 exception_churn 红）
  均 PASS → 窗口回归，与 #289 collect 语义嫌疑同域；
- test_gc_slab_cache_walk_select_cancel 在 single-worker + full-forensics 两轮红、
  test_gc_module_mode_matrix 在 forced-parallel + gc-cycle 两轮红、
  coroutine/test_co_anonymous_forms 在 forced-parallel 轮单次红——均属上述一组问题；
- SPEC `9_list/7_methods/9_reverse/test_method_reverse` 套件红但直跑 rc=0
  （runner Broken-pipe 干扰段，判 runner 瞬态）；
- SPEC `17_memory_governance/2_lifecycle_finalize/test_finalize` 红为设计内
  （committed-RED，类方法 finalizer 未实现完成，baselines.md 在案）。

## 5. 门禁数据（ASan 聚焦七模式轮，全量跑完）

选择：`--only gc,coroutine,socket,pty,http,exception,codec,json,fs,os,time,module,logging
--with-suites`（--fresh）。

| Round | 总数 | Pass | Fail | 备注 |
|---|---|---|---|---|
| 1 主轮 | 537 判定 | 467 | 70 | 含 SPEC/UT/mem_suite 聚合条目 |
| 2 单 worker | 506 | 438 | 68 | |
| 3 强制并行 | 505 | 437 | 68 | |
| 4 stress | 262 | 214 | 48 | |
| 5 GC stress | 73 | 71 | 2 | |
| 6 GC cycle | 73 | 71 | 2 | |
| 7 GC full-forensics | 73 | 66 | 7 | 60m48s（7 项 480s 超时） |

失败分解：~310 项归 #288 环境问题（logging/http/socket 三类目 × 各轮 + 受累 SPEC
条目 + ut/cli）；实质缺陷 = #289（weak_containers ×4 轮）/ #290（rc_audit ×5 轮
+ SPEC）/ #291（resume_free）/ Full-Forensics 挂死族 7 项 / mem_suite 双
FAIL_BUDGET / mode_matrix+anonymous_forms 零星轮。守卫直跑 rc=0：#281 探针族、
#282 uvchurn、#283 codec NUL、#284 bytes 自拼接、#286 recv-on-peer-reset、
#287 pty 契约 ×2、与 #289 相邻的守卫（weak_container_operators/weakref）、与
#290 相邻的守卫（gc_module_mode_matrix 主轮/stats_surface）。

**fix `f57d8f28` 后聚焦复验（`--only gc` 六模式轮，ASan）**：主轮/单 worker/强制并行 71/72（唯一红 = test_gc_module_rc_audit 的 committed expected-red 严格记账断言）、GC stress 72/72、GC cycle 72/72、GC Full-Forensics 64/72（8 项 480s 超时族维持）。#289 的修复在所有模式下转绿；超时族立案 **#292**（开发方 f57d8f28 不覆盖该收敛问题）。

**构建状态注记**：两仓 `-i` 到 HEAD 完成（alang release、alang-tmp ASan，CMakeCache
ENABLE_ASAN on/OFF 核验 + nm asan 符号计数 11202/0）；`output/bin/al` 由 build.sh
复制步刷新（build/lang/al 18:54 未重链接，-i 无源变更无重编）。

## 6. 移交与裁定

- **开发方修复队列（按优先级）**：#292（Full-Forensics 收敛专项：8 项超时族 + mem_suite 双 FAIL_BUDGET 同签名）→ #291（单点小修）→ #288（打包/引用风格单一化 + 门禁类目补缺）；#290 残余并入 #268 的固定对象记账核对；
- 台账动作已执行：§2 清单 + §4 四张新票入 summary（2026-11-16 审计方审计轮节）；
  README.md 进度行同步；
- open 台账终态：#134 #172 #177 #178 #187(tofix) #201 #218 #221 #241 #253 #268 #285 #288 #290(partial) #291 #292；
- 裁定沿用 2026-11-07/11-11 先例：平台受限单代码审阅验收、聚焦套件制、
  命名协议违规即票即修（issue_287_open.md 还原 + #286 撞号迁移记录在案）。
