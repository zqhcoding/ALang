# 审计方报告（2026-11-25）：11-23..11-25 修复批次全量审计 + #323 回归验收 + 台账归一

> 执行环境：本机 macOS arm64（release 工作树 + ASan 工作树，同 HEAD
> `8ddd1eaee`，均增量构建态）。远端 Linux 复验经 bundle 传输（见 §6）。
> 审计范围：11-20 审计方审计后的全部实现提交（11-23 批 12 提交、11-24 批 16 提交、
> 11-25 批 12 提交，共约 40 提交 + 台账/文档提交），以及全部开放/完成单状态核验。

## 1. #323 回归验收（通过，tofix → resolved）

- 守卫 `tests/coroutine/test_co_kqueue_timer_orphan.al` 直跑 3/3 rc=0。
- `tests/run.sh --fresh --only coroutine,eventloop`：**179/179 × 4 轮零失败**。
- 代码审读（`9670737e6`）：`expectedOrphans` 全部读写点均在 `timersMutex` 临界段内
  （DelTimer 的 kevent 在锁外，但 ENOENT→记录→摘除三步的孤儿计数配对在锁内闭合）；
  ident 单调不复用 ⇒ 记录与事件 1:1 消耗；4096 上限触顶后返回 loud ERROR，方向符合
  fail-noisy（失败时响亮报错）；改动严格限 `__APPLE__`。churn fixture 的 `recv + leftover == sent`
  收尾加固成立。
- **验收附带观察**：fixture `test_co_kqueue_timer_orphan_churn.al` 自身按 `test_*`
  命名会被套件在**全平台**独立收集（Linux/Windows 也各跑 8s 负载 + 每轮双实例）；
  无平台 SKIP。非缺陷，建议下轮批次改名/加 SKIP 以省预算。

## 2. 新立缺陷单 #324–#331（8 张；5 枚红（失败态）守卫随单一并入库）

| # | 风险 | 一句话 | 守卫 |
|---|---|---|---|
| **#324** | **高** | JIT float 下标解锁错编：元素地址写进 index IR 寄存器，循环携带的下标局部变量被后续算术污染带回帧（实测出现指针量级的无效索引值导致崩溃，JIT≠解释器）。连带问题：下界检查缺失导致越界读；x86 listData-guard 共享 stub 的栈上修复错位 | `tests/jit/test_subscript_index_reuse_poison.al`（RED） |
| **#325** | **高** | #293 finalizer 延迟队列 full-mode 提取路径保留了指向同轮已释放伙伴对象的属性槽：drain 时执行方法体会访问已死对象（实测 release/ASan 均 5/5 必崩——修复前丢回调，修复后变成必崩） | `tests/gc/test_gc_finalize_partner_island.al`（RED） |
| **#326** | **高** | **安全 fail-open（校验失效时放行）**：`--permission --no-eval` 组合静默解除整个能力门（实测单门拒绝/组合放行 rc=0）——与已 closed 的 #302 同危害族 | `tests/cli/test_permission_no_eval_composition.al`（RED） |
| **#327** | 中 | AL_OPTIONS 拒绝自家白名单和错误文案里宣称的 `--max-*`/`--capability-scan`：宿主注入预算参数后，每次调用 exit(1) 自我中断 | `tests/cli/test_al_options_budget_flags.al`（RED） |
| **#328** | 低-中 | `--help` 承诺的无值授权形态 `--allow-fs-read script.al` 会错误消费脚本路径（OPTION_ARG_OPTIONAL 从未实现） | `tests/cli/test_allow_flag_value_optional.al`（RED） |
| **#329** | 中 | #221 代际腰带判序倒置：ASan 构建下 `CandidateGenOf` 先读毒化区再做影子探针——恰好先在腰带保护的对象上触发 fault（同仓 `PruneNewborns` 有明文正序先例） | 静态审查确证，无入库守卫（原因见单内） |
| **#330** | 中 | #319 DA1 应答出锁后新增句柄 use-after-close 复用竞态窗口（"close racing only fails the write" 注释在句柄复用场景不成立） | 静态审查确证（Windows 竞态） |
| **#331** | 中 | Windows worker 仍是 std::thread 1MB 栈：wait-chain 的下限守卫在该平台成为死代码，且同文件两处注释与提交说明互相矛盾 | 静态审查确证 + Windows 实机验收项 |

