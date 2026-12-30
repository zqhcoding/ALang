# tofix_issue_511 — bigstring_container_churn 的 Linux 发布预算放宽到 480s

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-17 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_511_bigstring_budget_linux_calibration_20261217.md`

## 根因

`tests/gc/mem_suite/run.sh` 的 240s 发布预算按 macOS 主机（实测 84.8s）定标。Linux 主机的
json stringify/parse 字符串流水线慢约 3 倍（glibc 大块 mmap/munmap 抖动 + gcc 主机），实测
263-264s，纯预算超时（FAIL_BUDGET），工作负载本身有界无泄漏。Windows 的 runner 已按同一原则
放宽到 900s（1913160f7）。

## 修复

`run.sh` 在 `uname -s` 为 Linux 时把 `CASE_BUDGET` 放宽到 480s（实测值的两倍余量），macOS 保持
240s；理由注释随代码。ASan 档（600s/1800s）与 `AL_MEM_SUITE_BUDGET` 覆盖不变。

## 验证记录

- Linux 主机 mem_suite 子套件（bigstring 用例按 RSS 斜率判 PASS）的验收待审计方执行（修复代码
  已随工作树同步到该主机）。
- macOS 预算不变，本机无需复验。

## 审计方验收记录（2026-12-30）

`tests/gc/mem_suite/run.sh` 的预算解析在 macOS 上解析正确（本地运行 30/30），Linux 与 Windows 的宽预算分支读码对称。
