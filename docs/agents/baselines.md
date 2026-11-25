# Agent Reference: Baselines

Per-machine benchmark results and the rolling test baseline, split out of
AGENTS.md so only entry-level operating rules stay in the per-session agent
context. When performance-relevant code changes, follow the workflow in
AGENTS.md ("Performance work"): re-measure with `bash benchmark/run.sh
--al-only --c-only` and refresh the tables below in the same commit as the
code.

### Benchmark Script Options (`benchmark/run.sh`)

The benchmark script supports **combinable flags** that independently control which languages to run:

| Command | Languages Run | C Reference | Verification | Report Format |
|---|---|---|---|---|
| `bash benchmark/run.sh` | All (C, C++, Java, Go, Python, TS+Bun, ALang) | ✓ | All-vs-C | Full comparison table |
| `bash benchmark/run.sh --al-only --c-only` | ALang + C | ✓ | ALang-vs-C | C(ms), AL(ms), AL/C ratio |
| `bash benchmark/run.sh --al-only` | ALang only | ✗ | Skipped | AL(ms) only |
| `bash benchmark/run.sh --c-only` | C only | — | Skipped | C(ms) only |

- **`--al-only`**: Run only ALang benchmarks. Does NOT control C. No C reference, no verification, no ratio.
- **`--c-only`**: Run only C benchmarks. Does NOT control ALang.
- **Combination (`--al-only --c-only`)**: Run both ALang and C. Includes C reference time, correctness verification (ALang output vs C output), and AL/C ratio in the report. **This is the recommended mode for perf-driven optimization work** — fast (no Java/Go/Python/Bun), but provides C time and ratio for comparison.
- **No flags**: Full run with all languages. Slowest but most comprehensive.

## Performance Baseline

### Machine 1: AMD Ryzen 7 9800X3D (ubuntu)

**Environment:** AMD Ryzen 7 9800X3D (8C/16T, 5.27GHz), 46Gi RAM, Ubuntu 24.04, Kernel 7.0.0-28-generic
**Date:** 2026-07-21 | **Binary:** output/bin/al

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 5 | 79 | 15.80x |
| arithmetic/loop | 4 | 18 | 4.50x |
| builtin/conv_int_str | 95 | 343 | 3.61x |
| builtin/len_attr | 4 | 319 | 79.75x |
| builtin/range_iter | 4 | 70 | 17.50x |
| builtin/type_call | 4 | 400 | 100.00x |
| datastruct/dict_get_set | 326 | 4487 | 13.76x |
| datastruct/list_append_pop | 12 | 3328 | 277.33x |
| datastruct/list_index | 4 | 169 | 42.25x |
| datastruct/set_member | 31 | 2355 | 75.96x |
| exception/throw_propagate | 4 | 721 | 180.25x |
| exception/try_catch_hot | 5 | 439 | 87.80x |
| format/fstr_interpolate | 21 | 304 | 14.47x |
| func/closure_capture | 4 | 616 | 154.00x |
| func/default_args | 4 | 280 | 70.00x |
| func/kw_args | 4 | 336 | 84.00x |
| func/recursive_local | 13 | 1979 | 152.23x |
| gc/gc_pause | 4 | 278 | 69.50x |
| gc/gc_throughput | 4 | 628 | 157.00x |
| loop/for_array_sum | 7 | 387 | 55.28x |
| loop/for_range_n | 4 | 7 | 1.75x |
| loop/while_simple | 5 | 25 | 5.00x |
| micro/binop_float | 7 | 315 | 45.00x |
| micro/binop_int | 8 | 496 | 62.00x |
| micro/cmp_jump | 7 | 255 | 36.42x |
| micro/len_call | 4 | 203 | 50.75x |
| micro/local_load_store | 5 | 23 | 4.60x |
| micro/str_subscript | 9 | 246 | 27.33x |
| micro/str_truth | 4 | 86 | 21.50x |
| module/import_cache_hit | 4 | 782 | 195.50x |
| oop/class_instantiate | 4 | 488 | 122.00x |
| oop/inherit_call | 4 | 13 | 3.25x |
| oop/method_dispatch | 4 | 59 | 14.75x |
| oop/mro_call | 4 | 13 | 3.25x |
| recursion/deep | 6 | 272 | 45.33x |
| recursion/fibonacci | 8 | 15 | 1.87x |
| recursion/mutual | 5 | 95 | 19.00x |
| slice/multi_assign | 5 | 923 | 184.60x |
| slice/slice_copy | 4 | 641 | 160.25x |
| slice/slice_step | 22 | 462 | 21.00x |
| string/char_at | 33 | 4260 | 129.09x |
| string/concat | 4 | 9 | 2.25x |
| string/find | 5 | 11 | 2.20x |
| string/repeat | 5 | 7 | 1.40x |
| string/replace | 5 | 9 | 1.80x |
| string/reverse | 5 | 7 | 1.40x |
| string/slice | 4 | 7 | 1.75x |
| string/split | 5 | 9 | 1.80x |
| string/starts_ends | 4 | 748 | 187.00x |
| string/trim_count | 51 | 1034 | 20.27x |
| string/upper | 4 | 10 | 2.50x |
| type_annot/annot_check | 4 | 300 | 75.00x |
| type_annot/parametric_type | 4 | 1724 | 431.00x |


### Machine 2: Intel Core i7-8565U (deepin)

**Environment:** Intel Core i7-8565U (4C/8T, 1.80GHz, max 4.60GHz), 15Gi RAM, Linux, Kernel 6.6.84-amd64-desktop-hwe
**Context:** refreshed after the TryRunRecursiveAddSub wrap/termination hardening (dedup of the accidentally doubled recursion computation — see Test Baseline). Single run (`--al-only --c-only`): recursion/fibonacci 14 -> 8 ms (AL/C 1.60x, now better than the pre-regression 11 ms baseline); all other rows within single-run noise (string/char_at read high in this run at 4260 vs 3352 in the prior sweep — direct re-runs give ~3.5 s, transient load). Small-value rows (C <= 7 ms) remain timer-noise dominated.
**Date:** 2026-09-07 | **Binary:** output/bin/al

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 3 | 62 | 20.66x |
| arithmetic/loop | 3 | 9 | 3.00x |
| builtin/conv_int_str | 69 | 324 | 4.69x |
| builtin/len_attr | 3 | 259 | 86.33x |
| builtin/range_iter | 3 | 86 | 28.66x |
| builtin/type_call | 3 | 459 | 153.00x |
| datastruct/dict_get_set | 324 | 4000 | 12.34x |
| datastruct/list_append_pop | 9 | 3285 | 365.00x |
| datastruct/list_index | 3 | 163 | 54.33x |
| datastruct/set_member | 23 | 1912 | 83.13x |
| exception/throw_propagate | 2 | 592 | 296.00x |
| exception/try_catch_hot | 3 | 402 | 134.00x |
| format/fstr_interpolate | 15 | 281 | 18.73x |
| func/closure_capture | 2 | 651 | 325.50x |
| func/default_args | 2 | 275 | 137.50x |
| func/kw_args | 3 | 320 | 106.66x |
| func/recursive_local | 10 | 1854 | 185.40x |
| gc/gc_pause | 3 | 233 | 77.66x |
| gc/gc_throughput | 3 | 636 | 212.00x |
| loop/for_array_sum | 3 | 295 | 98.33x |
| loop/for_range_n | 2 | 4 | 2.00x |
| loop/while_simple | 2 | 14 | 7.00x |
| micro/binop_float | 4 | 12 | 3.00x |
| micro/binop_int | 5 | 356 | 71.20x |
| micro/cmp_jump | 3 | 212 | 70.66x |
| micro/len_call | 2 | 195 | 97.50x |
| micro/local_load_store | 3 | 14 | 4.66x |
| micro/str_subscript | 4 | 173 | 43.25x |
| micro/str_truth | 2 | 86 | 43.00x |
| module/import_cache_hit | 2 | 692 | 346.00x |
| oop/class_instantiate | 3 | 1477 | 492.33x |
| oop/inherit_call | 3 | 11 | 3.66x |
| oop/method_dispatch | 3 | 57 | 19.00x |
| oop/mro_call | 3 | 11 | 3.66x |
| recursion/deep | 4 | 209 | 52.25x |
| recursion/fibonacci | 5 | 8 | 1.60x |
| recursion/mutual | 2 | 83 | 41.50x |
| slice/multi_assign | 2 | 795 | 397.50x |
| slice/slice_copy | 3 | 526 | 175.33x |
| slice/slice_step | 19 | 546 | 28.73x |
| string/char_at | 26 | 4260 | 163.84x |
| string/concat | 2 | 5 | 2.50x |
| string/find | 3 | 5 | 1.66x |
| string/repeat | 2 | 4 | 2.00x |
| string/replace | 3 | 5 | 1.66x |
| string/reverse | 3 | 4 | 1.33x |
| string/slice | 3 | 4 | 1.33x |
| string/split | 3 | 5 | 1.66x |
| string/starts_ends | 2 | 668 | 334.00x |
| string/trim_count | 47 | 889 | 18.91x |
| string/upper | 2 | 5 | 2.50x |
| type_annot/annot_check | 3 | 265 | 88.33x |
| type_annot/parametric_type | 2 | 1690 | 845.00x |


### Machine 3: Apple M4 (macOS)

**Environment:** Apple M4, 24Gi RAM, macOS 26.6.2, clang (Command Line Tools)
**Date:** 2026-09-16 | **Binary:** output/bin/al
**Context:** recorded after the coroutine hybrid time-slice series (nested
native-callback deadline marker + 0-inst yield, `kCoroSliceTimeBudgetMs`;
JIT back-edge tick compiled but gated behind AL_JIT_TICK=1, default off —
emitted code identical to the pre-series compiler). Same-tree A/B against
the pre-series stash build: func/recursive_local 502 -> 501 ms,
micro/binop_int 103 -> 103, micro/cmp_jump 63 -> 64, loop/for_array_sum
70 -> 71, oop/class_instantiate 341 -> 342, string/char_at 969 -> 982 — all
within single-run noise, no regression from the dispatch-loop changes.

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 3 | 16 | 5.33x |
| arithmetic/loop | 3 | 6 | 2.00x |
| builtin/conv_int_str | 33 | 70 | 2.12x |
| builtin/len_attr | 3 | 57 | 19.00x |
| builtin/range_iter | 3 | 19 | 6.33x |
| builtin/type_call | 3 | 96 | 32.00x |
| datastruct/dict_get_set | 102 | 905 | 8.87x |
| datastruct/list_append_pop | 5 | 697 | 139.40x |
| datastruct/list_index | 3 | 37 | 12.33x |
| datastruct/set_member | 4 | 379 | 94.75x |
| exception/throw_propagate | 3 | 554 | 184.66x |
| exception/try_catch_hot | 3 | 147 | 49.00x |
| format/fstr_interpolate | 10 | 67 | 6.70x |
| func/closure_capture | 3 | 169 | 56.33x |
| func/default_args | 3 | 78 | 26.00x |
| func/kw_args | 3 | 86 | 28.66x |
| func/recursive_local | 6 | 501 | 83.50x |
| gc/gc_pause | 3 | 54 | 18.00x |
| gc/gc_throughput | 3 | 134 | 44.66x |
| loop/for_array_sum | 3 | 71 | 23.66x |
| loop/for_range_n | 3 | 4 | 1.33x |
| loop/while_simple | 3 | 8 | 2.66x |
| micro/binop_float | 4 | 7 | 1.75x |
| micro/binop_int | 3 | 103 | 34.33x |
| micro/cmp_jump | 3 | 64 | 21.33x |
| micro/len_call | 3 | 56 | 18.66x |
| micro/local_load_store | 4 | 7 | 1.75x |
| micro/str_subscript | 4 | 62 | 15.50x |
| micro/str_truth | 3 | 34 | 11.33x |
| module/import_cache_hit | 3 | 196 | 65.33x |
| oop/class_instantiate | 3 | 342 | 114.00x |
| oop/inherit_call | 3 | 7 | 2.33x |
| oop/method_dispatch | 3 | 20 | 6.66x |
| oop/mro_call | 3 | 7 | 2.33x |
| recursion/deep | 4 | 68 | 17.00x |
| recursion/fibonacci | 5 | 6 | 1.20x |
| recursion/mutual | 3 | 22 | 7.33x |
| slice/multi_assign | 4 | 213 | 53.25x |
| slice/slice_copy | 4 | 133 | 33.25x |
| slice/slice_step | 14 | 146 | 10.42x |
| string/char_at | 3 | 982 | 327.33x |
| string/concat | 3 | 4 | 1.33x |
| string/find | 3 | 4 | 1.33x |
| string/repeat | 3 | 4 | 1.33x |
| string/replace | 3 | 4 | 1.33x |
| string/reverse | 3 | 4 | 1.33x |
| string/slice | 3 | 4 | 1.33x |
| string/split | 3 | 4 | 1.33x |
| string/starts_ends | 3 | 160 | 53.33x |
| string/trim_count | 19 | 220 | 11.57x |
| string/upper | 3 | 5 | 1.66x |
| type_annot/annot_check | 3 | 83 | 27.66x |
| type_annot/parametric_type | 3 | 465 | 155.00x |

### Machine 3: Apple M4 (macOS)

