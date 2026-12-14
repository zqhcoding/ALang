# Issue #235: [gc/mem_suite] fs_finalize 用例成本爆炸（macOS 39+ CPU 分钟不终止 vs 基线秒级；Windows 主机 6× 放大）

- **分类**: 测试基建（mem_suite 判定形态 × GC 成本交互）/ 跨平台
- **风险**: **中高**（套件 mem_suite 段被单用例阻塞——全量验证从 ~2 分钟 mem_suite 变为 40 分钟+不终止，验证时效性失效；不涉及内存正确性问题）
- **日期**: 2026-10-30（审计方本机复验发现）
- **状态**: resolved（2026-10-30 开发方复核：原观察不可复现，判宿主态污染/stale 构建；耐久修复 = 用例级预算落地——monitor `--budget`，runner 接线；见文末当日节）
- **关联**: `48db1f6c`（泄漏判定改产线循环收集器形态——本批）/ `3eb556fd`（round-end live envelope 判定）/ `67cc4b4d`（cycle round 补 drain）/ `f05b3fec`（trapped 页释放）/ #176（fs_finalize 语料本体）/ #220（判据域）

## 观测行为（实测，macOS arm64，HEAD `d6c5d56c`，Release）

```
[fs_finalize] running ...   # 39+ CPU 分钟 100% 单核未终止（审计方外科终止）
# 昨日基线（bece1a11 + 06122eb8 同机）：mem_suite 全套 ~119s 含 fs_finalize 秒级
# Windows 主机 run 3（同批）：mem_suite 716s（全套 6× 放大，但能完成）
# Ubuntu 主机 gate4：mem_suite 75s 完成（Linux 正常）
```

用例预算：`mem_fs_finalize.al` 双层 while（100000×100000 上界）——上界内但
macOS 实测执行成本爆炸；平台分叉（mac 爆炸 / Windows 主机 6× / Ubuntu 主机 正常）指向
**finalize churn × 循环收集器/新 drain 路径的成本放大**，非死循环。

## 根因方向

1. `48db1f6c` 将用例改跑产线循环收集器（原 FULL 硬编码移除）——fs 句柄
   finalize churn 触发每轮全堆 drain（`67cc4b4d` 双路 DrainDeferredFrees）
   的成本随 churn 频度放大；
2. 或 trapped 页 mprotect 往返（`f05b3fec`）在 fs churn 形态下的系统调用
   成本（macOS mach trap 系）。

## 修复方向

- 用例预算降档（迭代数按平台/形态缩放）或 case 级超时（runner 加预算）；
- 定位 f05b3fec/67cc4b4d 在该形态的热点（perf record）后缩小 drain 的触发范围。

## 复现命令

```
bash tests/gc/mem_suite/run.sh    # macOS HEAD d6c5d56c：fs_finalize 段 >39 分钟
```

## 2026-10-30 开发方复核：原观察不可复现，预算防护落地（resolved）

**不可复现证据（同机同源，d6c5d56c..HEAD 对 lang/、modules/、CMakeLists、build.sh 零
diff，monitor 成本修复 `4287e071` 先于 d6c5d56c 入树）**：

- cycle 直跑（AL_GC_THRESHOLD=5000 AL_GC_STATS=1）100k 全量：**3.3s**，29 轮；
- run.sh 精确复刻（monitor --interval 0.002 + AL_CO_MAXPROCS=1 AL_CO_MN=1）：
  **4.1s PASS**（sawtooth peaks stable）；
- AL_MEM_SUITE_FULL=1（FULL A/B 门形态）：**3.0s**，轮末 live=33 平坦（文件对象
  RC0 即刻死亡，无 grace 期驻留）。

原观察判为**宿主机器状态污染**（同机并行重套件运行）或该检出树 **stale 混合构建二进制**
（高频增量构建下的中断混合产物）；代码面无法解释（源码逐路径等价）。

**耐久修复（票据方向 1：case 级超时）**——用例预算落于 monitor（run.sh/run.ps1 共享
的单一判定源）：

- `mem_monitor.al` 新增 `--budget SEC`：到点 `p.kill()` 子进程、判定 **FAIL_BUDGET**
  （消息含 elapsed/GC 轮数/峰值 RSS/stderr 尾部首个报告行），JSON 记
  `budget_exceeded`/`budget_sec`；`--recompute` 读留存 flag 保持判定，被杀运行的部分
  采样不再进泄漏启发式；
- `run.sh`：release 240s / ASan 600s（ASan 按 4287e071 实测 fs_finalize 1:43 留 6×
  余量），`AL_MEM_SUITE_BUDGET` 覆写；`run.ps1` 同步 `--budget` 接线。

**验证**：预算击穿形态（--budget 1 → FAIL_BUDGET、子进程 rc=-1、消息内诊断信息齐全）、
正常 600s 预算 PASS、release 全套 **28/29**（fs_finalize 秒级 PASS；deep_return_forest
FAIL_LEAK 经 stash A/B 坐实为基线即红的 #220 族增长问题（macOS release 首次记录），与本
修复无关，另行跟踪）。

## 2026-10-30 二次发现：预算捕获真实热点 = trap 页验证 O(quarantine)/事件，已修

**预算上线后首轮 ASan 全套即捕获真实病理**：fs_finalize 击穿 600s 预算
（2926 轮 collect、峰值 278MB，FAIL_BUDGET 消息内诊断信息齐全——预算机制按设计工作）。
`sample` 采样定位：**98% CPU 在 `SlabTrap` 的 `TrapNoteFree → TrapVerifyAndProtect`**
——ASan 默认开启的 trap 页机制在**每次页全空事件**做 O(quarantine)+O(freelist) 的
在场验证+清理：字符串 churn 形态下 carve 页几乎每次 free 都全空（一页 600+ 兄弟槽
挂在 freelist 上、仅 1-2 个 live），26k 次保护事件 × 平均 ~2.5k quarantine 扫描
= 二次方成本。**修复前 grace 泄漏把页钉在半满态掩盖了该成本**（即 4287e071 的
1:43 基线），41acc497 泄漏修复后全量暴露。

**修复（`098fb2c`）**：每页 `freelistCount` 驻留计数替代逐事件走查——保护条件收紧为
`liveCount==0 && freelistCount==0`（每个槽位可证明在 quarantine 中），有 freelist
驻留的页（partial carve / overflow seal）跳过保护、槽位照常服务；越界/提前释放检测
仍由 free 站点 VerifyPtr、canary、mark-verify 三层承担。**副作用收尾**：旧走查曾
掩盖的 coro_abandon 崩溃（页带 seal 槽位仍挂 freelist 即被保护 → Refill canary 读
只读内存 SIGSEGV，3/3 确定）随本修复消除。

**修复后**：fs_finalize ASan 全量 100k = **9.9s**（>600s → 9.9s）；ASan mem_suite
**29/29**（coro_abandon FAIL_CRASH → PASS）；gc 类别 3 轮 45/45×3 全绿。

状态：resolved（预算 + 热点修复双落地）。