高危三张均为修复批次自身引入的回归或组合场景（#324←#295 解锁批、#325←#293
延迟队列批、#326←defb1138c capability 批）。开发方守卫的共同盲区是对同一形态族
只测常量、只测单一形态：#324 守卫只用常量下标、#293 SPEC 守卫不引用伙伴对象、
capability 矩阵不叠加标志组合。审计方三枚组合/复用形态探针全部一次命中。

## 3. 已审而无发现的批次内容（抽验记录）

- `9670737e6`（#323）：见 §1。
- `146a16de9`（#221）：非 ASan 形态腰带正确（generation 捕获/递增/复用重播三
  端核对）；仅判序缺陷（#329）。
- `133458a1b`/`2f8b8e070`（#306/#315）：内容哈希构成可复现性审读通过（文件内容
  排序拼接、无路径/时间戳/git 元数据混入、`.gitattributes` 统一 eol）；semantics
  版本随载荷格式同提交翻版，纪律在位。
- `4bbccf123`/`da72f866e`/`aaa054e9a`（#313/#314/#294）：修复本体方向核验通过；
  #294 的类成员注解校验扩展范围（所有带注解成员初始化器进入前端严格匹配）在单内
  记录为契约变化，兼容影响由开发方 3 轮套件证据承接。
- `23db63004`（#268/#292 工具改动）：纯诊断（env 门控、prod 路径零改动）审读通过。
- `fd71e9d7a`/`5c76fc4fb`/`3bcb46519`（#299/#312）：rewind 单点契约四站点复核
  一致；但审计环无条件常开（每次 println 都要拿一把全局 mutex 并做 map 插删）。
  判据是「诊断常备」还是热路径成本，移交开发方定论（观察项 O-1）。
- `21ff19816`+`5c2c95a7b`（#302 定论链）：透传+警告语义自洽。AL_OPTIONS 子进程
  继承与 `os.setEnv("AL_OPTIONS","")` 的剥离行为——宿主强制可被子进程清除——
  提交说明「host can keep the gate on」的措辞超出实现（观察项 O-2，Owner 定
  语义边界后决定立单与否）。
- `f0c3984f0`（#277）：Windows 实机验收后 closed 维持。探针局限（TOCTOU、只覆盖
  share=0 持有者、目录未覆盖、rename 源侧未探测）审读后记为补充观察，随单存档。
- `b451f4cd8`（#317）、`6044cacab`/`c31ba2e2e`/`1783ac7e3`（#319）：机制核验通过；
  `04050ac32`+`1783ac7e3` 把「exit 行可丢」制度化进 fixture（数据侧断言仍在
  上游，未掩盖 #134 的数据问题），记录为判据缺口。
- `ef05461c0`（#305）：consumed 哨兵复用了在用的 `kAudit` 枚举值（建议独立 `kNone`），
  目前无实际危害，记录观察项 O-3。

## 4. 过程与台账审计（本轮发现）

1. **开发方自验收违规（§3.2.3）**：#294/#295/#301/#303/#304/#315/#268/#292/#221
   等以「开发方验收」「同会话内完成」直接标 resolved 并重命名 `_resolved` 档案——
   验收判定权在审计方。本轮 #324/#325 两张恰好构成对开发方自验收结论的反证：
   **#295「resolved」当日窗口内即藏 #324 高危错编；#293「fixed」批引入 #325
   必崩**。台账暂保留其状态，但注记「审计方复核未通过/部分推翻」，相应问题转入
   #324/#325 处置。
2. **台账缺行**：summary.md 主表缺 #300–#323 全部 24 行（仅批次节有文），本轮
   补齐；另 #307 为**无文件空号**（11-20「新立 #300–#310 十单」跳 307，无迁移
   记录），注记为编号空洞。
3. **tofix 档案缺失**：#306（状态 tofix）无 `tofix_issue_306.md`；#301/#303/#304
   resolved 而无 tofix 档案。按 11-20 协议注记「开发方以 summary 承载、审计方验收时
   补建」的惯例应补建，本轮补建骨架并标注证据来源。
