# 阶段 9 审计方验收报告 —— RC/GC 角色重构与崩溃修复批次（2026-10-15 → 10-25）

> 执行：审计方验收会话（macOS arm64 本机 + Linux x86_64 `Ubuntu 主机` + 下游 FA/ATUI 本地仓）。
> 基线：2bb77e7a（验收主体）/ 712e937a（验收期间并行会话追加 3 个 docs 提交，代码面等同）。
> 结论速览：**基线门禁 1192/1193 + 1170 + 261 + 41（唯一红 = mem_suite gc_cycle_key_member）**；
> 19 张 tofix 中 **14 张验收转正**；**#199 环收集器默认化验收不通过**（新立 #206 致命）；
> 新立 #204/#205/#206/#207/#208 五单；#202/#201 完成根因定案与复现确认。

## 1. 验收范围与方法

- 19 张 tofix 逐单：守卫复跑（门禁三模式内）+ 单内终验条件核销 + diff 审读。
- RC/GC 重构七簇（~80 提交）diff 审读：RC 销毁路径统一 / retainer 注册表 / slab-quorum
  纪律 / mark 根集 / 环收集器与默认翻转 / REFREC 观测性 / native wait points。
- 门禁：全量四形态单轮（main 1193 / single-worker 1170 / stress 261 / GC-stress 41）
  + SPEC 383/383 + UT + mem_suite + cache；本机 release + Linux ASan（LSan 权威门禁）+
  Linux TSan（#137 矩阵）；下游 FA 复现；ATUI 三臂 A/B（新旧构建交替对照）。

## 2. 基线门禁（2026-10-25，HEAD 2bb77e7a，fresh 构建）

| 轮 | Total | Pass | Fail |
|---|---|---|---|
| Main（默认 M:N） | 1193 | 1192 | 1（gc/mem_suite） |
| Single-worker | 1170 | 1170 | 0 |
| Stress | 261 | 261 | 0 |
| GC Stress | 41 | 41 | 0 |

SPEC 383/383；UT 全过；cache 套件 PASS。mem_suite 唯一红 = `gc_cycle_key_member`
FAIL_LEAK 627MB → **#204**（见 §4）。慢例：mem_suite 114s、backpressure 54s。

对照开发方 2026-10-24 记录（1192+1169+261+41 零失败）：本轮出现的红项当时未现，
属判定受机器负载左右的侥幸（详见 #204 单内分析：<2s 免判 + 轮次密度随负载漂移）。

## 3. RC/GC 重构七簇审计结论（静态面全部通过）

| 簇 | 结论 |
|---|---|
| B1 RC 销毁路径统一（fb709a97→revert 0c4d2d61→reland 6b6d2638） | 通过。revert 原因（迭代器容器/生成器槽非持有别名）在 reland 中以三条弱边收口（callable 定义模块弱边、队列 queuePinned、迭代器容器 pin）；`ReleaseChildSlot` 终态与文档一致 |
| B2 retainer/temp-root 共享注册表（8339c910/7ae0fd26） | 通过。thread_local→共享 mutex 注册表正确；cycle 模式 AddTempRoot/RemoveTempRoot pin 对平衡；`SetNativeRetained` flag 方案撤销零残留 |
| B3 slab/quorum 纪律（d80bd2e7/f13f2aee/329fc317/9185e28a/b2280471/70985e22） | 通过。邮戳式双退役判定 O(1)/push、drain 清戳、retired-bytes 压力旁路、verify 预算化；#196 trim_count 实测 0.43s（修复前挂起 >120s） |
| B4 mark 根集完整性（330f9c60/264f8c21/857110de/88652815/85d51751/129eb5c6/f63a84fb） | 通过。每根窗口 add/remove 配对与异常路径闭合；nursery 两笔历史（grace→弃用）终态自洽 |
| B5 环收集器与默认翻转（6bd4a977→93f531fb→0fdc7a05→2ed7bf0f/087ba129/f636bdfd/5e351cec→8008807b） | **行为面发现 #206（致命）**；revert 阻塞的修复链（TLS teardown/弱持有/陈旧写）代码层闭合且行为验证通过（apy 20/20、DEAD_REF canary 20/20、embed UT 绿）；性能面发现 O(island×processed) 嵌套扫描（并入 #202 定案） |
| B6 REFREC 观测性（eec59a69/a4880241/c21a90f9/9a39dfc1/bd8a7c80/ffb4c88e） | 通过。AL_MEM_DEBUG 主开关构建型默认 + env 覆盖；**Linux release 面 REFREC 崩溃 → #205** |
| B7 native wait points（724705c2/1f625c78/107a557e/5924e064/754d47a3） | 通过。quorum 谓词含 waitPointCount_、End 持锁排水闭环竞态、非执行器/收集线程透传；#202 排除其嫌疑（A/B 实测） |

## 4. 新立缺陷（5 单，均附复现与修复方向）

