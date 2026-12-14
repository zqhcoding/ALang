# 审计方报告: 2026-11-11

范围：2026-11-08 开发方修复批（#272/#273/#274/#275/#277）验收 + 台账待收尾单复核
（#187/#190/#191/#221/#240）+ 11-08 后实现提交审计（#262/#280/AL_MODULE_PATH/
lsp watcher/Windows 桩/re.subn/#278 验收记录核验）+ mem_suite 验证复跑。
裁定沿用 2026-11-07 先例：平台受限单代码审阅验收、聚焦套件制；flaky（间歇性失败）的
UAF（use-after-free，释放后访问）问题不以单会话统计转 resolved。

## 1. 验收结论（resolved ×7）

| 单 | 修复提交 | 验收证据 | 裁定 |
|---|---|---|---|
| #272 弱容器算子接口缺失 | `57f32af7` | 守卫 rc=0；Upgrade→MakeObject→GcUnref 所有权链与既有弱 dict 路径逐字一致（含 interned 对冲核实）；release benchmark 下标热路径零可测成本 | resolved |
| #273 wg 故障×计数 | `bcb6c90f` | SPEC 行为固定测试 + 既有行为固定测试 rc=0；§14.10 交叉引用齐备；否决论证一致 | resolved |
| #274 lsp 助手计长 | `671645e5` | CJK 守卫经 req/notify 通道 rc=0；lsp 聚焦 20/20 | resolved |
| #275 空 RHS 静默 | `21f1ddc1` | 守卫 rc=1 + caret 正确；四保留诊断形态实测不回退；续行合法保持；恢复去重不丢弃新诊断 | resolved |
| #277 fs 共享冲突 | `0d5a46cd` | POSIX 侧 rc=0 + fs 聚焦 33/33；Windows 侧代码审阅通过；win-host 断言补录遗留 | resolved（平台受限裁定） |
| #190 boot Intern UAP | `aa1687f0` | 本机 ASan 全矩阵：MEM_DEBUG=0 import boot 8/8、=1 2/2、缓存守卫 --double PASS、module 类目 36/36×3 | resolved（补验收档案） |
| #240 watchdog 诊断功能 | （批次消除） | 守卫 3/3 ×2 会话 + 开发方 rc=134 quorum dump 证据确认，诊断契约恢复 | resolved |

## 2. 维持 open / tofix（佐证追加）

- **#221**（FULL 门 EndSweep deferred-destroy UAF）：审计方 ASan 独立采样 10/10 +
  SLAB_VERIFY 1 轮零缺口；与开发方 28 轮合计 0/38（P≈0.9%）。按 #134 先例维持
  open，连续两个平台会话零复现后定论。
- **#187**（IntrSeq UAP）：树内写者侧的覆盖由 gc 类目全绿承载；TSan 全量插桩与下游
  ut_model_tree 翻转协议待下游/平台会话，维持 tofix。
- **#191**：行内 2026-10-27 终验通过、档案 2026-10-28 已更名。本次把状态头与单据
  状态行对齐为 resolved（纯台账卫生）。

## 3. 新立 #281（中，open，既有问题）

**exception_churn 抛出值跨模式未回收驻留 + 判据短 span 盲区**。审计期 mem_suite 复跑
暴露：rc/full 双模式下 `mem_exception_churn.al` 末态 live 对象 ~96 万
（rc 362MB / full 448MB / ASan 慢跑 11.1GB FAIL_BUDGET）。FULL 裁定对判定为
Ambiguous 的岛（成环结构）标注「下轮重裁」，77 轮零收敛（`[SWEEPKEEP] holder island rooted outside the mark roots`
大量出现，与 #268 的持有者特征同族）。release 下
workload 1.28s 跑完，判据对 span<2s 的短进程跳过 leak 判定，因此始终 PASS
（11-08"独立复跑 29/29 PASS"实为盲区 PASS）。

A/B（对照试验）结论：HEAD `29e9586e` 与 11-08 验证树 `b85af814` 的 round_live/RSS/span
逐点一致（±0.8%），因此**非近期批次引入**，引入边界 ≤ 11-08 验证树；精确 bisect
（二分定位）移交开发方。修复方向三条（持有链定位与 #268 汇合 / FULL 裁定对不可达持有者岛
允许判死 / 判据增加末态 live 上限）已入单。

