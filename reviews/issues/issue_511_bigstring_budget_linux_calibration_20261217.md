# 511 — [tests 基建/低] bigstring_container_churn 的 240s 预算按 macOS 主机定标，Linux 主机必然超时

- **类别**: 测试基建（mem_suite 预算定标）
- **风险**: 低（Linux 全量套件每轮必挂 gc/mem_suite；用例本身无泄漏）
- **日期**: 2026-12-17
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-17 开发方修复，待审计方验收）

## 实测行为

`tests/gc/mem_suite` 的 `bigstring_container_churn` 在 Linux 主机 240s 预算处被 monitor 击杀并判
FAIL_BUDGET（实测 263-264s，161 个 GC 轮次；`reviews/issues/tofix_issue_458.md` 曾记录基线树同
主机 264s 的同形态）。macOS 实测 84.8s / 182 轮通过。Windows 也在 243s 处超预算，1913160f7 已把
run.ps1 的 Windows 发布预算放宽到 900s（理由：主机跑重搅动用例慢数倍）。

## 根因

预算 240s 来自 a6466af07（#237）引入 `--budget` 时按 macOS 主机（~85s + 余量）定标。该用例的
时间花在 O(n²) 的 json stringify/parse 字符串流水线，大于 8KB 的缓冲绕过 slab 走平台 malloc
（`lang/c/vm/gc_slab.h` 的 malloc 回退路径），glibc 的 mmap/munmap 抖动使 Linux 主机单轮成本显著
高于 macOS 的暖大块缓存；gcc 与 clang 主机差异叠加。没有平台条件分支，纯主机速度差异，工作负载
本身有界（macOS JSON：末态 live 12.5k 对象、mallocLive 75.8MB、斜率 -6.46kB/sample 稳态通过）。

## 修复

`tests/gc/mem_suite/run.sh` 在 Linux 上把发布预算放宽到 480s（实测 263-264s 的两倍余量），macOS
保持 240s；理由注释随代码（与 run.ps1 的 900s 同一原则）。ASan 档与 `AL_MEM_SUITE_BUDGET`
覆盖不变。

## 守卫

Linux 主机全量套件（main 轮含 mem_suite 子套件）修复前每轮挂 bigstring FAIL_BUDGET，修复后该
用例应在预算内完成并按 RSS 斜率判 PASS。

## 复现命令

```
# Linux 主机，修复前
bash tests/gc/mem_suite/run.sh 2>&1 | tail -20
# bigstring_container_churn ... ✗ FAIL_BUDGET (Workload killed at the 240s case budget ...)
```