| # | 风险 | 一句话 | 关键证据 |
|---|---|---|---|
| **#206** | **致命** | 环收集器轮次安全检查被持久化 kDestroyDeferredFlag 投毒：首轮之后所有环岛拒绝回收 | GCROUND：R1 freed=8454、R2+ freed=0；CYCLESAFE：失败成员 rc 记账自洽、唯一条件 claimed=1；**修复方案已验证**（幸存者清旗 → freed 128k/轮、live=16）；macOS+Linux 双平台复现；RED 守卫 tests/gc/test_gc_cycle_round_reclaim.al（lastLive=331462） |
| **#204** | 高 | FULL 现场排查模式下的批量环泄漏：verdictScanBudget_=64 × 宽限 2 轮 × 阈值棘轮死亡螺旋 | mem_suite key_member FAIL_LEAK 627MB；KeepAlive 缓存永不再裁；<2s 免判漏洞掩盖 basic/self/mixed；Linux ASan live-floor 面 coro_lifecycle/stress_heavy/bigstring 三例同样红 |
| **#205** | 高 | AL_MEM_DEBUG=1 Linux release 开机即崩（REFREC RA(1/2) 帧链穿走 × LTO 无帧指针） | 确定性 rc=139@VM 构造期首个 GcRef；AL_REF_REC=0 绕过验证；崩溃栈 RecordRefOp←GcRef←StabilizeConstants |
| **#207** | 中 | park_registry_dedup stress 概率性 quiescent-pump 挂起（1/24） | dump：Timers:2 firing:0 与 "nothing armed" 矛盾；select-park 轮询定时器疑似丢失重挂；#200 的 double-run 面 24 轮零复现（其修复本体成立） |
| **#208** | 高 | coroNativeContext 对双锁不配对竞态（Linux TSan 实证） | CoroUnblock unwrap 在 parkedCorosMutex_ 下 delete（park.cc:192），teardown staged-wake 重放在 earlyWakeMutex_ 下解引用（slice.cc:1608）；代码晚于 #137 macOS 矩阵 |

## 5. 逐单验收结论

**转正（14）**：#137（Linux TSan 矩阵全绿：n=1×8 / churn（反复创建并丢弃对象）×3 / safepool UT 0 race；tofix 已
rename _resolved）、#167（归因反转成立 + 守卫 40/40 fresh）、#185、#186、#187、#188
（fresh+cache 双跑）、#190、#192、#193、#194a、#194b、#195（判据修正后探针 PASS——
事件环签名成立；原 CPU 口径差异详见单内审计节）、#196、#197、#198。

**维持 tofix（4）**：#141（Windows 金丝雀复验待 Windows 主机——本会话 Windows 主机被并行开发方会话占用
且重启）、#171（树内放大器 fa_soak137.al 系开发方未提交工件，本轮无法复跑；B2 diff
审读通过；终验待下游）、#191（mem_suite 29/29 被 #204 阻塞；REFREC 核对已由开发方于
10-24 批次完成；shutdown-window SLABDEAD 残留与 #201 同域）、#199（**验收不通过**：
embed teardown 面通过——apy 20/20 + gc_cycle_embed UT + canary 20/20——但默认翻转
被 #206 阻塞；翻转须待 #206+#204 修复后重验全量门禁）。

**open 单处置**：#134/#172/#173/#176/#177/#178/#183 维持（Windows 主机/下游会话本轮不可用）；
#201 **复现确认**（默认臂 2/3 "exit code=-1" teardown 窗口死亡，与单内 2/3 概率吻合，
维持 open）；#202 **根因定案回填**（环收集器默认化 × O(n²) 岛成员扫描 × ASan 放大；
AL_GC_CYCLE=0 恢复线性基线——修复与 #206 同提交）。

**D 阶段回归抽查**：全量门禁（默认收集器）+ gc 类目 AL_GC_FULL=1 等价对照 38/39
（唯一红 = #206 守卫在 FULL 下的 #204 面，符合预期）——已 resolved 高危单在新默认
收集器下无复活。

## 6. 平台会话记录

- **Linux (Ubuntu 主机)**：TSan 矩阵（#137）全绿（n=1×8 / churn×3 / safepool UT 五探针 0
  race，86 TU 逐对象插桩档案链接）；#205 崩溃、#204/#206 跨平台复现确认。ASan 权威
  门禁两轮终态（清场独占重跑后）：**~185 红经逐层归因全部收口为三类非 VM 缺陷**——
  ① http/socket 全类目假红 = 审计方手工 collect 缺口（`make -k` 未续过 `_py` 断点，
  output 里遗留 release 旧件 libhttp/libhv，其 RPATH 指向已被 ASan 重建清空的
  build/lib → libhv 解析失败；补齐 ASan http/libhv 后聚焦复验 189/190、67/67 全绿）；
  ② mem_suite FAIL_LEAK 族 = #204 面（key_member 在独占机器上判定面漂移：第一轮红、
  第二轮绿，ASan verdict 的 dip-trend 二次机会对轮次节奏敏感——#204 判定敏感性
  再添一证）；③ 真残留仅 1 项 → **#210**（fs_scandir 权限可见性 + OVERUNREF 同场）。
  **零 LSan/ASan 内存安全报告**——RC/GC 重构在 Linux 权威泄漏门禁下无新增泄漏。
  流程教训两条入库：权威门禁期间必须独占机器（首轮与 TSan 归档构建同机同跑的
  干扰虽非本轮红因，仍属违规操作）；手工 collect 必须逐项核验（`2>/dev/null`
  掩盖的 cp 失败制造了两小时假信号）。注：`_py` 目标因机器 Python.h 缺失
  （/usr/include/python3.14 为 Pillow 伪头）构建失败，主目标全部建成（未改构建
  系统）。