**Environment:** Apple M4, 24Gi RAM, macOS 26.6.2, clang (Command Line Tools)
**Date:** 2026-09-18 | **Binary:** output/bin/al
**Context:** refreshed after restoring the str() int fast path (std::to_string) and
hoisting the fused binop-const diagnostics into a noinline helper so the
always_inline handlers stop inflating the dispatcher. Same-machine A/B vs the
pre-fix-batch baseline (b7c4dbe4, 2026-09-18): builtin/conv_int_str back to
parity (530 -> 80 ms after the fix batch had dropped the int branch); the
2-8% drift on datastruct/dict_get_set, datastruct/list_append_pop,
micro/binop_int, string/char_at collapsed into a +-2.6% band whose sign flips
across rounds (annot_check -2.6% -> +4.2%) - layout noise, no semantic cost.
The 2026-09-15 table (dict_get_set 911, char_at 955, binop_int 99) predates
intermediate master commits and reads low across the board; the b7c4dbe4 A/B
pair is the reference for the operator-audit fix batch.

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 3 | 21 | 7.00x |
| arithmetic/loop | 4 | 8 | 2.00x |
| builtin/conv_int_str | 36 | 81 | 2.25x |
| builtin/len_attr | 3 | 66 | 22.00x |
| builtin/range_iter | 4 | 27 | 6.75x |
| builtin/type_call | 3 | 105 | 35.00x |
| datastruct/dict_get_set | 121 | 1004 | 8.30x |
| datastruct/list_append_pop | 6 | 755 | 125.83x |
| datastruct/list_index | 3 | 42 | 14.00x |
| datastruct/set_member | 4 | 414 | 103.50x |
| exception/throw_propagate | 3 | 450 | 150.00x |
| exception/try_catch_hot | 4 | 149 | 37.25x |
| format/fstr_interpolate | 11 | 93 | 8.45x |
| func/closure_capture | 4 | 183 | 45.75x |
| func/default_args | 4 | 84 | 21.00x |
| func/kw_args | 3 | 95 | 31.66x |
| func/recursive_local | 6 | 506 | 84.33x |
| gc/gc_pause | 3 | 59 | 19.66x |
| gc/gc_throughput | 3 | 141 | 47.00x |
| loop/for_array_sum | 3 | 76 | 25.33x |
| loop/for_range_n | 3 | 4 | 1.33x |
| loop/while_simple | 3 | 8 | 2.66x |
| micro/binop_float | 4 | 7 | 1.75x |
| micro/binop_int | 4 | 110 | 27.50x |
| micro/cmp_jump | 4 | 66 | 16.50x |
| micro/len_call | 3 | 59 | 19.66x |
| micro/local_load_store | 4 | 7 | 1.75x |
| micro/str_subscript | 4 | 57 | 14.25x |
| micro/str_truth | 3 | 31 | 10.33x |
| module/import_cache_hit | 3 | 188 | 62.66x |
| oop/class_instantiate | 3 | 357 | 119.00x |
| oop/inherit_call | 3 | 7 | 2.33x |
| oop/method_dispatch | 3 | 20 | 6.66x |
| oop/mro_call | 3 | 7 | 2.33x |
| recursion/deep | 3 | 66 | 22.00x |
| recursion/fibonacci | 5 | 6 | 1.20x |
| recursion/mutual | 3 | 22 | 7.33x |
| slice/multi_assign | 3 | 202 | 67.33x |
| slice/slice_copy | 3 | 132 | 44.00x |
| slice/slice_step | 16 | 140 | 8.75x |
| string/char_at | 4 | 1040 | 260.00x |
| string/concat | 3 | 4 | 1.33x |
| string/find | 3 | 4 | 1.33x |
| string/repeat | 3 | 4 | 1.33x |
| string/replace | 3 | 4 | 1.33x |
| string/reverse | 3 | 4 | 1.33x |
| string/slice | 3 | 4 | 1.33x |
| string/split | 3 | 4 | 1.33x |
| string/starts_ends | 3 | 155 | 51.66x |
| string/trim_count | 18 | 215 | 11.94x |
| string/upper | 3 | 4 | 1.33x |
| type_annot/annot_check | 3 | 77 | 25.66x |
| type_annot/parametric_type | 3 | 431 | 143.66x |

### Machine 3: Apple M4 (macOS)

**Environment:** Apple M4, 24Gi RAM, macOS 26.6.2, clang (Command Line Tools)
**Date:** 2026-09-18 | **Binary:** output/bin/al
**Context:** recorded after the GC foundation thread-safety change: GcHeader.refcount
became std::atomic<int>, GcRef/GcUnref became atomic ops, SlabAllocator gained a
per-thread freelist cache (mutex only on page carve), and GcNew registration plus
the intern tables became lock-guarded. Atomic ref/unref costs ~15-30% on
refcount-heavy rows (list_append_pop 695->788, dict_get_set 911->1036,
gc_throughput 127->168, fstr_interpolate 67->101); rows dominated by dispatch
arithmetic shifted similarly (+17-21%) since every GcRef/GcUnref pays the atomic.
string/char_at 955->1156 is the same atomic overhead on an already-anchored
subscript path (the big 3799->955 win predates this from the string anchor cache).
This is the accepted cost of the shared-heap M:N foundation; refcounts are
slated for removal (pure mark-sweep) in a later migration step, which recovers it.

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 3 | 21 | 7.00x |
| arithmetic/loop | 3 | 7 | 2.33x |
| builtin/conv_int_str | 37 | 95 | 2.56x |
| builtin/len_attr | 3 | 72 | 24.00x |
| builtin/range_iter | 3 | 28 | 9.33x |
| builtin/type_call | 3 | 108 | 36.00x |
| datastruct/dict_get_set | 115 | 1036 | 9.00x |
| datastruct/list_append_pop | 6 | 788 | 131.33x |
| datastruct/list_index | 3 | 45 | 15.00x |
| datastruct/set_member | 4 | 432 | 108.00x |
| exception/throw_propagate | 3 | 457 | 152.33x |
| exception/try_catch_hot | 4 | 152 | 38.00x |
| format/fstr_interpolate | 12 | 101 | 8.41x |
| func/closure_capture | 3 | 194 | 64.66x |
| func/default_args | 3 | 91 | 30.33x |
| func/kw_args | 3 | 101 | 33.66x |
| func/recursive_local | 6 | 525 | 87.50x |
| gc/gc_pause | 3 | 66 | 22.00x |
| gc/gc_throughput | 3 | 168 | 56.00x |
| loop/for_array_sum | 3 | 81 | 27.00x |
| loop/for_range_n | 3 | 4 | 1.33x |
| loop/while_simple | 3 | 10 | 3.33x |
| micro/binop_float | 4 | 7 | 1.75x |
| micro/binop_int | 4 | 118 | 29.50x |
| micro/cmp_jump | 4 | 71 | 17.75x |
| micro/len_call | 3 | 61 | 20.33x |
| micro/local_load_store | 4 | 7 | 1.75x |
| micro/str_subscript | 4 | 60 | 15.00x |
| micro/str_truth | 3 | 31 | 10.33x |
| module/import_cache_hit | 3 | 193 | 64.33x |
| oop/class_instantiate | 3 | 381 | 127.00x |
| oop/inherit_call | 3 | 7 | 2.33x |
| oop/method_dispatch | 3 | 21 | 7.00x |
| oop/mro_call | 3 | 7 | 2.33x |
| recursion/deep | 3 | 67 | 22.33x |
| recursion/fibonacci | 5 | 6 | 1.20x |
| recursion/mutual | 3 | 23 | 7.66x |
| slice/multi_assign | 4 | 234 | 58.50x |
| slice/slice_copy | 4 | 161 | 40.25x |
| slice/slice_step | 16 | 153 | 9.56x |
| string/char_at | 3 | 1156 | 385.33x |
| string/concat | 3 | 4 | 1.33x |
| string/find | 3 | 4 | 1.33x |
| string/repeat | 3 | 4 | 1.33x |
| string/replace | 3 | 4 | 1.33x |
| string/reverse | 3 | 4 | 1.33x |
| string/slice | 3 | 4 | 1.33x |
| string/split | 3 | 4 | 1.33x |
| string/starts_ends | 3 | 179 | 59.66x |
| string/trim_count | 18 | 258 | 14.33x |
| string/upper | 3 | 4 | 1.33x |
| type_annot/annot_check | 3 | 82 | 27.33x |
| type_annot/parametric_type | 3 | 463 | 154.33x |


### Machine 3: Apple M4 (macOS)

**Environment:** Apple M4, 24Gi RAM, macOS 26.6.2, clang (Command Line Tools)
**Date:** 2026-09-20 | **Binary:** output/bin/al
**Context:** recorded after the M:N parallel runtime landed (executed state in
per-thread VMExec via E(), GC mark as explicit worklist, scheduler + work
stealing). The default AL_MAXPROCS=1 path pays the E() indirection and the
mark-worklist bookkeeping: interpreter-heavy rows regressed ~15-25% vs the
09-18 table (list_append_pop 788->967, dict_get_set 1036->1226,
binop_int 118->150, char_at 1156->1291). This is the accepted cost of the
shared-heap foundation; recovery paths are hoisting the exec reference per
slice and reusing the legacy fast paths per mode. Parallel compute probe
(4x Spin(3M) via waitAll): N=1 33ms, N=2 34ms, N=4 18ms (~2x at 4 procs).

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 3 | 25 | 8.33x |
| arithmetic/loop | 3 | 7 | 2.33x |
| builtin/conv_int_str | 36 | 103 | 2.86x |
| builtin/len_attr | 3 | 87 | 29.00x |
| builtin/range_iter | 3 | 32 | 10.66x |
| builtin/type_call | 3 | 131 | 43.66x |
| datastruct/dict_get_set | 110 | 1226 | 11.14x |
| datastruct/list_append_pop | 6 | 967 | 161.16x |
| datastruct/list_index | 3 | 55 | 18.33x |
| datastruct/set_member | 4 | 515 | 128.75x |
| exception/throw_propagate | 3 | 460 | 153.33x |
| exception/try_catch_hot | 3 | 182 | 60.66x |
| format/fstr_interpolate | 11 | 97 | 8.81x |
| func/closure_capture | 3 | 224 | 74.66x |
| func/default_args | 3 | 106 | 35.33x |
| func/kw_args | 3 | 117 | 39.00x |
| func/recursive_local | 6 | 656 | 109.33x |
| gc/gc_pause | 3 | 69 | 23.00x |
| gc/gc_throughput | 3 | 181 | 60.33x |
| loop/for_array_sum | 3 | 95 | 31.66x |
| loop/for_range_n | 3 | 4 | 1.33x |
| loop/while_simple | 3 | 8 | 2.66x |
| micro/binop_float | 4 | 6 | 1.50x |
| micro/binop_int | 3 | 150 | 50.00x |
| micro/cmp_jump | 3 | 88 | 29.33x |
| micro/len_call | 3 | 74 | 24.66x |
| micro/local_load_store | 3 | 7 | 2.33x |
| micro/str_subscript | 3 | 73 | 24.33x |
| micro/str_truth | 3 | 36 | 12.00x |
| module/import_cache_hit | 3 | 227 | 75.66x |
| oop/class_instantiate | 3 | 448 | 149.33x |
| oop/inherit_call | 3 | 7 | 2.33x |
| oop/method_dispatch | 3 | 20 | 6.66x |
| oop/mro_call | 3 | 7 | 2.33x |
| recursion/deep | 3 | 86 | 28.66x |
| recursion/fibonacci | 5 | 5 | 1.00x |
| recursion/mutual | 3 | 26 | 8.66x |
| slice/multi_assign | 3 | 271 | 90.33x |
| slice/slice_copy | 3 | 182 | 60.66x |
| slice/slice_step | 14 | 174 | 12.42x |
| string/char_at | 3 | 1291 | 430.33x |
| string/concat | 3 | 4 | 1.33x |
| string/find | 3 | 4 | 1.33x |
| string/repeat | 3 | 4 | 1.33x |
| string/replace | 3 | 4 | 1.33x |
| string/reverse | 3 | 4 | 1.33x |
| string/slice | 3 | 4 | 1.33x |
| string/split | 3 | 4 | 1.33x |
| string/starts_ends | 3 | 202 | 67.33x |
| string/trim_count | 18 | 289 | 16.05x |
| string/upper | 3 | 4 | 1.33x |
| type_annot/annot_check | 3 | 98 | 32.66x |
| type_annot/parametric_type | 3 | 541 | 180.33x |

### Machine 3: Apple M4 (macOS)

