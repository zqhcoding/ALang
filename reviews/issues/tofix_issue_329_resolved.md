# tofix_issue_329: deferred-destroy 代际读先于 ASan 影子探针

- **状态**: resolved（2026-12-07 审计方验收：代码序复核：gc_destroy.cc 影子探针先于代际读（与 newborn 剪枝同序）；gc 类全绿）
- **根因**: `lang/c/vm/gc_destroy.cc` 的 EndSweep deferred-destroy drain 先执行
  `CandidateGenOf(h)`（明文读 header offset 10..11），再执行 ASan 影子探针。free
  会毒化 `[8..size)`，因此一个「已释放未复用」的驻留条目恰好先在代际读上触发
  use-after-poison；裸机发布版读位合法，所以 #221 的 8/8 双平台采样掩盖了该判序缺陷。
- **修复**: 把 ASan 影子探针移到代际读之前，与 `PruneNewborns` 的
  “Freed-slot guard BEFORE the identity read” 顺序一致。`stale` 计数与 release
  语义不变。
- **验证**:
  - ASan（独立 ASan 工作树，增量构建）：`AL_GC_MODE=full` 直跑
    `test_gc_finalize_partner_island.al`、`test_gc_forensics_full.al`、
    `test_gc_cycle_micro_shapes.al`、`test_gc_coro_cancel_frame_churn.al`、
    `test_gc_bigstring_container_churn.al` 全部 rc=0，零 AddressSanitizer 报告。
  - release `bash tests/run.sh --fresh --only gc`：六轮 73/73 全绿（与 #325
    同一轮验证）。
- **验收门槛**: ASan FULL 模式 stress 采样零 use-after-poison；非 ASan 构建的
  stale 跳过语义不变。