- **Windows (Windows 主机)**：两台机器中途重启（用户操作），恢复后完成侦察：HEAD 712e937a
  干净且与 origin 同点；并行开发方会话的 3 个 docs 提交在案（含其 #203 string_join
  churn ramp 单）；#196 相关未推送 gc.cc/gc.h 修复经比对已被 master `329fc317`
  邮戳方案取代（patch 已作为证据留存）。**build.ps1 实测 RC≠0 → 新立 #209**（pthread_self
  裸用 ×2 + MnWorkerTrampoline 声明缺失，MSVC C3861/C2039）——**HEAD 在 Windows 不可
  编译，Windows 面矩阵（#141/#172/#176/#178/#183/#192/#173/#196 复测）整体被阻塞**，
  现场日志留存于 <checkout>\build_audit.log。
- **下游 FA**：#201 复现确认（9 跑 3 败：默认臂 2/3 teardown 窗口死亡）。#171 缩比
  验收受**下游漂移**击穿：三臂（HEAD / 翻转提交 / 开发方干净基线 8339c910）全部在
  boot 期死于同一处 atui 应用层 AttributeError（code.al:618 `_provider`，10-23/24
  的 code widget 新路径引入）——放大器在 atui 修复前不可用；HEAD cycle 臂死前
  产生 19,829 条 OVERUNREF（a4880241 信号）而 FULL 臂零爆点，风暴面证据已附漂移
  告警录入 tofix_171（钉版 atui 树复跑可甄别）。详见 tofix_issue_171.md 补记。
- **下游 ATUI**：#202 三臂 A/B + bisect + 零构建甄别完成（§4/#202 单内）。

## 7. 纪律与流程发现

1. **tracker 编号入树 9 处**（README.md §3.3 违反，验收阻塞项）：lang/c/vm/memdbg.h:21、
   gc.h:916、gc.h:1159、event_loop.h:136、A_LANG_SPECIFICATION.md §22.5（"issue #199"）、
   tests/ut/gc_cycle_embed/test_gc_cycle_embed.cc:1/:99、tests/coroutine/
   test_co_waiting_visibility.al:35/:51、tests/functions/
   test_closure_upvalue_late_parent_local_binding.al:2。按 §3.3 应回溯改写（内容
   fixup 回引入提交）；审计方不改实现代码，移交开发方清理。
2. **SPEC §24 环境变量缺口 6 项**：AL_GC_MAX_THRESHOLD、AL_MEM_DEBUG、
   AL_REF_BALANCE_REPORT、AL_SLAB_TRAP、AL_CO_WAIT_CHAIN_DEPTH、AL_EV_DBG 未收录。
   ——两项均已在本轮完成收尾（注释回溯改写 + SPEC 补录，见提交记录）。
3. **撞号处置**：并行会话已提交其 issue_203（string_join churn ramp Windows）；审计方
   原拟 #203/#204 重编号为 **#206**/#204/#205（按 15cbc2fa 先例本地让号），台账与
   交叉引用已同步。
4. **.mem_suite 判定口径**：<2s 免判 + ASan live-floor/RSS-slope 双口径的覆盖差
   已在 #204 单内成文（basic/self/mixed 的历史 PASS 不可作为回收健康证据）。

## 8. 遗留与移交

- 开发方修复队列（按风险序）：#206（附已验证一行修复 + 哈希集合建议，与 #202 同
  提交）→ #204（裁定预算缩放/缓存策略 + mem_monitor 免判口径）→ #208（重放读者
  锁纪律）→ #205（memdbg 帧捕获可移植化）→ #207（deferredWake × 轮询定时器）。
- 修复后重验路径：#206+#204 → 全量四轮门禁回零失败 + mem_suite 29/29 → #199 默认
  翻转复验（apy 20 + embed UT + mem_suite + benchmark gc 行）→ 审计方终验。
- 本会话产物：6 张新单、#137 rename、RED 守卫 1（test_gc_cycle_round_reclaim.al）、
  探针（已蒸馏为 tests/pty/test_pty_backpressure_idle_cpu.al 等套餐守卫）、台账 6 行、SPEC/纪律发现 2 项。

---

## 第二轮验收：开发方 19 笔修复批（2026-10-27，HEAD 9a275a52 基）

> 范围：`80dbc6f9..c50078f1`（开发方对我方 #204/#205/#206/#207/#208/#209/#210 全部落树修复 + 4 个 crash 家族甄别链 + 2 个 feat）。平台：macOS M4（本机）+ Linux Ubuntu 主机（9800X3D）本轮；Windows Windows 主机下轮补验。