**Environment:** Apple M4, 24Gi RAM, macOS 26.6.2, clang (Command Line Tools)
**Date:** 2026-10-05 | **Binary:** output/bin/al
**Context:** recorded after replacing the GC nursery-grace bit with explicit
temp roots at every container-pair construction window. The nursery (one
cycle of sweep grace for objects allocated since the last sweep) fixed the
unrooted mid-construction sweep hole but deferred young-garbage frees into
the next sweep: slice_copy 236 -> 277-284 (+20%), multi_assign 280 -> 303
(+9%) versus the parent commit, gc_pause 87 -> 90. The hole is a
construction-shape problem, not an age problem: all 49 unguarded
wrapper/companion GcNew windows (pair builders, method result lists, dict
conversions) now hold a TempRootGuard across the companion allocation,
scanner-verified with zero unprotected windows remaining, and the nursery
bit is removed. Every row below is back at the parent-commit / 2026-09-24
noise band; the correctness guards are covered by the gc churn suite
(pinned single-worker 20/20) and the full functional suite.

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 3 | 23 | 7.66x |
| arithmetic/loop | 3 | 5 | 1.66x |
| builtin/conv_int_str | 34 | 100 | 2.94x |
| builtin/len_attr | 3 | 78 | 26.00x |
| builtin/range_iter | 3 | 29 | 9.66x |
| builtin/type_call | 3 | 119 | 39.66x |
| datastruct/dict_get_set | 119 | 1486 | 12.48x |
| datastruct/list_append_pop | 5 | 1108 | 221.60x |
| datastruct/list_index | 3 | 48 | 16.00x |
| datastruct/set_member | 4 | 568 | 142.00x |
| exception/throw_propagate | 3 | 471 | 157.00x |
| exception/try_catch_hot | 3 | 165 | 55.00x |
| format/fstr_interpolate | 10 | 91 | 9.10x |
| func/closure_capture | 3 | 210 | 70.00x |
| func/default_args | 3 | 96 | 32.00x |
| func/kw_args | 3 | 111 | 37.00x |
| func/recursive_local | 5 | 605 | 121.00x |
| gc/gc_pause | 3 | 87 | 29.00x |
| gc/gc_throughput | 3 | 214 | 71.33x |
| loop/for_array_sum | 3 | 108 | 36.00x |
| loop/for_range_n | 3 | 3 | 1.00x |
| loop/while_simple | 3 | 7 | 2.33x |
| micro/binop_float | 3 | 5 | 1.66x |
| micro/binop_int | 3 | 136 | 45.33x |
| micro/cmp_jump | 3 | 78 | 26.00x |
| micro/len_call | 3 | 70 | 23.33x |
| micro/local_load_store | 3 | 6 | 2.00x |
| micro/str_subscript | 3 | 66 | 22.00x |
| micro/str_truth | 3 | 33 | 11.00x |
| module/import_cache_hit | 3 | 248 | 82.66x |
| oop/class_instantiate | 3 | 472 | 157.33x |
| oop/inherit_call | 3 | 6 | 2.00x |
| oop/method_dispatch | 3 | 20 | 6.66x |
| oop/mro_call | 3 | 6 | 2.00x |
| recursion/deep | 3 | 77 | 25.66x |
| recursion/fibonacci | 4 | 5 | 1.25x |
| recursion/mutual | 3 | 25 | 8.33x |
| slice/multi_assign | 3 | 284 | 94.66x |
| slice/slice_copy | 3 | 236 | 78.66x |
| slice/slice_step | 14 | 165 | 11.78x |
| string/char_at | 3 | 1215 | 405.00x |
| string/concat | 3 | 4 | 1.33x |
| string/find | 3 | 4 | 1.33x |
| string/repeat | 3 | 3 | 1.00x |
| string/replace | 3 | 4 | 1.33x |
| string/reverse | 3 | 4 | 1.33x |
| string/slice | 3 | 4 | 1.33x |
| string/split | 3 | 4 | 1.33x |
| string/starts_ends | 3 | 194 | 64.66x |
| string/trim_count | 17 | 285 | 16.76x |
| string/upper | 3 | 4 | 1.33x |
| type_annot/annot_check | 3 | 92 | 30.66x |
| type_annot/parametric_type | 3 | 613 | 204.33x |

### Machine 3: Apple M4 (macOS)

**Environment:** Apple M4, 24Gi RAM, macOS 26.6.2, clang (Command Line Tools)
**Date:** 2026-09-24 | **Binary:** output/bin/al
**Context:** recorded with the sysmon scheduler model complete: the per-slice
instruction cap is retired (slices end on the 2ms wall-clock budget, explicit
yields, or sysmon targeted preemption; the instruction count survives only as
the AL_CO_SCHED_STRESS race amplifier). A/B against the parent commit shows a
uniform 10-26% improvement on every dispatch-bound row because scripts run as
mainCoro through RunCoroSlice - the retired 100-instruction cap forced a full
coroutine save/restore (frame stack, handlers, inline caches) every 100
instructions; unbounded slices eliminate that (dict_get_set 1615->1329,
list_append_pop 1401->1131, char_at 1632->1299, for_array_sum 132->106,
len_call 90->67). vs the 09-20 table the rows sit within +-15% run noise; the
remaining allocation-heavy overhead traces to the already-committed sysmon
observation substrate (per-instruction dispatchTick, per-slice deadline
arming), accepted as the fair-share foundation cost.

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 3 | 24 | 8.00x |
| arithmetic/loop | 3 | 5 | 1.66x |
| builtin/conv_int_str | 34 | 96 | 2.82x |
| builtin/len_attr | 3 | 74 | 24.66x |
| builtin/range_iter | 3 | 30 | 10.00x |
| builtin/type_call | 3 | 118 | 39.33x |
| datastruct/dict_get_set | 120 | 1329 | 11.07x |
| datastruct/list_append_pop | 5 | 1131 | 226.20x |
| datastruct/list_index | 3 | 51 | 17.00x |
| datastruct/set_member | 4 | 577 | 144.25x |
| exception/throw_propagate | 3 | 445 | 148.33x |
| exception/try_catch_hot | 3 | 166 | 55.33x |
| format/fstr_interpolate | 10 | 85 | 8.50x |
| func/closure_capture | 3 | 211 | 70.33x |
| func/default_args | 3 | 97 | 32.33x |
| func/kw_args | 3 | 111 | 37.00x |
| func/recursive_local | 5 | 612 | 122.40x |
| gc/gc_pause | 3 | 74 | 24.66x |
| gc/gc_throughput | 3 | 205 | 68.33x |
| loop/for_array_sum | 3 | 106 | 35.33x |
| loop/for_range_n | 3 | 4 | 1.33x |
| loop/while_simple | 3 | 7 | 2.33x |
| micro/binop_float | 3 | 5 | 1.66x |
| micro/binop_int | 3 | 134 | 44.66x |
| micro/cmp_jump | 3 | 78 | 26.00x |
| micro/len_call | 3 | 67 | 22.33x |
| micro/local_load_store | 3 | 6 | 2.00x |
| micro/str_subscript | 3 | 67 | 22.33x |
| micro/str_truth | 3 | 32 | 10.66x |
| module/import_cache_hit | 3 | 246 | 82.00x |
| oop/class_instantiate | 3 | 463 | 154.33x |
| oop/inherit_call | 3 | 6 | 2.00x |
| oop/method_dispatch | 3 | 19 | 6.33x |
| oop/mro_call | 3 | 6 | 2.00x |
| recursion/deep | 3 | 80 | 26.66x |
| recursion/fibonacci | 4 | 5 | 1.25x |
| recursion/mutual | 3 | 25 | 8.33x |
| slice/multi_assign | 3 | 268 | 89.33x |
| slice/slice_copy | 3 | 214 | 71.33x |
| slice/slice_step | 14 | 161 | 11.50x |
| string/char_at | 3 | 1299 | 433.00x |
| string/concat | 3 | 4 | 1.33x |
| string/find | 3 | 4 | 1.33x |
| string/repeat | 3 | 4 | 1.33x |
| string/replace | 3 | 4 | 1.33x |
| string/reverse | 3 | 4 | 1.33x |
| string/slice | 3 | 4 | 1.33x |
| string/split | 3 | 4 | 1.33x |
| string/starts_ends | 3 | 197 | 65.66x |
| string/trim_count | 17 | 282 | 16.58x |
| string/upper | 3 | 4 | 1.33x |
| type_annot/annot_check | 3 | 91 | 30.33x |
| type_annot/parametric_type | 3 | 615 | 205.00x |

## Test Baseline

**Date:** 2026-11-25 | **Binary:** output/bin/al (macOS, Release)
**Commit:** aaa054e0 vicinity — transitional full-suite run spanning the
finalizer-pipeline commit (fda88fc9) plus the cache-fingerprint and
tensor-constant sessions; the binary was rebuilt mid-run several times, so
treat this as a checkpoint record, not a clean gate.

| Round | Total | Pass | Fail |
|---|---|---|---|
| 1 Main | 1389 | 1374 | 15 |
| 2 SPEC | 423 | 423 | 0 |
| 3 Single-Worker | 1358 | 1358 | 0 |
| 4 Forced-Parallel | 1357 | 1357 | 0 |
| 5 Stress | 281 | 281 | 0 |
| 6-8 GC rounds | 75 x3 | 75 x3 | 0 |

The 15 main-round failures are all C++ UTs failing with "Build failed (no
lang archive)" — the archive TU referenced the generated fingerprint header
that only the cmake build provides; fixed with a __has_include guard and
verified by archive rebuild + ut/frontend + ut/slot links/runs. Everything
else green in all rounds. The focused gates for the two new commits ran
clean: class 58/58 x3, cache 6/6 x3 (macOS ASan) and 64/64 x3 (Linux gcc
Release). A clean full-suite gate should be recorded here on the next
periodic check.

---