## 4. 11-08 后实现提交审计（配套核验全过）

| 提交 | 内容 | 配套 |
|---|---|---|
| `75624432` | PushFrame 帧数组重分配后调用方栈重推导（#262 收尾） | 守卫 test_deep_recursion_module_call_rebind rc=0 |
| `b1a31f71` | pty:write 双模式（#280） | 单据 fixed + SPEC §12.3.11 同步 + 行为固定测试 rc=0 |
| `4cf03d19` | AL_MODULE_PATH 多路径拆分 | 守卫 ×2 + fixture 树 rc=0，SPEC 镜像在套件内 |
| `2e91e936`/`61353a9c` | lsp watcher（dirent/变量承接） | lsp 聚焦 20/20 |
| `d9172732` | Windows InstallAllocFailureHandler 桩 | 只影响构建，无行为变化 |
| `c89f01e9`+`5ea16aef` | #278 三元融合修复 + 验收 | 验收记录完备（守卫抽验全过） |
| `1a1244c8` | #268 abandoned 计数观测项 | 仅 [GCROUND] 采样读取，无新写点，性能安全 |
| `29e9586e` | re RegexObject.subn | 专属守卫 + SPEC 镜像测试，re 聚焦 17 项绿 |

## 5. 验证汇总

- 聚焦回归：gc,class,parser,lexer,error,lsp,fs,coroutine,exception,functions,
  module,json,os,jit,operators,pty,re + SPEC，双轮（缓存创建/加载）
  754/754 ×2 + GC 轮 57/57 全绿，零跨轮不一致。本轮在 ASan 二进制下执行，
  内存安全维度加严；
- benchmark（release 实测重跑）：正确性全匹配 C；对照 baselines.md 全部持平或
  更优（dict_get_set 378<449、list_index 56<60、str_subscript 16<18、binop_int
  8<10、cmp_jump 24<25、char_at 191<204、gc_pause 120<140、class_instantiate
  618<1022）；
- mem_suite：18/19（exception_churn FAIL_BUDGET，即 #281 所反映的问题，已立单；其余
  全 PASS）；
- #191 三守卫（rc_child_unref_churn / park_swap_invariant / mn_chaos）复跑全绿。

## 6. 观察项（不阻塞）

- **O-1**：`tofix_issue_272` 桥 put 分支 `(void)HandleWeakContainerMethod(...)`
  压返回值，与 AGENTS.md「不用 (void) 压未用结果」约定不符（返回值在语义上确无消费方）。
  同函数 pop 顺序注释标签与实际弹出次序不符，行为正确。
  建议后续给桥加 void 变体并修正注释。
- **O-2**：`t_lastFsWin32Error` thread_local 身份跨调用保留（#277）。
  `_get_doserrno` 单次失败可致陈旧身份误判；建议平台调用入口复位为 0。
- **O-3（判据/基建）**：`build.sh -i` 不翻转 CMakeCache 的 ENABLE_ASAN，因此从
  ASan 恢复 release 必须全量 `bash build.sh`。本轮 `-i` 恢复误判曾让聚焦回归
  与 benchmark 跑在 ASan 二进制上（聚焦全绿反而更强；benchmark 已在验证过的
  release 二进制上重跑，结论不变）。建议 `-i` 检测 flag 与缓存不一致并告警。
- **O-4**：#275 守卫文件头注释仍描述修复前行为（"today the class body accepts
  it silently"）。守卫内容按协议不改，注释陈旧留待该测试下次授权修订时同步。

## 7. 台账动作清单

- rename：`tofix_issue_272/273/274/275/277.md` → `_resolved`（git mv）；
- 补建：`tofix_issue_190_resolved.md`；
- 状态行：issue_272/273/274/275/277/190/191/240 → resolved；issue_221 佐证追加
  维持 open；
- 表行：summary #191 状态头、#240 转 resolved、#221 佐证追加；
- 新立：`issue_281_exception_churn_thrown_value_retention_20261111.md`；
- 本表与 README.md 进度跟踪行同步。