### 判定总表

| 单 | 开发方修复 | 审计方判定 | 关键复核证据 |
|---|---|---|---|
| 206（致命） | `80dbc6f9` 幸存者清除投机标记（与审计方验证方案逐字一致） | **验收通过** | RED 守卫 ×3 门禁轮全绿（rounds=50 lastLive=59）；双平台全量门禁零失败；benchmark 冷机复测带内 |
| 204（高） | `acbf789f` 批量反边闭包 + 仅确证 Keep 缓存 | **验收通过** | mem_suite 29/29 双平台（key_member FAIL→PASS，freedTotal 0→267k）；FULL=1 churn 单跑绿（套件 FULL 慢模式×预算截断=伪影）；benchmark 无回归 |
| 208（高） | `82bbfc4d` 注册表锁内快照 | **验收通过** | Linux TSan ×9 报告零 #208 帧面（开发方"全 0 race"表述过宽，残留 race 另案 #213） |
| 205（高） | `db263091` backtrace() CFI 展开 | **验收通过** | 纯净 Release 实机 AL_MEM_DEBUG=1 rc=0（原 139） |
| 207（中） | `bbc8c853`+甄别链（EndSweep UAP 等 4 家族） | **部分闭环** | UAP 面修（开发方 8/8+3/3）+ dedup stress 双平台 4 轮门禁零复现；open 面：premature-free 记账 + collect 持有（TSan 同族见 #213）；tofix_207.md 已被开发方整体改写为本家族单（原挂起定位叙述以台账行为准——单据卫生注记） |
| 210（低-中） | `88f872a6` EINTR 重试 | **验收通过（三分法）** | ① 可见性面=环境（fuseblk/NTFS chmod no-op，探针实证）；② EINTR=无害加固（误诊方向）；③ OVERUNREF 面已消（ASan 四语料 0 echo，对照原 1070） |
| 209（高） | `683b4c97` 七形态 | **待 Windows 主机复验** | 开发方自验 build rc=0 + mn 冒烟；审计方 Windows 会话未执行 |
| 199 | — | **验收通过** | teardown 面 jit×40+退出干净、默认化生效（#206/#204 解锁）；alg 重复调用 SEGV 另案 #212 |
| 191 | — | **终验通过** | mem_suite 29/29 双平台（唯一红面 key_member 转绿） |
| 200 | — | **验收通过** | dedup stress 双平台 4 轮零 double-run（262/262 ×4） |
| 202 | `80dbc6f9` 哈希集合 | **部分验收** | 上游侧过（守卫 ASan rounds=50 lastLive=59）；下游 ut_event 300s 判据仍被 atui `_provider` 漂移阻塞（与 #171 同因） |

### 新立单（本轮）

- **#212（高）**：embed alg 模块模式第二次调用确定性 SIGSEGV——090146ee 基线同型复现=既有缺陷；判别矩阵确证与 GC/环收集器无关。上轮 embed canary 口径缺口（未测 alg 重复调用）如实记录。
- **#213（高）**：TSan GC 引用操作/金丝雀探针竞争家族——9 轮全报（10-15/9/3），帧面 100% 在 DeadRefCanaryHitFast（无所有权协议读已释放槽位）/GcHeader 标志位/BufferCandidate；与 tofix_207 open 面同域。

### #211 定案（测量工件）

被测二进制 = root 属主 ASan 收集件（66MB/libasan 链接/cmp 不一致），"22× 解释器坍塌"= ASan 放大签名；纯净 Release 复测 0.614s。gcc 代码生成嫌疑撤销。二进制身份核验（ldd+cmp）入收集规程。Linux 全量门禁随之解锁并已完成（1196+1173+262+43，唯一红=scandir fuseblk 环境面）。

### 基础设施修复（审计方，本轮 2 笔）

- `9a275a52`：gcc15 -Werror=pessimizing-move 构建断裂（`return std::move(local)`；clang 不报此警告故 mac 门禁漏网）。
- `296a3fc0`：tests/run.sh ASan UT 预载 × uutils coreutils（rust）timeout——fork+wait 使 rust 版 timeout 扫描并泄漏其自身进程，始终 exit 1；预载改 `env` 间接（exec 链清场）。修复前 ut/resume_free 在 Linux 恒红（假红），修复后 3/3 绿。

### 测试纪律发现（移交项）

1. **7251a292 死对象抛错语义无专属守卫**（ref 侧可捕 RuntimeError + unref 侧扣留）——现有 5 个 SLABDEAD 测试不覆盖新默认路径，建议补 AL_DEAD_REF=1 专项测试。
2. **mutex unwind 语义（仅 unwind 释放）无 SPEC 条目**——语义由 vm.h 注释 + 守卫测试承载，建议 SPEC §21 补录。
3. **scandir 测试 FS 感知跳过**（fuseblk/NTFS 挂载上 chmod 前提不成立）——建议 stat 回读模式不变的 skip 分支。

### 待办

