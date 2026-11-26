# Agent Reference: JIT Trace Recorder Notes

Findings recorded during the M-4 investigation. Read this page before touching the JIT
trace recorder (lang/c/vm TraceRecorder / IR recording), the inliner, or
side-exit resume points. Each item below is an invariant. Violating one reintroduces
recorded traces that carry corrupted state.

## JIT Trace Recorder Notes (recorded during the M-4 investigation)

- `TraceRecorder::currentPc_` equals the bytecode pc of the instruction being recorded,
  plus one. The dispatch loop pre-increments `frame_->pc` (`frame_->pc = ip_ - instsBase`
  after `++ip_`) before `RecordInstruction` runs, so `currentPc_ - 1` is the pc of the
  guarded instruction itself, and `currentPc_` is its fall-through. Misreading this caused
  an off-by-one resume during the M-4 fix: the first instruction of the taken branch was
  silently skipped.
- The interpreter's operand stack stays at the loop-head depth for the entire compiled
  run, because a compiled trace receives only `vars` + `Frame`. A side-exit resume pc is
  sound only under two conditions. First, the bytecode model's stack depth at that point
  must equal the loop-head depth; a deeper position pops values that were never pushed.
  Second, nothing between the resume pc and the guard may re-execute a statement the
  compiled trace already committed; a replayed store or fallback call silently corrupts
  state. This was observed once: an accumulator was incremented once per deopt on top of
  the compiled execution. New guards in the loop body must route through
  `TraceRecorder::SafeResumePc()`, never a hand-picked `currentPc_-1` or `startPc_`.
- The result of a fallback call (`IR_CALL_METHOD_RUNTIME`) is a raw IR_VOID slot, because
  the result's runtime type is unknowable at record time. The raw bits flow soundly
  through stores (the IR_VOID branch of `CompileStoreLocal`); arithmetic, compare, and
  attribute-store consumers abort recording at their type checks instead. Never assign a
  recorded type to a fallback result (IR_INT plus a tag guard): if the runtime type flips,
  the guard fails on every iteration, which turns into a deopt and loop-head replay per
  iteration.
- The two dispatch paths handle recorder hooks differently. Hot instructions have inline
  `do_hot_*` copies inside `RunCoroSlice`, while cold instructions go through
  `dispatch_table` to the full handlers. A recorder hook placed only in a cold handler
  produces behavior that depends on the instruction shape. The taken-branch abort hook in
  `COMPARE_JUMP_INST` once permanently marked every loop untraceable whose recorded
  iteration took a non-fused compare (stack operands), while loops using fused compares
  (the hot copies, which have no hook) traced fine. Place recorder hooks in the dispatch
  loop before dispatch, or inside `RecordInstruction`.
- Tracing is selective, so a test must assert that a loop actually traced instead of
  assuming it. Module-frame loops never trace (the gate from b0f21b8). Direct
  local-attribute loads abort recording (the caller bytecode has no flat-attribute
  mapping). Method calls with a stack receiver are not on the whitelist. Fallback results
  consumed by arithmetic or comparisons abort recording. A module-level test that claims
  "fully traced E2E" can silently degrade to interpreter-only execution; that is how
  `test_float_attr_box_guard` and `test_jit_dump_output` went stale undetected. Mark
  trace-coverage tests with a `<test>.al.jitdump` marker: the harness then adds a
  `--jit-dump` run, and the "Trace IR" pattern in the `.expected` file must match.
- When debugging trace coverage, start with the logs. `TraceRecorder::Abort` logs the
  abort reason, loop key, and positions at error level, and `--jit-dump` adds IR dumps,
  though dumps are only printed for traces that actually compile; module-level loops
  print nothing. If the logs are not enough, use lldb as the fallback: set breakpoints on
  `TraceRecorder::Abort` and `VM::HandleJitSideExit`, and read the arguments from
  registers (x0=this, x1=codeIndex, x2=resume pc, x3=exitId).