**Date:** 2026-11-14 | **Binary:** output/bin/al (macOS, Apple M4, Release)
**Commit:** 3fbae846d — the pure-RC memory-system series' closing full-suite
gate (B8-B13, the #281/#268 session, C14-C16, D17-D20 all landed).

| Round | Total | Pass | Fail | Time |
|---|---|---|---|---|
| 1 Main | 1326 | 1325 | 1 | 15m55s |
| 2 Single-Worker | 1296 | 1295 | 1 | 9m29s |
| 3 Forced-Parallel | 1295 | 1295 | 0 | 9m09s |
| 4 Stress | 280 | 280 | 0 | 3m29s |
| 5 GC Stress | 73 | 73 | 0 | 2m45s |
| 6 GC Cycle-Collector | 73 | 73 | 0 | 2m33s |
| 7 GC Full-Forensics | 73 | 73 | 0 | 2m22s |

Sub-suites: SPEC green, C++ UTs green, mem_suite 29/29 green (the new
end-live ceiling active), cache/flat-name/bytecode-dump suites green. The
only red is the committed-RED finalizer mismatch mirror
(tests/SPEC/17_memory_governance/2_lifecycle_finalize/ - the user-class
__finalize gap, documented in the test header); it is red by design until
the class-method finalizer lands. The new GC Full-Forensics round is green
across the board. This is the rolling full-suite baseline.

---

**Date:** 2026-11-14 | **Binary:** output/bin/al (macOS, Apple M4, Release)
**Commit:** 11570aba8 (D19 docs) — the pure-RC memory-system series' perf gate
(B8 per-class counters + B9 growth alarm + B10/B11 canary + B12 site tracking
+ B13 rc audit + the #281/#268 fixes + C14-C16 gates all landed).

Benchmark (`--al-only --c-only`, single sweep) vs the 2026-11-13 table: every
row inside the noise band or better — oop/class_instantiate 625 -> 626 ms (the
per-class counter stamp costs nothing measurable), datastruct/dict_get_set
378 -> 383, gc/gc_pause 123 -> 129 (+4.8 percent, inside the single-sweep
load-flake band), gc/gc_throughput 335 -> 341, datastruct/list_append_pop
1357 -> 1366, micro/binop_int 9 -> 9, micro/cmp_jump 26 -> 24. The B8-B13
additions touch GcNew/RegisterObject (one stamp plus one cached-tier load per
allocation; classified objects add one relaxed fetch_add) and leave the
GcRef/GcUnref hot paths untouched — zero new branches on the refcount paths,
no measurable cost on any row.

---

**Date:** 2026-11-13 | **Binary:** output/bin/al (macOS, Apple M4, Release)
**Commit:** 84b11b2c (feat(vm): diagnostic rounds on the gc module) - the
full-suite gate closing the gc module series (per-type counters, explicit
collect round kinds + convergence + lastCollect, seed trial deletion,
root-marked cycle collect, the builtin gc module, the cadence arrival hook,
the diagnostic rounds). Main round 1311/1311 GREEN (includes the four new
gc-module guards and the fixed http_serve UT); stress 278/278, GC stress
64/64, GC cycle-collector 64/64. Single-Worker 1282/1283 and
Forced-Parallel 1281/1282: the single red is codec/test_codec_encode_nul -
the by-design RED repro for issue_283 (codec encode NUL truncation) from
the parallel red-team commit 64210f2c, which landed mid-gate; it is the
only red in every round and is unrelated to the gc series. mem_suite 108s
PASS inside the main round.


**Date:** 2026-11-12 | **Binary:** output/bin/al (macOS, Apple M4, Release)
**Commit:** 39a9316c (feat(gc): per-type live counters) — the zero-behavior
gate for the GC seam refactor series (layered-header split d2f42a53, hook
seam naming 961c7fb9, ALANG_NO_COLLECTORS 1ae007ce) plus the counter commit.
**This is the current rolling full-suite baseline** (rare, expensive run —
routine verification stays focused via `--only`, see AGENTS.md).

Default gate (rc mode, `--fresh`):

| Round | Total | Pass | Fail | Time |
|---|---|---|---|---|
| 1 Main | 1307 | 1306 | 1 | 15m04s |
| 2 Single-Worker | 1278 | 1278 | 0 | 9m01s |
| 3 Forced-Parallel | 1277 | 1277 | 0 | 8m32s |
| 4 Stress | 278 | 278 | 0 | 1m10s |
| 5 GC Stress | 60 | 60 | 0 | 2m34s |
| 6 GC Cycle-Collector | 60 | 60 | 0 | 0m51s |

Sub-suites (main round): SPEC 395/395 PASS; GC memory suite PASS (verdicts
under AL_GC_MODE=full); cache consistency / flat-name / bytecode-dump class
suites PASS. The single red is `ut/http_serve` — a C++ UT that no longer
COMPILES: the per-request SSE stream commit (3d618b60) changed
HttpHvDequeueRequestBlocking to return HttpQueueRequestPtr (shared_ptr)
while the UT still binds the raw-pointer API (last synced at e63c705d).
Pre-existing on master (3d618b60 landed after the 2026-11-11 baseline run),
unrelated to the GC commits — fix scheduled as a standalone UT sync.

Mode passes (same suite, `--fresh`, process-wide AL_GC_MODE): cycle
1306+1278+1277+278+60+60 with the identical single red; full
1306+1278+1277+278+60+60 identical. test_gc_vm_mechanics_rc failed once in
the first rc pass's Single-Worker round (machine under residual load from a
killed suite attempt) and passed on every subsequent run in all three modes
— classified into the documented load-flake family, not a regression.
mem_suite standalone run: PASS.

Benchmark (`--al-only --c-only`, single sweep) vs the 2026-11-03 Machine-3
table: no row regressed; alloc/GC-heavy rows moved well inside the band or
better (oop/class_instantiate 1022 -> 625 ms, datastruct/dict_get_set
449 -> 378, gc/gc_pause 140 -> 123, gc/gc_throughput 339 -> 335,
datastruct/list_append_pop 1409 -> 1357, micro/binop_int 10 -> 9,
micro/cmp_jump 25 -> 26). The per-type live counters' extra fetch_add /
fetch_sub on the RegisterObject / FreeObject sites cost nothing measurable.

**Date:** 2026-11-11 | **Binary:** output/bin/al (macOS, Apple M4, Release)
**Commit:** ecf42914 (fix(vm): block native wait ends on in-flight GC rounds;
lock upvalue list) — the full-suite gate run for the safepoint mid-round
mutator fix (reviews/issues/issue_282). **This is the current rolling
full-suite baseline** (rare, expensive run — routine verification stays
focused via `--only`, see AGENTS.md).

| Round | Total | Pass | Fail | Time |
|---|---|---|---|---|
| 1 Main | 1303 | 1303 | 0 | 15m14s |
| 2 Single-Worker | 1274 | 1274 | 0 | 8m55s |
| 3 Forced-Parallel | 1273 | 1273 | 0 | 8m38s |
| 4 Stress | 275 | 275 | 0 | 3m29s |
| 5 GC Stress | 60 | 60 | 0 | 2m28s |
| 6 GC Cycle-Collector | 60 | 60 | 0 | 2m17s |

Sub-suites (main round): SPEC 389/389 PASS; C++ UTs PASS; GC memory suite
PASS; cache consistency / flat-name / bytecode-dump class suites PASS. No
cross-round inconsistencies; exit 0. Slowest main-round items: gc/mem_suite
118s, io/test_stdout_backpressure_pty_reader 51s, SPEC 43s. New guard in
this run: tests/coroutine/test_co_safepoint_uvchurn.al (green in all 4
rounds that include it).

**Date:** 2026-09-23 | **Binary:** output/bin/al (macOS, M4, Release)
**Result:** 970/970 passed (single round). Benchmark re-run (single sweep,
--al-only --c-only) shows no regression from the interpreter's new 64-
instruction cadence wall-clock check; interpreter-heavy rows moved within or
below the historical noise band (micro/len_call 203 -> 97, recursion/
fibonacci 15 -> 11, oop/class_instantiate 488 -> 520 vs 492-1477 historical
band). Verified alongside the JIT poisoned-trace closure gate, the
interpreter slice-deadline fix, exception-slot toString dispatch, and the
channel buffer-refill change.


**Date:** 2026-09-15 | **Binary:** output/bin/al (macOS, M4)
**Result:** 821/836 passed (single round). The 15 failures are pre-existing on
master and were each verified against a clean master build: 8 control_flow/
functions (constant-pool IndexError in break/continue edge tests, nul-string
truthiness, range single-form semantics, implicit void return, subscript
call), 5 logging UTs plus SPEC 12_module/4_stdlib/1_logging/test_logging.al
(the stdlib Formatter reads record["pid"] that its own test fixtures lack),
and coroutine/test_co_fault_result_idempotency.al. The watchdog exit fix in
this tree additionally resolved the pty x2 and ut/cli failures seen earlier
the same day (they are timing-sensitive and stalled under the former ~3 s
process-exit latency).

**Date:** 2026-09-13 | **Binary:** output/bin/al.exe (Windows)
**Result:** 794/794 passed on Windows via run.ps1 (single round; SPEC 351/351,
GC memory suite 20/20, cache consistency 36/36 + flat-name 10/10, all 12 C++
UTs PASS). The eight parked-FIFO exit tests (tests/io/test_exit_parked_fifo_*.al,
test_exit_with_parked_fifo_read.al) now self-skip on Windows: their scenario
needs a POSIX FIFO created by mkfifo(1) via os.popen, and Windows has no
writer-less FIFO equivalent (opening a pipe path fails immediately), so the
parked-native-I/O exit path cannot be expressed there — previously 6 tests
failed on the missing `mkfifo` and 2 (write, normal_return) false-passed
without touching a FIFO. Each test wraps its scenario in the same runtime
guard pattern as tests/http/test_http_serve_main_blocking.al. Both runners
(run.sh, run.ps1) now count a test whose output contains a line starting with
"SKIP" as skipped-pass — required because these tests carry .expected files,
and it formalizes the skip convention the pty/http tests already use. POSIX
behavior is unchanged (run.sh fully passing on Linux/macOS with the same
tree).

**Date:** 2026-09-13 | **Binary:** output/bin/al
**Result:** 792/792 passed (single round, --no-spec; SPEC 351/351 passed in a
separate run, +8 from the new parked-FIFO exit edge cases). Refreshed after
the exit-teardown fix series: a coroutine parked in a dual-mode background
read/write on a FIFO (no peer) made every process exit path hang — the
sampled stack showed main inside EmergencyReleaseAll's dlclose, running
libfs's static-destruction ~BlockingWorkQueue → Shutdown → pthread_join on a
worker blocked in fopen(open blocks until a writer appears). Fix:
BlockingWorkQueue is now an intentionally leaked heap singleton with no
Shutdown/join, and the VM teardown paths (EmergencyReleaseAll and ~VM) no
longer dlclose/FreeLibrary native modules (a blocked worker would return into
unmapped code after unload; the import-failure dlcloses in
InstImportNativeModule are untouched — a failed init never submitted work).
Additionally, fs.readFile now supports non-seekable streams (FIFOs, pipes):
regular files keep the seek/tell size probe, other streams read until EOF in
a growing buffer (previously "readFile: seek failed"). New tests
(tests/io/): exit(0)/exit(3)/normal-return/uncaught-exception with a parked
FIFO read, multiple parked readers, registerExitHandler still running on the
SystemExit path, a parked fs.writeFile to a reader-less FIFO, and a
writer-completes-before-exit rendezvous (results cross the coroutine boundary
via a shared list — plain name assignment inside a coroutine binds locally).

**Benchmark note:** idle `--al-only` run matches prior Machine-3 magnitudes
(e.g. string/starts_ends 143 ms, type_annot/parametric_type 383 ms); the
series touches only teardown paths and the blocking queue's lifecycle, no hot
loop.

**Date:** 2026-09-12 | **Binary:** output/bin/al
**Result:** 783/783 passed (two rounds; SPEC 351/351 included, +2 from the new
coroutine-state and exception-attr guards). Refreshed after the SPEC-consistency
fix series (docs + tests): coroutine state/input semantics; builtin-function
contracts (assert truthy-check with "assertion failed, got <value>", any/all
container-element truthiness, zero-arg assert no-op, print kwargs rejected at
compile time); "division by zero" message unified across the four VM binary-op
sites; fs walk error contract / readFile BOM strip / touch mtime / open mode
validation implemented; class inheritance from native classes rejected at
compile time with a guiding error; module top-level bare rethrow preserves
exception type/message/exit code; full §21–§23 architecture-doc alignment (Slot
tag table rewritten from vm.h TagValue, strVal freed by VM not the module, cache
format FNV-1a + varint + dependency list, Frame struct matched to vm.h, JIT GP
pool 8(Win)/10(Linux), native-module API count 67, stale line-number references
replaced with function+file names). SPEC test tree de-drifted: stale empty
directory husks from the §12.3 renumber removed (2_basic_syntax, 12_modules,
nine old-numbered dirs under 12_module/3_native/ — all file-less, untracked).

**Benchmark note:** idle re-run matches the 2026-09-07 Machine-2 table
row-for-row (fibonacci 9 ms, char_at 3405 ms, dict_get_set 4042 ms,
gc_throughput 587 ms — all within single-run noise; char_at now agrees with its
documented ~3.5 s direct-measure value). A first run executed immediately after
the ~40-min test suite showed uniform 1.5-2x inflation including the
C-reference rows (the documented load-inflation signature) and was discarded.
No performance regression from the series (expected: changes touch error paths,
docs, and test files only). Machine-2 table intentionally not refreshed.

**Date:** 2026-09-09 | **Binary:** output/bin/al
**Result:** 670/670 passed (single round; 670/670 also under --double earlier in the series). Refreshed after the
exception-handler crash-fix series (found via freeloop: a `#`-commented line in the user's freeloop.json made
`exit(1)` after the config-abort print CRASH the process with glibc "double free or corruption (out)"):

- **Compiler:** `return`/`break`/`continue` inside a catch body leaked the still-live sibling catch/finally handlers
  onto the VM's global handler stack (CompileTry widened `tryDepth_` around the try body only). Fix: the window now
  covers each catch body (+ inline finally) by the live outer handler count.
- **VM hardening:** `ExceptionHandler` records the pushing frame's code index; both handler searches
  (RunCoroSlice + eval routeEvalException) skip stale handlers instead of applying them (a stale handler resumed
  execution at its catchPc inside a FOREIGN frame — silent control-flow hijack, ambiguity-executed neighbor-code
  bytecode, or the heap corruption above). `InstReturnVal` explicit-return now guards the empty operand stack
  (previously `Back()` read one Slot below the buffer — ASAN heap-buffer-overflow, release heap corruption).
- **Parser:** `ParseTry` never recorded positions and `NewStmt()` mallocs without construction, so Try statements
  carried garbage columns; the typed-catch re-throw surfaced them as a gigabyte-long `^~~~` caret flood (~870MB,
  effectively a hang). Fix: `MakeTryStmt` defaults the fields to -1, `ParseTry` captures the `try` token position,
  and `ReportError` clamps the caret span to the source line.
- **stdlib logging:** the default formatter printed `[] ERROR:` for root-logger records (empty name); the
  `[name] ` segment is now omitted when the name is empty. `logging.error()` convenience calls always use the root
  logger, so freeloop's pre-basicConfig startup-abort line is the visible case.
- **freeloop (nested repo):** the four `logging.error(errMsg)` calls immediately before `_FailStartup(errMsg)`
  duplicated the fatal line; removed (STARTUP ABORTED is the single fatal print now). `InitLoggingConfig` cannot
  cover the abort line by design: it runs in main() after the imports, while the abort fires inside the first
  `GetConfig()` at `import agent/core` time (accepted as-is).

New tests: `tests/error/test_return_in_catch_handler_leak.al` (+.expected — the uncaught "fatal" must report with a
caret span, exit 1; pre-fix it was silently swallowed by the stale handler), `tests/error/test_typed_catch_rethrow_span.al`
(+.expected — span pinned to the `try {` line, no caret flood), `tests/exception/test_catch_body_control_flow.al`
(assert-based: return/break/continue inside catch bodies with live siblings, typed-catch fallthrough, leak-shape
stress), `tests/logging/test_formatter.al` extended with the empty-name record assert.

**Benchmark note:** machine under background load (~5-6, opencode/chrome) during verification — absolute rows
inflated uniformly vs the 2026-09-07 idle table (the documented load-inflation signature), so the Machine-2 table is
intentionally NOT refreshed. Same-load interleaved A/B (pre-fix vs post-fix binaries, 7-8 alternating runs each on
dict_get_set / char_at / try_catch_hot / throw_propagate): medians within noise, distributions fully overlapping —
no resolvable delta. By construction the changes touch only catch-body codegen (extra TryExit), handler-pop
bookkeeping (one compare), and the ReturnVal slow path — no hot-loop interaction.

**Older baseline (2026-09-08):** 667/667 passed (macOS single round; Windows x64 single round via run.ps1). Windows suite went 664/667 → 667/667: `ut/http_serve` now builds and passes on Windows (run.ps1 consumes `extra_flags_windows.txt` — MSVC-syntax /I//D flags + the hv.lib import lib from `build\lib\Release`, output\lib prepended to PATH for hv.dll + libssl/libcrypto-4-x64.dll at runtime, and /EHsc added to the UT cl line for the std::chrono/libhv C4530 unwind requirement); `tests/http/test_http_serve_main_blocking.al` self-skips on Windows (`os.getEnv("OS") == "Windows_NT"` guard — its spawn/kill harness is POSIX-only; the os module has no spawn-with-pid API there; serve semantics remain covered on Windows by ut/http_serve); `ut/conpty` passed in-suite. run.ps1 now prints the compiler's own diagnostics on UT build failure (a silent failure previously cost a full remote-debugging session). The jit_recorder UT's 12 deliberate `TraceRecorder::Abort()` calls no longer spam ERROR logs: the harness sets `AL_LOG_MODULES=jit:off` for that UT in both run.sh and run.ps1 (the logger reads AL_LOG_* in a static initializer, before main, so the env must come from the harness).

**Older baseline (2026-09-07):** 663/663 passed (two full rounds; SPEC included). Refreshed after two back-to-back red/green series. First the TryRunRecursiveAddSub series a63ae57..5b482c7 (tests-first: delta<=0 shape SIGSEGV + int64 wrap hardening; new tests: `tests/ut/recursive_addsub/test_recursive_addsub.cc` — heavy UT via the new `RecursiveAddSubTestAccess` friend seam: valid-shape engagement, both-direction int64 overflow wrap parity, delta==0 and delta<0 rejection — and `tests/functions/test_recursive_fastpath_int64_wrap.al` — fast path vs interpreter twins at fib(30) and both overflow directions). Then the M-4 fix series 2882085..5fac738 (safe side-exit resume points, raw-slot fallback results, taken-branch recording instead of the COMPARE_JUMP abort hook, TraceRecorder::Abort observability). The two deliberately-red M-4 repro tests from 2882085 are green: `tests/jit/test_deopt_replay_state.al` (mid-trace deopt no longer replays committed statements — k == 60000 both modes) and `tests/jit/test_trace_branch_taken.al` (taken branches record with a fall-through deopt instead of permanently untraceable-ing the loop; .jitdump asserts 2 Trace IRs). New harness: a `<test>.al.jitdump` marker makes traced-ness an assertable dimension (run.sh adds a --jit-dump run; the .expected "Trace IR" pattern must match). Also new: `tests/jit/test_attr_guard_recover.al` (control group), `tests/jit/test_attr_box_transition_fn.al` (+.jitdump/.jitoff — restores the module-level box-guard E2E that b0f21b8 silently turned interpreter-only), `tests/error/test_div_zero_hot_fn.al` / `test_mod_zero_hot_fn.al` (function-frame versions — the JIT div/mod zero-guards previously had zero firing coverage because the module-level originals never traced).

**Benchmark note:** no regression from the M-4 series (closure_capture 161 vs 158 ms, recursive_local 466 vs 471, method_dispatch 18 vs 18, cmp_jump 54 ms — deltas vs the 2026-09-04 Machine-3 table predate the series; measured twice, same values).

**Known observations (no test failures):**
- `test_http_timeout.al` (SPEC) is startup-race flaky against its delay_server; passes on rerun.
- macOS refuses to exec unsigned binaries named `*.app` (SIGKILL at exec) — the packer now warns when the `-o` name ends in `.app`; under any other name the same image runs.
- M-4 RESOLVED (5fac738): mid-body side exits now resume at safe pcs (SafeResumePc walk: loop-head stack depth + no committed-statement replay) and fallback-call results are raw IR_VOID slots (no tag-guard churn). Residual design notes: fallback results consumed by arithmetic or compares still make the loop untraceable (interpreted — correct, conservative); `EmitGuardNoOverflow` remains dead code.
- Traced-attr coverage remains narrower than the interpreter's: direct local-attr loads and stack-receiver method calls abort recording (no flat mapping / not whitelisted). Loops needing those shapes run interpreted — correct, just not JIT'd.

**Older baseline (2026-09-07, pre-M-4 series):** 650/650 after the audit-fix series a21e951..089c751 (pack command injection, JIT int-division semantics + div/mod zero guards, x86 attr status 32-bit compare, bundle manifest validation, SFX cache ownership/permissions, subnormal float literals, leading-zero floats, consumed-void semantics, SFX TOC hardening).

**Older baseline (2026-09-07, audit-fix series a21e951..089c751):** 650/650 passed (two full rounds). Covered: pack command injection, JIT int-division semantics + div/mod zero guards, x86 attr status 32-bit compare, bundle manifest validation, SFX cache ownership/permissions, subnormal float literals, leading-zero floats, consumed-void semantics, SFX TOC hardening. New tests: `tests/jit/test_div_true_division.al` (+`.jitoff`), `tests/error/test_div_zero_hot_loop.al`, `tests/error/test_mod_zero_hot_loop.al`, `tests/error/test_literal_leading_zero_float.al`, `tests/basic/test_subnormal_float.al`, `tests/ut/pack/test_pack_paths.cc`; `tests/jit/test_inline_void_setter.al` now asserts consumed-void value semantics (x == void).

**Older baseline (2026-09-06):** 640/641 passed (1 known failure — `ut/cli` from the in-progress self-extracting-app work: its step-6 corruption-message assertion fails independent of the lexer/JIT series; confirmed on a tree without those changes). No regressions from the scientific-notation lexer series (aaa541e8) or the JIT recorder series b9c8693..a1e3892 (frame-depth callee skip, real void placeholder, dead-result guard skip, inliner ref-validity gate, int attr-load type guard).

**New coverage in this series (UT infra: `.jitoff` dual-mode marker, `needs_lang_obj`/`extra_sources.txt` heavy-UT builds with a stamped /tmp lang-runtime archive):**
- `tests/ut/lexer` — scientific-notation token boundaries (caught an identifier-as-float lexer bug on first implementation)
- `tests/ut/jit_recorder` — synthetic-VM recorder UT (JitTestAccess seam): void/native/CallDirect skip balance, placeholder is a real node, inlined-store IR shape, ref-validity gate, entry-frame-return abort
- `tests/jit/test_scientific_notation.al`, `tests/basic/test_scientific_notation.al`, `tests/error/test_float_literal_out_of_range.al`
- `tests/jit/test_void_call_skip.al`, `tests/jit/test_inline_void_setter.al`, `tests/jit/test_inline_rollback_void.al` (+`.jitoff` dual-mode)
- `tests/jit/test_float_attr_box_guard.al` — fully-traced box-transition E2E unlocked (traced store of a boxed int64 into a float attr → next traced load deopts; reverse direction via re-record cycles)

**Benchmark baseline: NOT refreshed in this series.** A concurrent task kept the machine at load ~2.4 during verification (all rows inflated ~30% uniformly, including untouched ones). Same-load A/B measurements were used instead: recorder series geomean 1.016 (pre/post inliner gate) and 1.004 (int attr-load guard) — no systematic cost; oop/method_dispatch improved 66 -> 59 ms from the void-fallback deopt fix. Refresh the Machine-2 table when the machine is idle.

**Known failures:**
- `ut/cli` — in-progress self-extracting-app WIP (see above)

**Known perf regression (discovered 2026-09-07, NOT from the network-interface series) — FIXED same day:**
- `recursion/fibonacci` 11 ms → ~210-230 ms (~20x). Bisect: `b0f21b85` (fix(vm): entry-module namespace + fused-op module-global visibility) was the introducing commit — 172eeb3a runs fibonacci at 6-7 ms, b0f21b85 at 208-238 ms (verified via checkout builds + perf: the parent spends 83% in `TryRunRecursiveAddSub`). Root cause: `InstDoCall`'s native-recursion fast path (the `TryRunRecursiveAddSub` entry in vm.cc) was gated on `moduleObject == nullptr`; after b0f21b85 every entry-module function captures the new namespace object, so the gate never passed and the fast path went permanently dead. Fix: drop the moduleObject condition — the accepted 5-instruction shape touches only local[0] and int constants (symbols.size()==1, no global/attr reads), so the callee's defining module is unobservable and the fast path is semantics-preserving (gate now `argsSize == 1 && upvalues == nullptr`, with a comment at the site). b0f21b85 itself was correct and is NOT reverted.

**Resolved since 2026-08-18 (verified passing on 2026-09-05 binary):**
- `gc/mem_suite` → `stress_heavy`: previously recorded FAIL_LEAK — now PASS (steady state stable)
- `gc/mem_suite` → `exception_rethrow`: previously recorded FAIL_CRASH (Issue #2) — now PASS
- `exception/test_rethrow_loop.al`: previously Issue #2 (bare rethrow across coroutine slice) — now passes
- `gc/mem_suite` → `bigstring_container_churn`: previously FAIL_LEAK (unbounded growth, bad_alloc at 2GB ulimit after ~200 iterations) — now PASS after the intern-pool runtime-string fix (2026-09-05)
- `gc/mem_suite` → `bigstring_container_churn` intermittent FAIL_LEAK verdict (2026-09-16): the two-phase workload (150 growing + 150 settled iterations) defeats the RSS-slope heuristics — phase-1 growth drags `second_half_slope` and the sawtooth-peak comparison, and the 10-sample `late_steady` window is shorter than one GC sawtooth cycle (~28ms, ~130MB amplitude here), so the verdict was sampling luck. Fixed in `mem_monitor.py`: before the final FAIL in the growth branch, the final 20% of samples is split into 8 blocks and the min/max envelope drift is regressed — drift <= max(4x noise floor, 5% of peak) on both envelopes is a settled workload (PASS); a still-climbing tail (real leak) keeps raising both envelopes and still FAIL_LEAKs. Verified: synthetic leak signatures still fail; mem_suite 29/29.

**Fixed: intern-pool retention of large runtime strings (2026-09-05):**
- Root cause: `GcStringPool::Intern` never evicts and traced strings are permanent GC roots; every runtime string flowing through VM/native boundaries was interned, so unique large strings (json/module returns, f-strings, ToString, input/readLine/readRaw, repr) accumulated forever. This produced the FreeLoop REPL OOM shape (growing history container + per-iteration json churn → ~98% CPU, unbounded RSS).
- Fix: new `VM::MakeDataString(std::string&&)` routes strings by size — ≤256 bytes stay interned (de-duplication preserved for identifiers/keys/short strings), longer ones become unique GC-managed strings (`StoreUnique`) reclaimed once unreachable. Applied at all runtime-data sites: `module_api.cc` LangSlot funnel (all native module string returns), arr/dict/set `toString`, `str()` fallback, f-string interpolation, `chr()`, `repr()`, `format()` fallback, `input()` (both paths), `readLine()` (all 5 branches), `readRaw()` (all 3 branches). Compile-time constants, identifier/name interning, exception metadata, numeric-format buffers, and `InternDeep` (eval-only) remain interned.
- Verification: mem_suite 29/29 (churn entry now two-phase: 150 growing + 150 plateau iterations; pre-fix binary still aborts under 4GB ulimit with FAIL_CRASH, post-fix PASSes with slope ≈ 0 and peak < 300MB).
- Correction (2026-10-09): the ≤256-byte Intern branch above turned out to be the short-string side of the same retention disease — every unique short runtime string (f-string interpolations, stdin lines, request keys) became a permanent GC root and grew RSS linearly in long-lived hosts (guard: `tests/gc/test_gc_ex_payload_string_retention.al`, +47 MB → +32 KB over a 300k-churn loop). `MakeDataString` now routes ALL runtime data through `StoreUnique` (no interning); only compile-time constants, identifier/name interning, exception metadata, numeric-format buffers, and `InternDeep` (eval-only) remain interned.

**Benchmark snapshot (2026-09-05, post-audit series, single run `--al-only --c-only`):**

| arithmetic/heavy | 4 | 70 | 17.50x |
| arithmetic/loop | 3 | 11 | 3.66x |
| builtin/conv_int_str | 75 | 318 | 4.24x |
| builtin/len_attr | 3 | 260 | 86.66x |
| builtin/range_iter | 3 | 68 | 22.66x |
| builtin/type_call | 3 | 464 | 154.66x |
| datastruct/dict_get_set | 309 | 4508 | 14.58x |
| datastruct/list_append_pop | 11 | 3324 | 302.18x |
| datastruct/list_index | 4 | 152 | 38.00x |
| datastruct/set_member | 25 | 2045 | 81.80x |
| exception/throw_propagate | 3 | 712 | 237.33x |
| exception/try_catch_hot | 5 | 457 | 91.40x |
| format/fstr_interpolate | 19 | 333 | 17.52x |
| func/closure_capture | 4 | 726 | 181.50x |
| func/default_args | 3 | 302 | 100.66x |
| func/kw_args | 3 | 353 | 117.66x |
| func/recursive_local | 12 | 1966 | 163.83x |
| gc/gc_pause | 3 | 253 | 84.33x |
| gc/gc_throughput | 3 | 633 | 211.00x |
| loop/for_array_sum | 4 | 306 | 76.50x |
| loop/for_range_n | 3 | 6 | 2.00x |
| loop/while_simple | 4 | 21 | 5.25x |
| micro/binop_float | 6 | 16 | 2.66x |
| micro/binop_int | 6 | 401 | 66.83x |
| micro/cmp_jump | 5 | 229 | 45.80x |
| micro/len_call | 3 | 225 | 75.00x |
| micro/local_load_store | 4 | 18 | 4.50x |
| micro/str_subscript | 6 | 196 | 32.66x |
| micro/str_truth | 3 | 89 | 29.66x |
| module/import_cache_hit | 3 | 786 | 262.00x |
| oop/class_instantiate | 3 | 1704 | 568.00x |
| oop/inherit_call | 3 | 13 | 4.33x |
| oop/method_dispatch | 3 | 54 | 18.00x |
| oop/mro_call | 3 | 13 | 4.33x |
| recursion/deep | 5 | 230 | 46.00x |
| recursion/fibonacci | 7 | 11 | 1.57x |
| recursion/mutual | 3 | 76 | 25.33x |
| slice/multi_assign | 3 | 810 | 270.00x |
| slice/slice_copy | 3 | 531 | 177.00x |
| slice/slice_step | 20 | 582 | 29.10x |
| string/char_at | 29 | 3799 | 131.00x |
| string/concat | 3 | 6 | 2.00x |
| string/find | 4 | 6 | 1.50x |
| string/repeat | 3 | 6 | 2.00x |
| string/replace | 4 | 7 | 1.75x |
| string/reverse | 4 | 12 | 3.00x |
| string/slice | 7 | 14 | 2.00x |
| string/split | 8 | 16 | 2.00x |
| string/starts_ends | 8 | 764 | 95.50x |
| string/trim_count | 44 | 975 | 22.15x |
| string/upper | 3 | 6 | 2.00x |
| type_annot/annot_check | 3 | 293 | 97.66x |
| type_annot/parametric_type | 3 | 1777 | 592.33x |

**Date:** 2026-10-06 | **Binary:** output/bin/al
**Context:** safepoint barrier rework (pool threads into quorum; see
reviews/issues/issue_136). No optimization intended; gate check only. The
GC-path additions (compound quorum evaluation, stop-fd poke on barrier
requests, LockGlobalVars engaging for pool members) show no regression:
a same-day HEAD comparison run puts every item within run-to-run noise
(list_append_pop 1165 vs 1158, gc_pause 90 vs 89, binop_int 137 vs 138,
slice_copy 243 vs 246). The 2026-10-05 table's values read ~+1-5% higher
when re-measured today on HEAD as well (dict_get_set 1470 vs 1486,
list_append_pop 1158 vs 1108) - machine drift, not a code change. New
fields in VMExec/VM/CoroScheduler are tail-placed on purpose (see
reviews/issues/issue_137 for the layout-sensitive latent over-write this
movement exposed); do not re-order them casually.

**Date:** 2026-10-08 | **Binary:** output/bin/al
**Context:** default-on shared-freelist integrity walk (per-Collect, no
sampling; AL_SLAB_VERIFY=0/1 disables) + sorted page-range binary search
for the per-node membership check. Deliberate detection cost approved as
a tradeoff: gc_pause 95 -> 103 ms (two consistent samples, +8% on the
GC-pause microbench), gc_throughput 211 -> 221/217, all other items
within noise of the same-day pre-walk run (import_cache_hit 239 -> 249/
238, class_instantiate 465 -> 477/470, slice_copy 264 -> 275/277,
char_at 1141 -> 1212/1207, concat 5 -> 5). The walk is O(pages log
pages + nodes log pages) via per-bucket sorted page bounds; production
workloads with adaptive GC thresholds run far fewer collects than the
pause microbench, so the measured overhead is an upper bound.

**Date:** 2026-10-09 | **Binary:** output/bin/al
**Context:** end-of-session gate after the bare-name resolution cluster
(compiler), single-worker pump kick + pre-pump re-sweep (VM), idempotent
StopEventLoop, fs attribute channel and the string trim family. Full suite
1113/1113 + 1097/1097 + 246/246 (3 rounds). Single bench run
(`--al-only --c-only`): AL-side rows at or better than the 2026-10-08 table
(char_at 1223 vs 1207/1212, binop_int 3 vs 8-class small-value noise,
gc_pause 3, gc_throughput 3, class_instantiate 479 vs 477/470,
import_cache_hit 247 vs 249/238, slice_copy 277 = prior). The C-reference
column differs from prior sweeps (rep-count variance), so cross-run
comparisons key on the AL column and the ratio shape; no row regressed.

**Date:** 2026-10-10 | **Binary:** output/bin/al
**Context:** gate after the upvalue wave (method-dispatch closure binding,
attrs-capture cells, nested wait-drive depth cap, parser unterminated-call
rejection). First bench run caught a real hot-path regression from the
dispatch change: the interned-method-id resolution sat OUTSIDE the
freeVarNames gate on the inline-cache hit path, adding a mutex + intern
lookup per plain-method call - class_instantiate 472-479 -> 610 ms.
Fixed by gating the resolution on freeVarNames (with the resolved id
cached in constNameInternIds like the module-namespace branch); post-fix
run: class_instantiate 489, method_dispatch 20, closure_capture 215,
gc_pause 101 (deliberate freelist-walk band), dict_get_set 1419,
list_append_pop 1174, char_at 1247, slice_copy 278 - all at the
2026-10-05/08/09 noise band or better. Full suite 1129+1113+247 (3
rounds) after the fix; FA pty soak 15/15 with default guards.

**Date:** 2026-10-12 | **Binary:** output/bin/al
**Context:** recorded after the vm split (vm.cc 26.2k lines -> vm/core/ modules)
collapsed every benchmark 3-5x: the dispatch loops inline their hot
instruction handlers, which stopped working cross-TU. Fixed by enabling
CMAKE_INTERPROCEDURAL_OPTIMIZATION (LTO) for Release builds. Numbers at
or better than the 2026-10-05 table; gc_pause 100 sits in the deliberate
freelist-walk band (10-10 note: 101); recursive_local 683 and the slice
rows (+10-17%) are the accepted LTO layout band. Full suite
1136+1115+247 (3 rounds), 10m23s main round (was 11m17s pre-LTO).

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 4 | 22 | 5.50x |
| arithmetic/loop | 3 | 6 | 2.00x |
| builtin/conv_int_str | 36 | 98 | 2.72x |
| builtin/len_attr | 3 | 75 | 25.00x |
| builtin/range_iter | 3 | 30 | 10.00x |
| builtin/type_call | 3 | 117 | 39.00x |
| datastruct/dict_get_set | 108 | 1390 | 12.87x |
| datastruct/list_append_pop | 6 | 1106 | 184.33x |
| datastruct/list_index | 3 | 48 | 16.00x |
| datastruct/set_member | 4 | 538 | 134.50x |
| exception/throw_propagate | 3 | 470 | 156.67x |
| exception/try_catch_hot | 4 | 160 | 40.00x |
| format/fstr_interpolate | 11 | 77 | 7.00x |
| func/closure_capture | 3 | 201 | 67.00x |
| func/default_args | 3 | 94 | 31.33x |
| func/kw_args | 3 | 118 | 39.33x |
| func/recursive_local | 6 | 683 | 113.83x |
| gc/gc_pause | 3 | 100 | 33.33x |
| gc/gc_throughput | 3 | 210 | 70.00x |
| loop/for_array_sum | 3 | 104 | 34.67x |
| loop/for_range_n | 3 | 4 | 1.33x |
| loop/while_simple | 3 | 8 | 2.67x |
| micro/binop_float | 4 | 6 | 1.50x |
| micro/binop_int | 4 | 127 | 31.75x |
| micro/cmp_jump | 4 | 71 | 17.75x |
| micro/len_call | 3 | 67 | 22.33x |
| micro/local_load_store | 4 | 7 | 1.75x |
| micro/str_subscript | 4 | 62 | 15.50x |
| micro/str_truth | 3 | 31 | 10.33x |
| module/import_cache_hit | 3 | 236 | 78.67x |
| oop/class_instantiate | 3 | 466 | 155.33x |
| oop/inherit_call | 3 | 7 | 2.33x |
| oop/method_dispatch | 3 | 21 | 7.00x |
| oop/mro_call | 3 | 7 | 2.33x |
| recursion/deep | 3 | 82 | 27.33x |
| recursion/fibonacci | 5 | 6 | 1.20x |
| recursion/mutual | 3 | 27 | 9.00x |
| slice/multi_assign | 4 | 332 | 83.00x |
| slice/slice_copy | 3 | 260 | 86.67x |
| slice/slice_step | 15 | 171 | 11.40x |
| string/char_at | 3 | 1148 | 382.67x |
| string/concat | 3 | 4 | 1.33x |
| string/find | 3 | 5 | 1.67x |
| string/repeat | 3 | 4 | 1.33x |
| string/replace | 3 | 4 | 1.33x |
| string/reverse | 3 | 4 | 1.33x |
| string/slice | 3 | 4 | 1.33x |
| string/split | 3 | 5 | 1.67x |
| string/starts_ends | 3 | 174 | 58.00x |
| string/trim_count | 18 | 263 | 14.61x |
| string/upper | 3 | 5 | 1.67x |
| type_annot/annot_check | 3 | 83 | 27.67x |
| type_annot/parametric_type | 3 | 576 | 192.00x |

**Date:** 2026-10-13 | **Binary:** output/bin/al

**Context:** acceptance re-run after the slab wild-free guard on the Free
path (alignment + page-span check, two relaxed atomic loads before any
slot read). Full `--al-only --c-only` run: all correctness gates PASS;
`gc_pause` — the only benchmark churning GcNew/GcFree through the guarded
path — flat at 99 (baseline 100; three direct re-runs 0.09s). Alloc-adjacent
rows drifted +5-10% (list_append_pop 1211, set_member 584, char_at 1244),
inside the documented cross-session noise bands (char_at 1148-1247,
set_member 423-590 across prior dated entries); binop_int's 143 outlier
fell back to 130 on re-run. No regression attributable to the guard; the
2026-10-12 table remains the reference.

**Date:** 2026-10-14 | **Binary:** output/bin/al

**Context:** recorded after the slab-forensics decoupling (bodies moved to
lang/c/vm/memdbg.{h,cc}; gc.h/gc.cc keep declarations + thin hooks) and the
AL_MEM_DEBUG master switch (release default off: the hot paths collapse to
one predictable branch). Same-tree A/B rebuild (pre-move stash vs moved
tree, 5 hot benchmarks x3 direct runs) measured parity: binop_int
159/151-160, for_array_sum 130/128, gc_throughput 240/233-240,
list_append_pop 1770/1174-1221, method_dispatch 39/38. The full tables
below were captured in a slow machine window (uniform +25-60% vs the
2026-10-12 reference on untouched arithmetic rows as well, e.g. binop_int
103 -> 138-142, arithmetic/heavy 16 -> 23-24); the 2026-10-12 table remains
the reference. No regression attributable to the refactor: the A/B delta is
at or below noise on every row, and the release build with the master off
differs from the pre-move tree only by branch-not-taken checks.

**Date:** 2026-10-22 | **Binary:** output/bin/al

**Context:** RC-primary GC restructuring. Stage work: per-round accounting
(phase timings + victim classes in the memdbg round ring / [GCSTATS]),
integrity walks made opt-in (`AL_SLAB_VERIFY=2`; reverts the accepted
gc_pause 95->103 default-on walk), O(1) incremental `AdjustThreshold`
(no third full-heap pass per round), drain-only safepoint rounds (retired
buffers + deferred data-child releases + newborn prune drain without
mark/sweep; pressure cap 64MiB -> 8MiB), forensic mark-sweep isolated into
gc_full.cc with the shared per-type child traversal in gc_children.h, and
data-struct real refs (listData/dictData/setData attach pins; detach
releases deferred to the round drain). The trial-deletion cycle collector
(gc_cycle.cc, `AL_GC_CYCLE=1`) is wired and green under the ALang gc +
coroutine suites but stays opt-in: a heap-corruption crash on the
apy/python embed path under candidate-driven rounds is recorded as an issue
(default remains the mark-sweep).

Same-tree A/B (stash vs reworked tree, full `--al-only --c-only`, median of
7): gc_pause 116/113, gc_throughput 315/315, list_append_pop 2030/2059,
set_member 967/940, dict_get_set 2110/2094, closure_capture 302/301,
type_call 232/233, try_catch_hot 229/228 - parity on every row (delta at or
below noise). The absolute numbers sit in a slow machine window (uniform
+40-85% vs the 2026-10-12 reference on untouched rows as well, e.g.
list_append_pop 1106 -> 2030 on BOTH trees); the 2026-10-12 table remains
the reference. No regression attributable to the restructuring.

**Date:** 2026-10-24 | **Binary:** output/bin/al

**Context:** The trial-deletion cycle collector became the process DEFAULT
(AL_GC_FULL=1 / AL_GC_CYCLE=0 select the forensic mark-sweep; see the flip
commit). Two collector-mode fixes landed with it: acyclic garbage now dies
eagerly at the candidate-pin floor (a decrement leaving the collector's own
pin as the sole unit un-pins and destroys immediately - previously every
formerly-buffered object waited for a round, starving destroy callbacks in
low-allocation programs: the native-iterator churn leaked 210/210), and
candidate entries carry a slot generation + push directly to the shared
deque (the TLS batch that only flushed at 128 entries hid true cycles from
rounds in quiet programs). Same-window A/B, full `--al-only` (default cycle
vs AL_GC_FULL=1, median of 7): gc_pause 136/117, gc_throughput 701/321,
list_append_pop 2164/2116, dict_get_set 2269/2224, set_member 953/957,
closure_capture 300/301, type_call 239/236, try_catch_hot 229/229. The
application rows sit at parity (<=2%); the gc rows carry the cycle-mode
per-object bookkeeping cost (newborn registry insert + first-ref ticket +
candidate push, one uncontended mutex each) - gc_throughput's allocation
churn doubles, app-level composition rows do not regress. Full suite green
on the default mode (1177+1154+260+40 across 4 rounds); mem_suite 29/29.

**Date:** 2026-10-26 | **Binary:** output/bin/al

**Context:** cycle-collector round fix: `GcUnrefImpl` now clears the
speculative destroy-deferred claim on surviving decrements (the stale flag
poisoned every later round's safety check - rounds two onward identified
islands but freed nothing), and `CycleRound`'s isSnapshot/inIsland membership
probes moved from linear scans to hash sets (a lex-churn round with
island/processed at ~64k members made the round quadratic; 111k-node island
mark phase 2.3s@128k -> 85ms@111k). Stash-window A/B, full `--al-only
--c-only`: gc_pause 162->167, gc_throughput 816->822, list_append_pop
2159->2200, dict_get_set 2276->2271, set_member 949->965, closure_capture
295->306, type_call 234->240, try_catch_hot 232->239, class_instantiate
1144->1166, char_at 2164->2198, binop_int 222->220, arithmetic/heavy 37->36
- all rows within the same-tree single-run jitter band (back-to-back runs of
the fixed tree itself show gc_pause 158 vs 167); 53/53 correctness matches.
Full suite 1195+1173+261+43 with the single failure being the mem_suite
FULL-mode face tracked separately (verdict-budget issue); focused gc
category 40/40 x 3 rounds green.

**Date:** 2026-10-26 | **Binary:** output/bin/al

**Context:** FULL-mode forensic verdict rework: the per-victim island verdict
(spent full-heap scans from a 64-pass budget; exhausted victims were cached
KeepAlive forever - the batch-cycle leak) is replaced by one reverse-edge heap
pass plus in-memory per-component closure walks; only PROVEN keep verdicts are
cached now, ambiguous ones re-verdict next round. Default-mode (cycle
collector) code is untouched except the round-accounting field; the suite
gate runs at parity: gc_pause 154, gc_throughput 808, dict_get_set 2259,
list_append_pop 2155, binop_int 220, arithmetic/heavy 36 - flat or better vs
the same-day post-206 table. mem_suite 29/29 (the FAIL_LEAK corpus now frees
~267k objects per verdict round, previously freedTotal=0); full suite
1196+1173+261+43 green; 53/53 benchmark correctness.

**Date:** 2026-10-30 | **Binary:** output/bin/al

**Context:** first entry of the interpreter hot-path recovery batch. The same
window carried a loaded machine (load 4-8 of 10 cores from unrelated host
work), so absolute rows read high; attribution came from an interleaved
same-window A/B against the pre-change build (median of 5 alternating runs).

Change 1 - DrainDeferredTempRoots moved from every dispatched instruction to
the 64-instruction slice-cadence check (slice.cc): the per-instruction call
paid a cross-TU call plus a thread_local vector probe through the dyld TLV
thunk (`_tlv_get_addr` leaf visible in sample profiles, ~9% of dict_get_set).
Draining only removes over-retaining roots, so a bounded drain delay is safe
(exception throws keep the root until the next cadence drain instead of the
next dispatch).

A/B vs pre-change build: binop_int 235->174 (-26%), char_at 2293->1730 (-25%),
dict_get_set 2401->1919 (-20%), list_append_pop 2265->1832 (-19%),
fibonacci 24->21, slice_copy 1251->1182, gc_throughput 825->821 - no row
regressed; cycle-round-bound rows (slice_copy, gc_throughput) unchanged as
expected (their cost is the trial-deletion round machinery, addressed by the
follow-up changes). Focused suite basic+functions+coroutine+gc: 314+314+171+45
all green across 4 rounds.

Change 2 - GcUnrefImpl's surviving-decrement sweepGrace clear gated on the
local speculative-set marker instead of running unconditionally (gc.h): a
decrement that never set the round-active destroy claim owes no fetch_and;
every setter still pairs its own set with a clear-or-consume (prevRc==1
defers into the EndSweep drain), so no foreign claim is left stuck and the
original stuck-flag race stays fixed. Same-window A/B vs the change-1 build:
dict_get_set 2008->1939 (-3%), list_append_pop/binop_int within run noise
(direction never worse across 30+ paired runs), gc_throughput/slice_copy
flat (round-bound as expected). Focused suite gc+coroutine+exception+error
green across 4 rounds.

Change 3 - GcRef's newborn-pin release gated on kBirthPinFlag (gc.h): the
after==2 probe now loads the flag word before calling into the registry;
pin-free objects (any second reference on a live single-ref object) skip
the mutex + erase probe. Profile showed ReleaseNewbornPin at ~0.3% of the
main thread (the after==2 shape is rarer than modeled), and the A/B reads
flat-to-slightly-better (list_append_pop -2%, others within noise) - kept
as a strictly-fewer-probes change with zero behavioral delta on the
release path; the flag word is set exactly while the pin unit is
outstanding, and the prune's erase+release still consumes each pin exactly
once.

Change 4 - acyclic-churn containers skip cycle candidacy (gc.cc
BufferCandidate): a leaf predicate (int-mode list; a wrapper whose only
data child is an int-mode list and which carries no attrs/generator/scope
payload) provably owns no back-edge-capable GC child, so it can never be a
cycle member and its purple decrements no longer enter the candidate
buffer. Effect on the slice_copy x10 probe: 70 rounds x ~180k candidates x
~85ms collapsed to 1 round x 0 candidates x 16ms. Same-window A/B:
slice_copy 1161->796 (-31%, 5/5 consistent); gc_throughput and
class_instantiate flat BY DESIGN - their churn is class instances whose
attrs are non-empty, so the conservative predicate keeps them candidated
(follow-up opportunity: a monotonic attrs-ever-held-GC bit maintained at
the attr-write sites); dict_get_set/list_append_pop/binop_int/char_at
within noise. Focused gc+class+coroutine suite green across 4 rounds.

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 4 | 29 | 7.25x |
| arithmetic/loop | 4 | 9 | 2.25x |
| builtin/conv_int_str | 38 | 281 | 7.39x |
| builtin/len_attr | 4 | 110 | 27.50x |
| builtin/range_iter | 4 | 40 | 10.00x |
| builtin/type_call | 4 | 195 | 48.75x |
| datastruct/dict_get_set | 114 | 1940 | 17.01x |
| datastruct/list_append_pop | 6 | 1816 | 302.66x |
| datastruct/list_index | 4 | 72 | 18.00x |
| datastruct/set_member | 5 | 801 | 160.20x |
| exception/throw_propagate | 4 | 492 | 123.00x |
| exception/try_catch_hot | 4 | 199 | 49.75x |
| format/fstr_interpolate | 12 | 172 | 14.33x |
| func/closure_capture | 4 | 251 | 62.75x |
| func/default_args | 4 | 116 | 29.00x |
| func/kw_args | 4 | 136 | 34.00x |
| func/recursive_local | 7 | 697 | 99.57x |
| gc/gc_pause | 4 | 179 | 44.75x |
| gc/gc_throughput | 4 | 820 | 205.00x |
| loop/for_array_sum | 4 | 159 | 39.75x |
| loop/for_range_n | 4 | 7 | 1.75x |
| loop/while_simple | 4 | 11 | 2.75x |
| micro/binop_float | 5 | 9 | 1.80x |
| micro/binop_int | 4 | 171 | 42.75x |
| micro/cmp_jump | 4 | 93 | 23.25x |
| micro/len_call | 4 | 97 | 24.25x |
| micro/local_load_store | 4 | 10 | 2.50x |
| micro/str_subscript | 4 | 86 | 21.50x |
| micro/str_truth | 4 | 43 | 10.75x |
| module/import_cache_hit | 4 | 310 | 77.50x |
| oop/class_instantiate | 4 | 1142 | 285.50x |
| oop/inherit_call | 4 | 10 | 2.50x |
| oop/method_dispatch | 4 | 24 | 6.00x |
| oop/mro_call | 4 | 10 | 2.50x |
| recursion/deep | 4 | 93 | 23.25x |
| recursion/fibonacci | 5 | 8 | 1.60x |
| recursion/mutual | 4 | 31 | 7.75x |
| slice/multi_assign | 4 | 1229 | 307.25x |
| slice/slice_copy | 4 | 1328 | 332.00x |
| slice/slice_step | 15 | 353 | 23.53x |
| string/char_at | 4 | 1587 | 396.75x |
| string/concat | 4 | 8 | 2.00x |
| string/find | 4 | 7 | 1.75x |
| string/repeat | 4 | 7 | 1.75x |
| string/replace | 4 | 7 | 1.75x |
| string/reverse | 4 | 7 | 1.75x |
| string/slice | 4 | 7 | 1.75x |
| string/split | 4 | 9 | 2.25x |
| string/starts_ends | 4 | 190 | 47.50x |
| string/trim_count | 21 | 435 | 20.71x |
| string/upper | 4 | 7 | 1.75x |
| type_annot/annot_check | 4 | 106 | 26.50x |
| type_annot/parametric_type | 4 | 912 | 228.00x |

**Batch close (2026-10-30, same machine, load 2.6 window - the cleanest of
the day):** final `--al-only --c-only` after the four changes above plus the
watchdog dump-dir fix (non-perf). vs the pre-batch run earlier the same day
(load ~4): slice_copy 1280->736 (-43%), multi_assign 1157->681 (-41%),
binop_int 242->168 (-31%), char_at 2252->1609 (-29%), list_append_pop
2323->1731 (-25%), dict_get_set 2420->1835 (-24%), set_member 1006->820
(-18%), class_instantiate 1238->1114 (-10%), gc_throughput 821->709 (-14%),
gc_pause 172->150 (-13%), dispatch micro rows -20..-27% (len_call, cmp_jump,
str_subscript, len_attr); no row regressed. vs the 2026-10-12 reference
table a real gap remains on the allocation-churn rows (slice_copy ~2.8x,
gc_throughput ~3.4x, class_instantiate ~2.4x, load-adjusted): the residual
cost is the cycle collector's per-object newborn-registry bookkeeping plus
instance-attrs churn (gc_throughput's Node / class_instantiate's Point)
that the conservative leaf predicate keeps candidated - the follow-up
opportunities are the monotonic attrs-ever-held-GC bit and the newborn
registry redesign (flag-arbiter or per-thread shards).

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 3 | 29 | 9.66x |
| arithmetic/loop | 3 | 8 | 2.66x |
| builtin/conv_int_str | 37 | 265 | 7.16x |
| builtin/len_attr | 3 | 110 | 36.66x |
| builtin/range_iter | 3 | 41 | 13.66x |
| builtin/type_call | 3 | 203 | 67.66x |
| datastruct/dict_get_set | 112 | 1835 | 16.38x |
| datastruct/list_append_pop | 6 | 1731 | 288.50x |
| datastruct/list_index | 3 | 67 | 22.33x |
| datastruct/set_member | 4 | 820 | 205.00x |
| exception/throw_propagate | 3 | 492 | 164.00x |
| exception/try_catch_hot | 4 | 191 | 47.75x |
| format/fstr_interpolate | 11 | 171 | 15.54x |
| func/closure_capture | 3 | 240 | 80.00x |
| func/default_args | 3 | 110 | 36.66x |
| func/kw_args | 3 | 130 | 43.33x |
| func/recursive_local | 6 | 716 | 119.33x |
| gc/gc_pause | 3 | 150 | 50.00x |
| gc/gc_throughput | 3 | 709 | 236.33x |
| loop/for_array_sum | 3 | 158 | 52.66x |
| loop/for_range_n | 3 | 6 | 2.00x |
| loop/while_simple | 3 | 10 | 3.33x |
| micro/binop_float | 4 | 8 | 2.00x |
| micro/binop_int | 4 | 168 | 42.00x |
| micro/cmp_jump | 4 | 92 | 23.00x |
| micro/len_call | 3 | 98 | 32.66x |
| micro/local_load_store | 3 | 9 | 3.00x |
| micro/str_subscript | 4 | 85 | 21.25x |
| micro/str_truth | 3 | 42 | 14.00x |
| module/import_cache_hit | 3 | 300 | 100.00x |
| oop/class_instantiate | 3 | 1114 | 371.33x |
| oop/inherit_call | 3 | 8 | 2.66x |
| oop/method_dispatch | 3 | 22 | 7.33x |
| oop/mro_call | 3 | 9 | 3.00x |
| recursion/deep | 3 | 90 | 30.00x |
| recursion/fibonacci | 5 | 7 | 1.40x |
| recursion/mutual | 3 | 30 | 10.00x |
| slice/multi_assign | 3 | 681 | 227.00x |
| slice/slice_copy | 3 | 736 | 245.33x |
| slice/slice_step | 16 | 337 | 21.06x |
| string/char_at | 3 | 1609 | 536.33x |
| string/concat | 3 | 6 | 2.00x |
| string/find | 3 | 6 | 2.00x |
| string/repeat | 3 | 6 | 2.00x |
| string/replace | 3 | 6 | 2.00x |
| string/reverse | 3 | 6 | 2.00x |
| string/slice | 3 | 6 | 2.00x |
| string/split | 3 | 7 | 2.33x |
| string/starts_ends | 3 | 185 | 61.66x |
| string/trim_count | 19 | 407 | 21.42x |
| string/upper | 3 | 6 | 2.00x |
| type_annot/annot_check | 3 | 102 | 34.00x |
| type_annot/parametric_type | 3 | 918 | 306.00x |

**Second batch close (2026-10-31, load ~2 window):** P0-2 (the attrs
monotonic bit) plus the MN lazy-promotion batch. vs the first batch close
(same machine, load 2.6): gc_throughput 709->361 (-49% with the bit; -56%
vs the pre-batch 821), slice_copy 1328->696, multi_assign 1229->676,
dict_get_set 1940->1654, list_append_pop 1816->1530, set_member 801->743,
class_instantiate 1142->1038, gc_pause 179->139, parametric_type
912->806 - the lazy form removes the container locks and the O(N) quorum
handshakes from single-coroutine scripts on top of the P0-2 candidacy
skip. No row regressed. P0-1 (a 1-char string cache) was attempted and
REVERTED - the existing VMExec::singleCharCache_ already covers subscript
results (char_at allocates nothing; the flat timing proved it). P0-3
(a lock-free newborn release) was attempted and REVERTED - the erase-on-
release registry invariant is load-bearing (issue: the per-entry probe
cost exploded; the TLS-batch redesign is recorded). A list-literal
discard retention (live 175k on 500k iterations, pre-existing on the
pre-batch build) and the deep_return_forest island-drop family stay open
in the ledger.

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 3 | 30 | 10.00x |
| arithmetic/loop | 3 | 7 | 2.33x |
| builtin/conv_int_str | 36 | 270 | 7.50x |
| builtin/len_attr | 3 | 108 | 36.00x |
| builtin/range_iter | 3 | 39 | 13.00x |
| builtin/type_call | 3 | 204 | 68.00x |
| datastruct/dict_get_set | 110 | 1654 | 15.03x |
| datastruct/list_append_pop | 6 | 1530 | 255.00x |
| datastruct/list_index | 3 | 70 | 23.33x |
| datastruct/set_member | 5 | 743 | 148.60x |
| exception/throw_propagate | 3 | 481 | 160.33x |
| exception/try_catch_hot | 4 | 200 | 50.00x |
| format/fstr_interpolate | 11 | 165 | 15.00x |
| func/closure_capture | 3 | 245 | 81.66x |
| func/default_args | 3 | 112 | 37.33x |
| func/kw_args | 3 | 130 | 43.33x |
| func/recursive_local | 6 | 715 | 119.16x |
| gc/gc_pause | 3 | 139 | 46.33x |
| gc/gc_throughput | 3 | 361 | 120.33x |
| loop/for_array_sum | 3 | 142 | 47.33x |
| loop/for_range_n | 3 | 6 | 2.00x |
| loop/while_simple | 3 | 9 | 3.00x |
| micro/binop_float | 4 | 8 | 2.00x |
| micro/binop_int | 4 | 176 | 44.00x |
| micro/cmp_jump | 4 | 92 | 23.00x |
| micro/len_call | 3 | 95 | 31.66x |
| micro/local_load_store | 3 | 9 | 3.00x |
| micro/str_subscript | 3 | 87 | 29.00x |
| micro/str_truth | 3 | 43 | 14.33x |
| module/import_cache_hit | 3 | 277 | 92.33x |
| oop/class_instantiate | 3 | 1038 | 346.00x |
| oop/inherit_call | 3 | 8 | 2.66x |
| oop/method_dispatch | 3 | 22 | 7.33x |
| oop/mro_call | 3 | 8 | 2.66x |
| recursion/deep | 3 | 90 | 30.00x |
| recursion/fibonacci | 5 | 7 | 1.40x |
| recursion/mutual | 3 | 28 | 9.33x |
| slice/multi_assign | 3 | 676 | 225.33x |
| slice/slice_copy | 3 | 696 | 232.00x |
| slice/slice_step | 17 | 335 | 19.70x |
| string/char_at | 3 | 1631 | 543.66x |
| string/concat | 3 | 6 | 2.00x |
| string/find | 3 | 6 | 2.00x |
| string/repeat | 3 | 6 | 2.00x |
| string/replace | 3 | 6 | 2.00x |
| string/reverse | 3 | 6 | 2.00x |
| string/slice | 3 | 6 | 2.00x |
| string/split | 3 | 7 | 2.33x |
| string/starts_ends | 3 | 183 | 61.00x |
| string/trim_count | 19 | 410 | 21.57x |
| string/upper | 3 | 6 | 2.00x |
| type_annot/annot_check | 4 | 103 | 25.75x |
| type_annot/parametric_type | 3 | 806 | 268.66x |

**Third batch close (2026-11-01, executor-pointer pin + GC pipeline batch):**
P0-A pins the executor pointer across RunCoroSlice and the nested pump
(TLS loads per instruction down from ~13 to member reads: binop_int
-17 percent, char_at -7 percent, dict_get_set -5 percent); P0-C aligns
the dict entries reserve with the index rebuild cadence (dict_get_set
-9 percent, the emplace slow path gone from the profile); P0-B hands
char-subscript results out as borrow slots (char_at -19 percent, the
RC pair gone from the profile). The GC batch: the single-worker pump
loop now consumes barrier requests (the list-literal discard ratchet
207k -> ~1.5k bounded), the candidate-pin claim no longer opens a
flag-clear window (deep_return_forest FAIL_LEAK -> PASS, ~2s,
dropMismatch 0), and the newborn registry became a TLS batch with
flag-arbitrated releases (list_append_pop -7 percent, gc_throughput
-3 percent). All numbers are interleaved A/B (5 rounds per side,
user time) under a concurrently loaded machine; the same-load relative
deltas are the signal. Full-gate rerun pending a quiet machine: the
sibling checkout's watchdog suite was spinning straggler children on
the same host during this session's gate attempts (two wedges at the
same GC-stress point; the straggler-watchdog guard fails under that
load at the session-start baseline too - environmental, not code).

**Final table (2026-11-01, the executor-pin + GC pipeline batch, quiet host):**
vs the second-batch close: char_at 1631->1289, binop_int 176->144,
dict_get_set 1654->1440, slice_copy 696->508, multi_assign 676->570,
list_append_pop 1530->1402, set_member 743->680, gc_throughput
361->334, str_subscript 87->71, conv_int_str 270->205, parametric_type
806->739, class_instantiate 1038->1029. throw_propagate read 492 (a
2 percent wobble at the noise floor; re-measures 0.48-0.49s flat).
Full-suite gate (5 rounds): 1219/1222, 1193/1197, 1192/1196, 265/267,
50/50 - the residual reds are the load-sensitive family (stdout pty
backpressure, fifo wait point, channel select timeout UAF, http
chunkcb corruption in the stress round: all pass in isolation) plus
the straggler-watchdog guard, which no longer fires its dump and is
filed as an open diagnostic face (it reproduces on the quiet host and
at the session-start baseline).

**Gate note (2026-10-31, the MN batch):** the runner matrix grew a
forced-parallel round (AL_CO_MN=2) alongside the default lazy round and
the single-worker round; all five rounds plus SPEC, C++ UTs and
mem_suite ran green except three timing-sensitive tests that pass in
isolation (stdout pty backpressure, fifo wait-point, channel select
timeout UAF) and the forensics guard, which needed its straggler child
pinned to the eager form (the lazy default leaves no workers for the
simulator to stall - fixed in the same batch). exception_churn's
in-gate FAIL_LEAK passed in isolation (the slope heuristic under
multi-round residual memory). The suite round totals: 1220/1222,
1194/1197, 1195/1196, 267/267, 50/50.

**Gate note (same day):** full suite across rounds: default round 1213/1217
(4 failures, all attributed - two watchdog .expected files matched the old
CWD-relative dump name, fixed and the six watchdog tests re-verified green;
gc/mem_suite deep_return_forest FAIL_LEAK is PRE-EXISTING, same signature on
the pre-batch build, filed separately), single-worker 1193/1193, stress
265/265, gc-stress 48/48, SPEC 265/265, C++ UTs 48/48, mem_suite 28/29 (the
one failure is the filed pre-existing case). A dispatchTick per-instruction
batching attempt (O5) measured within layout noise with a possible +2-3% on
two rows and was reverted per the no-measurable-benefit rule.

### Machine 4: 12th Gen Intel Core i7-1260P (windows)

**Environment:** 12C/16T i7-1260P, 15.7Gi RAM, Windows host, Release build
(via build.ps1), run.ps1 suites.

**Date:** 2026-10-21 | **Binary:** output/bin/al.exe

**Context:** first Windows-host entry, captured after the merged upstream
sync (channel-select rendezvous wake, GC threshold cap, deferred-free
O(1) index) and the shared instance-attrs locking series. All correctness
gates PASS. Baseline caveat: the container/object churn rows
(dict_get_set, list_append_pop, char_at, set_member, class_instantiate,
parametric_type, slice rows) carry the allocator-retention family of
reviews/issues/issue_203_string_join_churn_ramp_windows_20261021.md - they
sit 22-29x over the 2026-10-12 M4 rows where the non-churn rows (arithmetic,
micro, oop dispatch, exception) sit at the 4-7.5x machine gap, so the
inflation is the Windows allocator retention, not interpreter overhead.
method_dispatch (57 ms, M4 59-66) and the exception rows land AT M4
parity - the shared-attrs container/global-vars locks on the dispatch
path show no regression signal. Future Windows-side perf work compares
against this table.

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 9 | 125 | 13.89x |
| arithmetic/loop | 9 | 25 | 2.78x |
| builtin/conv_int_str | 44 | 611 | 13.89x |
| builtin/len_attr | 9 | 487 | 54.11x |
| builtin/range_iter | 12 | 179 | 14.92x |
| builtin/type_call | 9 | 860 | 95.56x |
| datastruct/dict_get_set | 335 | 38816 | 115.87x |
| datastruct/list_append_pop | 15 | 24250 | 1616.67x |
| datastruct/list_index | 9 | 362 | 40.22x |
| datastruct/set_member | 16 | 4577 | 286.06x |
| exception/throw_propagate | 9 | 419 | 46.56x |
| exception/try_catch_hot | 10 | 652 | 65.20x |
| format/fstr_interpolate | 22 | 368 | 16.73x |
| func/closure_capture | 9 | 1013 | 112.56x |
| func/default_args | 10 | 506 | 50.60x |
| func/kw_args | 10 | 601 | 60.10x |
| func/recursive_local | 16 | 3146 | 196.63x |
| gc/gc_pause | 14 | 525 | 37.50x |
| gc/gc_throughput | 38 | 1358 | 35.74x |
| loop/for_array_sum | 13 | 761 | 58.54x |
| loop/for_range_n | 9 | 24 | 2.67x |
| loop/while_simple | 9 | 32 | 3.56x |
| micro/binop_float | 10 | 27 | 2.70x |
| micro/binop_int | 10 | 743 | 74.30x |
| micro/cmp_jump | 13 | 368 | 28.31x |
| micro/len_call | 8 | 450 | 56.25x |
| micro/local_load_store | 9 | 28 | 3.11x |
| micro/str_subscript | 9 | 535 | 59.44x |
| micro/str_truth | 9 | 177 | 19.67x |
| module/import_cache_hit | 11 | 1302 | 118.36x |
| oop/class_instantiate | 9 | 2562 | 284.67x |
| oop/inherit_call | 9 | 25 | 2.78x |
| oop/method_dispatch | 11 | 57 | 5.18x |
| oop/mro_call | 9 | 27 | 3.00x |
| recursion/deep | 10 | 380 | 38.00x |
| recursion/fibonacci | 15 | 24 | 1.60x |
| recursion/mutual | 10 | 112 | 11.20x |
| slice/multi_assign | 9 | 1900 | 211.11x |
| slice/slice_copy | 8 | 1623 | 202.88x |
| slice/slice_step | 43 | 1039 | 24.16x |
| string/char_at | 20 | 35969 | 1798.45x |
| string/concat | 9 | 27 | 3.00x |
| string/find | 9 | 27 | 3.00x |
| string/repeat | 10 | 24 | 2.40x |
| string/replace | 9 | 27 | 3.00x |
| string/reverse | 8 | 22 | 2.75x |
| string/slice | 9 | 23 | 2.56x |
| string/split | 10 | 25 | 2.50x |
| string/starts_ends | 13 | 666 | 51.23x |
| string/trim_count | 20 | 1493 | 74.65x |
| string/upper | 12 | 24 | 2.00x |
| type_annot/annot_check | 13 | 461 | 35.46x |
| type_annot/parametric_type | 11 | 7809 | 709.91x |

**Build baseline (2026-11-09):** Phase 1 MSVC build pipeline (MTT, combined
target invocation, `/FS`, http source cleanup).

| Build | Before | After |
|-------|--------|-------|
| Release full | 375.9s | 176.4s |
| Release incremental (no-op) | n/a | 13.2s |
| Debug full | n/a | 118.0s |
| ASan full | n/a | 130.6s |
| `vm_obj` compile span | 77.4s | 38.6s |

MTT runs `jobs=12` with project parallelism 4; the `/MP` fallback and
`-Sequential` isolation modes were verified.

### Machine 3: Apple M4 (macOS)

**Environment:** Apple M4, 24Gi RAM, macOS 26.6.2, clang (Command Line Tools)
**Date:** 2026-11-03 | **Binary:** output/bin/al
**Context:** recorded after the JIT coverage-extension series (Phase-T
semantics locks, [JITSTATS] instrumentation, int()-intrinsic recording,
string-subscript/intern-compare traces with the exit-kind fitness policy,
dict-subscript int-key traces; the exception-transport commit from the
prior session is also in this binary). Full suite 1251/1252 (5 rounds; the
one failure is the pre-existing select-timeout-uaf guard, red at pristine
HEAD). Before/after on the covered shapes (same-machine A/B against the
pre-series commit): micro/binop_int 140 -> 10 ms (14x), string/char_at
1190 -> 204 ms (5.8x), datastruct/dict_get_set 1480 -> 449 ms (3.3x),
micro/str_subscript 60 -> 18 ms (3.3x), micro/cmp_jump 77 -> 25 ms
(3.1x). exception/throw_propagate 471 -> 81 ms and try_catch_hot
165 -> 134 ms carry the prior session's exception-transport work. All
other rows sit within the historical noise band vs the pre-series A/B.

| Benchmark | C(ms) | AL(ms) | AL/C |
|-----------|-------|--------|------|
| arithmetic/heavy | 4 | 7 | 1.75x |
| arithmetic/loop | 4 | 8 | 2.00x |
| builtin/conv_int_str | 37 | 219 | 5.92x |
| builtin/len_attr | 3 | 92 | 30.67x |
| builtin/range_iter | 4 | 8 | 2.00x |
| builtin/type_call | 3 | 178 | 59.33x |
| datastruct/dict_get_set | 111 | 449 | 4.05x |
| datastruct/list_append_pop | 6 | 1409 | 234.83x |
| datastruct/list_index | 3 | 60 | 20.00x |
| datastruct/set_member | 5 | 673 | 134.60x |
| exception/throw_propagate | 3 | 81 | 27.00x |
| exception/try_catch_hot | 4 | 134 | 33.50x |
| format/fstr_interpolate | 12 | 157 | 13.08x |
| func/closure_capture | 3 | 227 | 75.67x |
| func/default_args | 3 | 104 | 34.67x |
| func/kw_args | 4 | 118 | 29.50x |
| func/recursive_local | 7 | 651 | 93.00x |
| gc/gc_pause | 3 | 140 | 46.67x |
| gc/gc_throughput | 3 | 339 | 113.00x |
| loop/for_array_sum | 4 | 131 | 32.75x |
| loop/for_range_n | 3 | 6 | 2.00x |
| loop/while_simple | 3 | 10 | 3.33x |
| micro/binop_float | 4 | 8 | 2.00x |
| micro/binop_int | 4 | 10 | 2.50x |
| micro/cmp_jump | 4 | 25 | 6.25x |
| micro/len_call | 3 | 83 | 27.67x |
| micro/local_load_store | 4 | 9 | 2.25x |
| micro/str_subscript | 4 | 18 | 4.50x |
| micro/str_truth | 3 | 36 | 12.00x |
| module/import_cache_hit | 3 | 260 | 86.67x |
| oop/class_instantiate | 3 | 1022 | 340.67x |
| oop/inherit_call | 3 | 8 | 2.67x |
| oop/method_dispatch | 3 | 22 | 7.33x |
| oop/mro_call | 3 | 9 | 3.00x |
| recursion/deep | 3 | 85 | 28.33x |
| recursion/fibonacci | 5 | 7 | 1.40x |
| recursion/mutual | 3 | 27 | 9.00x |
| slice/multi_assign | 4 | 596 | 149.00x |
| slice/slice_copy | 3 | 577 | 192.33x |
| slice/slice_step | 15 | 311 | 20.73x |
| string/char_at | 4 | 204 | 51.00x |
| string/concat | 3 | 6 | 2.00x |
| string/find | 3 | 6 | 2.00x |
| string/repeat | 4 | 6 | 1.50x |
| string/replace | 3 | 6 | 2.00x |
| string/reverse | 3 | 6 | 2.00x |
| string/slice | 3 | 6 | 2.00x |
| string/split | 3 | 7 | 2.33x |
| string/starts_ends | 3 | 177 | 59.00x |
| string/trim_count | 19 | 390 | 20.53x |
| string/upper | 3 | 6 | 2.00x |
| type_annot/annot_check | 3 | 93 | 31.00x |
| type_annot/parametric_type | 3 | 748 | 249.33x |