- Windows 实机会话：build rc=0 + 全量三模式矩阵（#141/#172/#176/#178/#183/#192/#173/#196 解锁复测）+ #203 churn 复测 + #209 终验。
- atui 修复 `_provider` 漂移后：#171 放大器复跑 + #202 下游 ut_event 判据。
- 开发方修复队列：#213（TSan 竞争家族）→ #212（alg 重入）→ tofix_207 open 面（premature-free 记账 + collect 持有）→ #203（Windows churn）。

### Windows 实机会话（2026-10-27 补录）

- **#209 终验通过**：矩阵前审计方又捕两回归面（`7127d04b` sysmon 裸 pthread_t、
  `7251a292` gc.h 裸 `__attribute__`——开发方 rc=0 验证早于这两个 feat），修复
  `5994f3e6`/`deabae23` 后 build.ps1 rc=0（0 error）+ mn_chaos/dedup 冒烟双绿。
- **#203 转绿**：全量三模式矩阵 mem_suite 29/29，string_join PASS（tail drift
  0MB ≤ 17.7 限，growth settled）。
- **全量矩阵**：1185/1190 + 1167/1169 + 261/261（stress 全绿），SPEC 383/383。
  五红甄别：gc_pool=attribute 面（已修）；iswritable/scandir=夹具家族（#215）；
  safepoint_pool=间歇 livelock（忙等空转不前进，#214，967s 人工终止）；rawmode=单次 flake（#215）。
- **新单**：#214（Windows safepoint livelock + run.ps1 无 per-UT 超时 + checkpoint
  跨运行合并污染注记）、#215（fs 夹具可移植性家族）。
- Ubuntu 主机 侧收尾：Release 纯净态恢复（0 sanitizer 链接，冒烟过）；Windows 主机侧 schtasks
  任务清理、.run_state 陈旧 checkpoint 清除。

### 开发方修复队列（更新）

#213（TSan 竞争家族，需 090146ee TSan 基线对照）→ #214（Windows livelock +
run.ps1 UT 超时）→ #212（alg 重入）→ tofix_207 open 面 → #215（夹具，可移交
测试维护）。

## 2026-10-29 开发方批次审计方验收（RC/GC 角色重构批次 × 三平台会话）

> 被验收对象：开发方 2026-10-28/29 交织批次（GC 批 #206/#204/根枚举重构 + spawn
> 管道 + 现场排查 + coro 完成中枢 + extern 警告语义），审计方会话时点 HEAD
> `06122eb8` → `0ecbac7a`（含审计方中间提交）。执行面：macOS 本机 + Ubuntu 主机 Linux
>（ssh）+ Windows 实机（ssh/schtasks），Windows 主机期间完成检出目录的整体迁移（旧根
> → 新根，路径从略）。

### 三平台门禁结果

| 平台 | 轮次 | 结果 | 残红甄别 |
|---|---|---|---|
| macOS 本机 | gc+coroutine 聚焦 4 轮（214+214+170+44） | 641/642 | 唯一红 = 现场排查自足性守卫在单 worker 轮失败 = 既有 #223 面 |
| macOS 本机 | mem_suite | **27/29** | coro_lifecycle + deep_return_forest FAIL_LEAK = #227 家族（open）；fs_finalize 绿（drain 修复生效）、string_join 本轮绿 |
| Ubuntu 主机 Linux | 全量 gate2（Release）+ utfocus | 64/66（resume_free + mem_suite） | resume_free = 新立 #225（gcc libsanitizer 启动段错误）；mem_suite = deep_return_forest + string_join 真增长形态（#220 升级） |
| Ubuntu 主机 Linux | TSan 九轮协议（3 测试 × 3） | 7/9 轮零报告 | mn_chaos 2/3 轮 3 报告 = 新族 CoroCompletionHub 懒初始化竞争（新立 #226）；#213 所修两面零出现 |
| Windows 实机| 全量矩阵 run 3（迁移后净树 + 真 spawn + flush 修复） | 1188/1201 + 1167/1180 + 259/262 | 14 失败全数甄别（见下表） |
| Windows 实机| run 3 复核（cwd 修复后 withSuites 聚焦） | UT 23/23 + SPEC + cache 绿 | mem_suite 28/29（coro_lifecycle = #227 面） |

### Windows 主机 run 3 十四失败全数甄别（审计方逐项复验）