4. **提交纪律违规（历史，批次内两处构建断裂）**：`80cd08f08` 合入不可编译 C++
   （`const char[2] + const char*`，13 分钟后被 `5c76fc4fb` 顺带修复且提交说明
   未记）；`5c76fc4fb` 的 INTR-TRACE `%llu`×uint64_t 使 Linux/gcc 构建中断一天
   （→#321 当日修）。均为「未验证即提交」实证，纳入批次质量结论。
5. **卫生**：`lang/cli/capability_scan.cc:146` `(void)bound;` 违反「禁止 (void)
   抑制未用结果」硬规则（9f73036b1 引入，HEAD 仍在），移交开发方一行清理；
   SPEC_en.md 缺 `AL_OPTIONS` 段（zh 已录），属文档镜像缺口。
6. **隐私门控时效**：11-23/24 批多张票据正文混入主机别名（后由 363ca291a 清除），
   而派生身份验证 7f252911f 恰在其后才实现，时序已不可逆；现树核验零残留。

## 5. 验证

- coroutine+eventloop 聚焦：**179/179 × 4 轮零失败**（#323 验收证据）。
- jit+gc+cli 聚焦六轮：主轮/单 worker/强制并行 147 项各 142 过，
  GC stress/cycle/full-forensics 各 73 项 72 过——**失败集合与 5 枚新 RED 守卫
  精确一致**（#325 守卫 6 轮全红、其余 3 轮全红，跨轮恒定，零意外失败、
  零不一致告警）。

## 6. 远端复验（Linux，bundle 传输）

- `git pull --rebase` 至 `8ddd1eaee` 后**全量构建无法完成**：宿主
  `/usr/include/openssl` 不存在（libssl-dev 已从系统消失，与 #320 定论的宿主
  环境漂移记录同源），cmake configure 于 http 模块断裂。**该 build 目录在本次
  尝试之前即无 makefile**（11-24 后 configure 态已失），`output/bin/al`
  （11-24 构建）不受损。
- 后果（如实记录）：
  1. **#324 的 x86 验证项（含连带问题三的 listData-guard 栈修复判定）与 #325 的
     跨架构验证项今日在该主机不可复现**，待宿主修复（运维安装 libssl-dev 或
     提供等效头/库）后补跑；两张单据内已注记。
  2. **过程发现 O-4**：开发方 11-25 台账两处跨平台证据在权威检出上不可复现：
     #221 记「Linux x86_64 ASan 8/8（第二平台首会话，http 裁剪工作树）」——
     裁剪工作树非权威检出；#295 记「jit 67/67 ×3 双架构（arm64/x86_64）」——
     双架构构建形态未注明载体（本机 arm64 经 `--jit-dump` 复核确证走 arm64
     后端，x86_64 验证项在 Linux 主机今日无法复跑）。跨平台证据应记录工作树形态
     与构建命令，满足独立复现纪律；待宿主修复后由开发方/下轮审计方补验。
- 可跑项：#323 守卫 Linux SKIP 分支实测 `rc=0`（既有二进制 + 已入库守卫）。
- **Windows 验证项本轮未排入**：#330/#331 与 #324 连带问题三的实机判定随开发方
  Windows 实机批次执行；#326/#327/#328 三枚 CLI 守卫的 Windows 平台侧（GetOptionsWin
  形态）同批补验。
- 传输与恢复均按规程：bundle 仅取入三份守卫文件，验证后恢复远端干净
  （`git status` 空）。

## 7. 开放单状态核验（本轮抽查）

- #305：resolved 维持（`test_gc_module_mode_matrix` 在 §5 jit+gc 轮全绿）。
- #308/#309：状态行「open/回 tofix」措辞分叉已对齐 open（Windows 平台验收由开发方
  实机批次承接）。
- #320：closed（宿主环境漂移）维持；守卫哨兵在位。
- #141/#134/#137/#279/#221→#329/#167/#115 等历史开放问题，本轮没有重开的新证据。

## 8. 结论与排序建议（给开发方）

按危害排序：**#325（必崩、GC 通用形态）→ #326（安全 fail-open）→ #324（JIT
错编、默认开启）→ #327（宿主自我中断）→ #329（腰带自身触发 fault）→ #331/#330
（Windows 相关问题）→ #328（DX）**。卫生项（`(void)bound`、SPEC_en 镜像、fixture
收集、O-1/O-2/O-3）随手清理单即可。
