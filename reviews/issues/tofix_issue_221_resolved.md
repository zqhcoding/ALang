# tofix_issue_221 — FULL 模式 sweep 末尾 deferred-destroy 的 gen 失配防护（#221）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-27 补建修复单；开发方加固于 2026-11-25 完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_221_full_mode_endsweep_deferred_destroy_uaf_20261029.md`

说明：2026-11-25 的加固结论只写入了发现单的状态行与定论节，修复单文件与 summary 状态列
没有同步，且状态被开发方自标为 resolved。本单按状态流转协议补齐：开发方修复完成为 tofix，
resolved 由审计方验收后标记。

## 根因回顾

FULL 模式 EndSweep 的 deferred-destroy drain 逐条释放 DeferFree 记录的候选槽位；槽位在登记
与 drain 之间可能已被其他路径释放或复用，drain 仍按旧记录触碰已释放内存（ASan
use-after-poison，约 15% 的采样轮）。发现单 2026-10-30 节记录了双簿审计的中间结论。

## 修复内容

- DeferFree 记录条目槽位的 generation（`CandidateGenOf`，FreeObject 每释放一次递增）在
  EndSweep drain 时逐条比对，失配即跳过：该槽已被其他路径释放或复用，内存不可再触碰。
  开销 O(1)，不依赖 MemDebug 开启，与候选缓冲的 generation ABA 防护同款。
- `[DRAINDBG]` 增加 stale 桶，观测该层防护的命中。

## 验证

- 2026-11-25：macOS ASan `AL_GC_CYCLE=0 AL_GC_THRESHOLD=1` 采样 8/8 零崩溃；Linux x86_64
  ASan 同协议 8/8 零崩溃；连同此前开发方与审计方累计 0/62（原崩溃率约 15% 时
  P≈1e-5）。

## 审计方验收记录（2026-12-30）

`tests/gc/test_gc_container_clear.al` 在 ASan 构建下 rc、cycle、full 三种模式通过，无 use-after-poison 报告；发现单的复现开关已按修复单更新。