| 失败 | 根因 | 处置 |
|---|---|---|
| extern_shadow_bytecode / extern_warning_pins(主轮) / co_variants / scandir_iterate_denied / fs_spec_alignment / co_platform_fs_paths / http_serve_handler_fsread / slab_refill_churn / spawn_pipes / spawn_edges / rawmode_off_on_cycle / pty_liveness_key_response（12 项） | **run.ps1 `Invoke-Alang` 未设 `WorkingDirectory`**：Set-Location 不迁移进程 cwd，schtasks 下子进程 cwd=System32，用例内相对路径子进程（`output\bin\al.exe` 探针、`fs.exists("A_LANG_SPECIFICATION.md")`、`os.popen(ALBIN...)`）全断。开发方往轮"手动直跑全绿"与套件数据的矛盾由此对齐 | **审计方修复**（cwd 钉到脚本位置），12 项在真实 harness 下逐项复验 PASS |
| ut/resume_free | **UT 清单缺口**：开发方批次新增 `os_adapter_win.cc` TU（OsSpawnWin），`extra_sources_windows.txt` 未跟进 → LNK2019 | **审计方修复**（清单补 TU），复验 PASS |
| extern_warning_pins（单 worker 轮） | **编译期诊断不随缓存命中重放** + Windows 缓存键 mtime 粒度（重写 ~50ms 内不失效）→ spec 6.7 警告静默 | **新立 #229**（open；跨平台对质：macOS fresh 警告/命中静默） |
| gc_forensics_dump_selfsufficiency | 测试体 POSIX-only shell 语法（`rm -rf`/`ENV=1` prefix）在 cmd.exe 下三连断 | **#215 追加**（测试维护移交） |

### 新立单（本轮）

- **#223 平台维度**（f285d179）：现场排查 dump 的 UUID 段带 Mach-O 门控 → Linux 三轮恒红。
- **#224**（06122eb8）：spawn 管道原语上游实现审计（write NUL 截断契约 + 五形态盲区）。
- **#225**（cc046b9c）：`__asan_default_options` gcc libsanitizer 标志位初始化期启动段错误——gdb 定死 InitializeDefaultFlags→+175 影子加载、垃圾指针；轻档 UT 恒崩/重档 LTO 幸免/macOS 不受累；Linux ASan 泄漏门禁整体下线。
- **#226**（cf6e1937）：CoroCompletionHub 懒初始化无同步（mode_ 裸枚举 + 6 函数指针字段，M:N 并发 sleep 竞争，含野指针调用窗）——#213 验收协议在其所修两面零出现。
- **#227**（6c127420）：完成态协程 HeapFrame 泄漏（per-frame 残余引用单位；holder census + refnode 轨迹诊断 43de1f34 配套）；本批前既有。
- **#228**（6c127420）：CycleRound 缺 retired-buffer drain → **审计方已修**（67cc4b4d）。
- **#229**：编译诊断缓存重放缺口（见上表）。

### 审计方代码提交（本轮）

- `c6001437` fix(harness)：run.ps1 退出句柄 flush（rc=0 误判族）。
- 本轮 cwd 修复 + resume_free UT 清单补 TU（见上表两行）。
- `67cc4b4d` fix(gc)：CycleRound/Collect 双路 DrainDeferredFrees（#228；#176 Windows fail-fast 面随之消除，Windows 主机两轮复核 fs_finalize PASS）。
- `43de1f34` feat(gc)：AL_FRAME_LEAK_SCAN holder census + AL_CO_TRACE 轨迹（#227 现场排查工具）。
- `48db1f6c` test(mem_suite)：泄漏判定改产线循环收集器形态（与 Windows 孪生对齐；AL_GC_FULL=1 硬编码移除）。
- `0ecbac7a` fix(vm)：census 调试格式符（Linux LP64 uint64_t≠unsigned long）。

### 台账刷新

- #176 → 已修复（drain 根因，Windows 主机双轮 fs_finalize PASS）。
- #220 → 判据面收口（run 3 Windows 主机全 PASS；残余 = #227 面）。
- #183：pty_liveness 双轮 FAIL 甄别为 cwd 缺口非用例回归（tofix_183 更正注记）。
- #213：验收协议在其所修两面零出现（TSan 9 轮）；新族分案 #226。
- #202/#171：atui `_provider` 漂移仍阻塞下游判据（维持 open）。

### 待办（移交）

- 开发方修复队列：**#226**（hub 懒初始化）→ **#225**（asan_default_options 启动段错误，gcc 侧）→ **#227**（帧泄漏，审计方 census 工具已备）→ **#229**（缓存重放/键语义）→ #212（alg 重入）→ tofix_207 open 面。
- 测试维护（可移交）：#215 追加面（forensics Windows 臂平台分支）；warning_pins 可选自保钉（--bytecode-cache=disable）。

### 净树全量复核矩阵（已收口，2026-10-29 22:13 Windows 主机）

"已排入"的净树复核已完成（`matrix` 门禁日志（机器本地文件名从略），3 轮，cwd 修复 + GC 面修 +
真 spawn 同树）：

| 轮次 | 结果 |
|---|---|
| 主轮 | **1200/1201** |
| 单 worker | **1179/1180** |
| stress | **262/262** |
| mem_suite | **PASS**（716s，#227 的残留现象在产线收集器形态下未出现） |

唯一失败 = `gc/test_gc_forensics_dump_selfsufficiency.al`（#215 追加面：
Windows 臂 POSIX shell 语法，已归档移交）。本轮即 cwd 钉扎（`b56c13d2`）、
GC 面修（`67cc4b4d`/`43de1f34`/`48db1f6c`）的 Windows 实机验证轮——本轮验收
闭环。

### 第二轮续验收·续（2026-10-30，开发方修复批 #225-#229 审计）

**修复批验收（我方原立单全数闭环）**：

- **#226 → resolved**：`d65e28a0` initMutex_ 双检锁 + acquire/release 发布序
  （指针写先于 mode_ 宣告）——代码审读通过 + TSan mn_chaos ×4 全 rc=0 零报告
  （修复前基线 2/3 轮 3 报告）。
- **#225 → resolved**：`d4983426` raw environ 扫描（零拦截函数调用）+ hook
  及助手 no_sanitize(address)——Ubuntu 主机 实弹重建轻档 UT detect_leaks=1 ×3 全
  rc=0（修复前 4/5 启动段错误零输出）+ Linux 套件 resume_free 绿。
- **#229 → resolved**：`66aee2a0`（缓存载荷诊断段重放）——warning_pins
  fresh+cache 双跑全 PASS（修复前缓存命中零输出）+ 套件绿；Windows 缓存键
  mtime 粒度面同批收口。
- **#215 追加面**：`71ec1731` 守卫平台分支（Windows SKIP=SEH/WER 契约 +
  single-worker leg2 skip=公开缺陷腿）——Windows 实机 SKIP 臂 rc=0。
- **#227/#228**：`28654ba4` spawn 队列 pin + `67cc4b4d` cycle round drain +
  `f05b3fec` trapped 页释放——Windows 主机 mem_suite rc=0（新 envelope 判定全绿）。
  **注**：Ubuntu 主机 mem_suite string_join/deep_return_forest 增长形态仍在
  （gate4 实测）——#220 Linux 面维持跟踪，不回退两单。
- **新特性**：CLI `--pack/--install/--uninstall` 生命周期（`9ed5ccb8`）——
  self-extract UT 全绿（lifecycle/e2e/CLI 三层）。

**门禁**：本机四轮全零失败（1211+1188+265+47，ASan 二进制在场下更强判据）；
Ubuntu 主机 gate4 @ 全 HEAD 1210/1212（残余=forensics Linux UUID 面 + mem_suite 两
增长面）；Windows 主机聚焦批全绿（守卫 SKIP 臂/双 spawn/mem_suite rc=0）。

**新立 #230（中高）**：fs_finalize 用例成本爆炸——macOS 39+ CPU 分钟不终止
（基线秒级）、Windows 主机 6× 放大（716s）、Ubuntu 主机 正常；`48db1f6c` 产线收集器判定形态
× 新 drain 路径成本放大，平台分叉指向 macOS finalize churn 热点。套件
mem_suite 段时效失效，开发方需 case 预算 + drain 热点收敛。

**测量纪律**：本机 benchmark 一度呈现 10-20× 统一"回归"——实为并行会话
`-A` 构建收进 output/bin/al（ASan 放大，C 参照不受累为判别性证据）；Release
重建后全带内（dict_get_set 2396 / gc_pause 166 / class_instantiate 1222）。
#211 教训（被测二进制身份核验）适用于本机自建产物，后续基准前一律
`otool -L | grep -c asan` 核验。

**移交队列（更新）**：**#230**（fs_finalize 成本）→ **#223 Linux 面**
（ELF build-id 待补）→ **#220 Linux 增长面**（string_join /
deep_return_forest）→ #212 → tofix_207 open 面。

## 审计轮二（2026-11-03，HEAD `12abaf13`——开发方 135 笔批验收）

**范围**：`aba7f2a9..12abaf13` 全量——GC 深水批（canary 代际门/候选 claim race/newborn TLS 批/ FULL 门 grace/注册批量回退）、M:N 三形态 + 懒提升、JIT 覆盖扩展（dict/string 下标 trace、int() cast、arm64 float guard 修复、例外传输热路径、JITSTATS）、CLI pack 扩展（参数直通/app tag/AL_APP_DIR/--app-version/终结互斥）、小契约修复批 #242-#256、SPEC 五部重构 + 英文版、ENABLE_PY/ENABLE_RUN_TENSOR opt-in 化。

**门禁**：
- Release 双轮 **1252×2 = 1251/1252**（唯一失败 `test_co_channel_select_timeout_uaf.al` = #256 预期红守卫，双轮一致、无跨轮不一致）。
- ASan 聚焦五轮（gc,coroutine,os,fs）：264×3 + 174 + 47 全绿。
- mem_suite cycle 门 **29/29**（含 deep_return_forest、string_join 翻绿）。
- benchmark Release 全带内（对照开发方新基线：dict_get_set 443/449、gc_pause 143/140、throw_propagate 80/81、try_catch_hot 134/134、class_instantiate 1012/1022——JIT 例外传输与覆盖扩展收益保持）。
- FULL 门 #230 实弹：`AL_GC_FULL=1` mem_rc_grow_drop 轮末 live 收敛波动 2k-11k（修复前 +2370/轮→42k）。

**验收判定**：#236、#242-#252、#254、#255 直跑守卫翻 resolved；#227/#228/#229/#230/#232/#233(主签名)/#235/#237/#226 本机实弹复核通过；#209/#214/#219 遗留簿记补翻 + 20 份 tofix 档案 rename `_resolved`。**待远端**：#222（Windows 主机 19:00 后）、#225/#223-Linux（Ubuntu 主机 待连）。

**新立（TSan 审计轮）**：
- **#257（高）**：M:N worker 侧 `CanBeCycleMember` 候选筛查 × 主线程释放路径竞争——macOS TSan coroutine 全类目扫描发现，worktree 基线 A/B（aba7f2a9）确证窗口被本批 `a2d19f0e`/`fa0a2b8f` 候选快速路径放大至 4/4（基线 2/8）；第二报告为 Slab Free × 并发原子写（UAF 级）。触发面 = `test_co_channel_select_object_handoff.al`。
- **#258（中高）**：残留竞争族三件（upvalue 关闭/读取并发、`LangJitLoopTick` 计数器双写、跨 worker 共享对象 attr）——A/B 确证全部先于本批；族 C 待语言层承诺定案。另甄别 9 用例为 TSan 慢化预算超时（非竞争）。
- **协议教训**：套件 runner 不回收测试 stderr，TSan 报告在套件日志恒计 0——竞争甄别必须逐用例直跑捕获 stderr。

**遗留队列（更新）**：#257/#258（新立）→ #256（开发方已修正根因方向：信道 send-park 丢失唤醒，修复由认领方跟进）→ #222/#225/#223-Linux（远端复核）→ #220 Linux 增长面 → #233 残留面 / #239 / #240 / #241 / #253 / #234 设计项 → #202/#171（atui `_provider` 漂移外部依赖）。

## 审计轮三（2026-11-04，Windows/Ubuntu 主机 实机日 + 第三方上报）

**构建修复（本机改+提交，bundle 送远端验证）**：
- `cab9d112`：stdio.cc 补 windows.h（stdin 路径从 vm.cc 抽取时丢失——MSVC 全量 DWORD/HANDLE/ReadConsoleInput 未声明）；native_class_plugin.cc TU 级 #undef GetObject（wingdi 宏碰撞）。Windows 主机 build.ps1 rc=0。
- `6f6c114d`：**slot.h 顶部守卫式 #undef**——重档 UT 构建未定义 SKIP_RUN_TENSOR → vm.h 拉入 executor 链 → kernel_lib.h 的 windows.h 抢在 slot.h 前定义宏 → 声明被改写 GetObjectA → 9 张重档 UT 全灭（C2039）。主构建靠 tensor 门跳链侥幸存活，**开 RUN_TENSOR 的 Windows 主构建同雷潜伏**。Windows 主机干净轮 UT 9 张全绿 + BUILDFAILS=0 收口。
- `b56d00ab`：run.ps1 UT 构建失败输出写入文件（First-40 窗口被 50+ 源文件 cl 回显占满吞错误——本次三角定位的关键工具）+ fs 符号链接夹具 skip 臂 os.exit 笔误改 exit 内建。
- `（测试修复）`sfx app-tag 夹具硬编码 /tmp 在 Windows 重根到 cwd 盘——改 TMPDIR/TEMP/仓库本地三级回退。

**Windows 主机干净轮（jit,fs + WithSuites @ 06268146）**：UT 全绿、mem_suite PASS、fs 绿；残余失败 = **#260 家族三张**（str 下标误编译 sumZ=41/4000、dict 下标总和错值、if-else 形状 x86 录制 abort 零 IR——双 x86 工具链交叉证据，arm64 全绿）。

**新立**：#261（Windows popen cmd /c 引号契约失守——四测试脸同根：dup_kwarg/graph_nested_reject/repl_stdin_contract/logging_stream_target；遮蔽 #254/#242 守卫的 Windows 真实状态；spawn argv 为对照通道）、#262（第三方上报：App 内核 spawn 子进程 >~450B 帧应答后死亡、≤~410B 存活、裸 al 父进程同帧存活；今日批内二进制触发——证据补全清单在单，复现走 tests/handover）。

**#259 事件**：770a61de 将预期红守卫写入仓库（listDir×search 递归交织 slab 腐坏，单线程确定性 SIGSEGV）——审计方本机 rc=139 复现；开发方同日自立案（7747d43b，吸收审计方 03:39Z dump 证据），审计方代立文件撤销。**该单为当前最高危 open（致命级）**。

**Ubuntu 主机 终态**：同步至 06268146；门禁双轮 1251/1254（3 失败 = #259/#256 预期红 + #260）；mem_suite **29/29**（#220 Linux 增长面 string_join/deep_return_forest 翻绿）；#223 现场排查守卫 Linux 面 rc=0（uuid/build-id 断言过）；#225 ASan 轻档 UT ×4 rc=0（行已翻 resolved）。

**遗留队列（更新）**：**#259（致命，开发方认领中）→ #260（致命，x86 JIT 三面）→ #262（高，证据补全）→ #261（中高）→ #256 → #222（Windows 主机 safepoint_pool 五探针直跑待补——本轮 UT 全绿含 safepoint_pool，注意二者非同一物：套件 UT=编译直跑，#222 验收=工单配方五探针）→ #233 残留 / #239 / #240 / #241 / #253 / #234 → #202/#171（atui 外部依赖）**。
