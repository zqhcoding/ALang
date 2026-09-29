#!/usr/bin/env python3
"""
Memory monitor for ALang GC verification.

Spawns a subprocess, polls its memory usage at regular intervals,
records RSS, computes statistics and verdict at exit.
Supports Linux (/proc/<pid>/status) and Windows (GetProcessMemoryInfo).
"""
import json
import os
import subprocess
import sys
import threading
import time


def parse_status_field(data: str, field: str) -> int:
    for line in data.splitlines():
        if line.startswith(field + ':'):
            return int(line.split()[1])
    return 0


def _get_memory_kb(pid: int):
    if sys.platform == 'linux':
        with open(f'/proc/{pid}/status') as f:
            data = f.read()
            vmrss = parse_status_field(data, 'VmRSS')
            vmdata = parse_status_field(data, 'VmData')
            vmsize = parse_status_field(data, 'VmSize')
            return vmrss, vmdata, vmsize
    elif sys.platform == 'win32':
        import ctypes
        from ctypes import wintypes

        class PROCESS_MEMORY_COUNTERS(ctypes.Structure):
            _fields_ = [
                ('cb', wintypes.DWORD),
                ('PageFaultCount', wintypes.DWORD),
                ('PeakWorkingSetSize', ctypes.c_size_t),
                ('WorkingSetSize', ctypes.c_size_t),
                ('QuotaPeakPagedPoolUsage', ctypes.c_size_t),
                ('QuotaPagedPoolUsage', ctypes.c_size_t),
                ('QuotaPeakNonPagedPoolUsage', ctypes.c_size_t),
                ('QuotaNonPagedPoolUsage', ctypes.c_size_t),
                ('PagefileUsage', ctypes.c_size_t),
                ('PeakPagefileUsage', ctypes.c_size_t),
            ]

        kernel32 = ctypes.windll.kernel32
        psapi = ctypes.windll.psapi

        handle = kernel32.OpenProcess(0x0410, False, pid)
        if not handle:
            raise ProcessLookupError(f"Cannot open process {pid}")
        try:
            counters = PROCESS_MEMORY_COUNTERS()
            counters.cb = ctypes.sizeof(counters)
            if psapi.GetProcessMemoryInfo(handle, ctypes.byref(counters), ctypes.sizeof(counters)):
                wss = counters.WorkingSetSize // 1024
                return wss, 0, 0
            raise OSError("GetProcessMemoryInfo failed")
        finally:
            kernel32.CloseHandle(handle)
    elif sys.platform == 'darwin':
        # macOS has no /proc; query RSS via libproc proc_pidinfo (fast,
        # avoids spawning a subprocess per sample).
        try:
            import ctypes

            class proc_taskinfo(ctypes.Structure):
                _fields_ = [
                    ("pti_virtual_size", ctypes.c_uint64),
                    ("pti_resident_size", ctypes.c_uint64),
                    ("pti_total_user", ctypes.c_uint64),
                    ("pti_total_system", ctypes.c_uint64),
                    ("pti_threads_user", ctypes.c_uint64),
                    ("pti_threads_system", ctypes.c_uint64),
                    ("pti_policy", ctypes.c_int32),
                    ("pti_faults", ctypes.c_int32),
                    ("pti_pageins", ctypes.c_int32),
                    ("pti_cow_faults", ctypes.c_int32),
                    ("pti_messages_sent", ctypes.c_int32),
                    ("pti_messages_received", ctypes.c_int32),
                    ("pti_syscalls_made", ctypes.c_int32),
                    ("pti_syscalls_made_mach", ctypes.c_int32),
                    ("pti_csyscalls_made", ctypes.c_int32),
                    ("pti_csyscalls_made_mach", ctypes.c_int32),
                    ("pti_cpu_time", ctypes.c_uint64),
                    ("pti_cpu_usage", ctypes.c_uint32),
                    ("pti_cpu_usage_main", ctypes.c_uint32),
                    ("pti_phys_footprint", ctypes.c_uint64),
                ]

            libc = ctypes.CDLL("/usr/lib/libproc.dylib")
            proc_pidinfo = libc.proc_pidinfo
            proc_pidinfo.restype = ctypes.c_int
            proc_pidinfo.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_uint64, ctypes.c_void_p, ctypes.c_int]
            ti = proc_taskinfo()
            ret = proc_pidinfo(pid, 4, 0, ctypes.byref(ti), ctypes.sizeof(ti))
            if ret <= 0:
                raise ProcessLookupError(f"Cannot query memory for pid {pid}")
            return ti.pti_resident_size // 1024, 0, 0
        except ProcessLookupError:
            raise
        except OSError:
            raise ProcessLookupError(f"Cannot query memory for pid {pid}")
    return 0, 0, 0


ASAN_ERROR_MARKERS = (
    'ERROR: AddressSanitizer',
    'ERROR: LeakSanitizer',
    'AddressSanitizer:DEADLYSIGNAL',
    'SUMMARY: AddressSanitizer',
)


def find_asan_error(stderr_text: str) -> str:
    """Return the first ASan error report line found in stderr, or ''."""
    for marker in ASAN_ERROR_MARKERS:
        idx = stderr_text.find(marker)
        if idx >= 0:
            end = stderr_text.find('\n', idx)
            return stderr_text[idx:end if end >= 0 else None].strip()
    return ''


def _linear_slope(xs, ys) -> float:
    n = len(xs)
    mx = sum(xs) / n
    my = sum(ys) / n
    num = sum((xs[i] - mx) * (ys[i] - my) for i in range(n))
    den = sum((x - mx) ** 2 for x in xs)
    return num / den if den != 0 else 0.0


def parse_alloc_trace(stderr_text: str):
    """Split ALLOC_TRACE lines (AL_GC_ALLOC_TRACE_MS, emitted by the runtime on
    ASan builds) out of stderr. Returns (samples, remaining_text)."""
    samples = []
    kept = []
    for line in stderr_text.splitlines():
        if line.startswith('ALLOC_TRACE '):
            parts = line.split()
            if len(parts) >= 3:
                try:
                    samples.append({'t_ms': float(parts[1]), 'alloc_bytes': int(parts[2])})
                    continue
                except ValueError:
                    pass
        kept.append(line)
    return samples, '\n'.join(kept)


def apply_asan_verdict(result: dict) -> None:
    """ASan-mode verdict: exit status + ASan reports + GC heap byte slope.

    The RSS-slope leak heuristic is meaningless under an ASan build (the
    allocator quarantines freed chunks and adds redzones, so RSS climbs even
    when every allocation is released). Release runs keep the RSS verdict; ASan
    runs are judged by: process exit status, ASan/LSan runtime error reports,
    and the slope of the GC heap's byte footprint (SlabAllocator::ReservedBytes,
    traced by the runtime as ALLOC_TRACE lines: reserved slab pages + live
    malloc fallback). __sanitizer_get_current_allocated_bytes is NOT usable as
    the signal: the MSVC ASan runtime's counter collapses toward 0 after any
    large free, and mmap'd slab pages are invisible to it on Linux.

    The live-byte check looks for the leak signature: heap bytes still rising
    in the final quarter of the trace (sustained climb through exit). Short
    spans are skipped entirely — VM startup (parse/compile/module init) ramps
    live bytes for the first few hundred ms, and a run shorter than the ramp
    cannot be distinguished from a leak; mid-run workload steps that settle
    back to a plateau are bounded growth, not leaks.
    """
    asan_line = find_asan_error(result.get('stderr_tail', ''))
    alloc = result.get('alloc_samples') or []
    if result['returncode'] != 0:
        if asan_line:
            # ASan/LSan reports abort the process with a non-zero exit code
            # (LSan's default leak exitcode is 23, fatal ASan errors abort),
            # so returncode alone would mislabel a diagnosed sanitizer error
            # as a plain crash. The report marker is the accurate class; the
            # exit code stays as context.
            result['verdict'] = 'FAIL_ASAN'
            result['verdict_msg'] = (
                f"ASan runtime error (exit code {result['returncode']}): {asan_line}"
            )
            return
        result['verdict'] = 'FAIL_CRASH'
        # Fatal VM reports land on stdout (ReportError uses std::cout), e.g.
        # "file:line:col: MemoryError: out of memory" — surface the first
        # report line so the JSON explains the crash.
        detail = ''
        for text in (result.get('stdout_tail', ''), result.get('stderr_tail', '')):
            for line in (text or '').splitlines():
                line = line.strip()
                if line and not line.startswith('ALLOC_TRACE '):
                    detail = line[:160]
                    break
            if detail:
                break
        result['verdict_msg'] = f"Process crashed (return code {result['returncode']})" + (f": {detail}" if detail else "")
        return
    if asan_line:
        result['verdict'] = 'FAIL_ASAN'
        result['verdict_msg'] = f"ASan runtime error: {asan_line}"
        return
    if len(alloc) >= 10:
        ys = [s['alloc_bytes'] for s in alloc]
        ts = [s['t_ms'] for s in alloc]
        peak = max(ys)
        floor = max(512 * 1024, peak * 0.05)
        span_s = (ts[-1] - ts[0]) / 1000.0
        result['alloc_growth_bytes'] = 0
        result['alloc_tail_slope_bytes_per_s'] = 0.0
        if span_s < 2.0:
            result['verdict'] = 'PASS'
            result['verdict_msg'] = (
                f"ASan check: clean exit, no ASan reports (heap-byte slope skipped: "
                f"trace span {round(span_s, 1)}s < 2s, startup ramp dominates)"
            )
            return
        samples_per_s = (len(alloc) - 1) / span_s if span_s > 0 else 0.0
        tail_n = max(3, len(ys) // 4)
        tail_start = len(ys) - tail_n
        tail_ys = ys[tail_start:]
        tail_slope = _linear_slope(list(range(tail_n)), tail_ys)
        tail_growth = ys[-1] - ys[tail_start]
        result['alloc_growth_bytes'] = round(tail_growth)
        result['alloc_tail_slope_bytes_per_s'] = round(tail_slope * samples_per_s, 1)
        if tail_growth > floor and tail_slope > 0:
            result['verdict'] = 'FAIL_LEAK'
            result['verdict_msg'] = (
                f"GC heap bytes growing under ASan at exit: +{round(tail_growth / 1024)}kB over the final "
                f"{tail_n} samples ({round(span_s, 1)}s traced, tail slope {round(tail_slope * samples_per_s / 1024, 1)}kB/s), "
                f"peak heap {round(peak / 1024)}kB, floor {round(floor / 1024)}kB"
            )
        else:
            result['verdict'] = 'PASS'
            result['verdict_msg'] = (
                f"ASan check: clean exit, no ASan reports, GC heap bytes stable "
                f"(tail growth {round(tail_growth / 1024)}kB <= floor {round(floor / 1024)}kB)"
            )
        return
    if alloc:
        result['verdict'] = 'PASS'
        result['verdict_msg'] = (
            f"ASan check: clean exit, no ASan reports (only {len(alloc)} ALLOC_TRACE samples < 10; "
            f"heap-byte slope skipped)"
        )
        return
    result['verdict'] = 'PASS'
    result['verdict_msg'] = 'ASan check: clean exit, no ASan reports (no ALLOC_TRACE samples; AL_GC_ALLOC_TRACE_MS unset or no heap allocations)'


def _tail_mean_drift(ys, frac=0.8, windows=8):
    """Drift of the block-mean RSS level over the final `frac` of samples.

    Splits the tail into `windows` blocks and linearly regresses each block's
    MEAN. Returns the total kB the mean level moved across the tail, or None
    when there are too few samples for the blocks to span multiple GC sawtooth
    cycles. A settled workload has ~0 mean drift; a leak keeps raising the
    whole level until exit.

    Block means (not per-block min/max envelopes) are the leak signal: a
    real leak lifts the floor and the ceiling together, which moves the
    means, while sawtooth phase jitter against fixed block boundaries swings
    the min/max envelopes by megabytes on a heap the GC stats prove is flat.
    """
    tail_n = int(len(ys) * frac)
    tail = ys[tail_n:]
    block = max(20, len(tail) // windows)
    if len(tail) < block * 4:
        return None
    means = []
    for j in range(0, len(tail) - block + 1, block):
        chunk = tail[j:j + block]
        means.append(sum(chunk) / len(chunk))
    if len(means) < 4:
        return None
    idx = list(range(len(means)))

    def drift(v):
        m = sum(idx) / len(idx)
        mv = sum(v) / len(v)
        num = sum((idx[i] - m) * (v[i] - mv) for i in range(len(idx)))
        den = sum((x - m) ** 2 for x in idx)
        return (num / den if den != 0 else 0.0) * (len(v) - 1)

    return drift(means)


def compute_verdict(result: dict) -> dict:
    samples = result.get('samples', [])
    n = len(samples)
    if n < 10:
        peak = result['peak_vmrss_kb']
        final_val = result['final_vmrss_kb']
        release_ratio = final_val / peak if peak > 0 else 1
        # Keep stat fields complete even for short processes — downstream
        # consumers (plot_mem.py) read them unconditionally.
        result['growth_kB_per_sample'] = 0
        result['release_ratio'] = round(release_ratio, 2)
        if result.get('verdict_mode') == 'asan':
            apply_asan_verdict(result)
            return result
        if result['returncode'] != 0:
            result['verdict'] = 'FAIL_CRASH'
            result['verdict_msg'] = f"Process crashed (return code {result['returncode']})"
        else:
            result['verdict'] = 'PASS'
            result['verdict_msg'] = f"Short process (samples={n}), peak={peak}kB final={final_val}kB"
        return result

    if result.get('verdict_mode') == 'rss':
        # Same ramp rule as the ASan mode below: a run shorter than the VM's
        # startup/first-collection ramp cannot be distinguished from a leak.
        # The RSS of a short churn process (e.g. a 100ms alloc/free battery
        # that exits mid-first-GC-cycle) climbs monotonically by design —
        # the slab arena grows until the first sweeps happen. Judging that
        # climb with the steady-state slopes produces false FAIL_LEAKs.
        span_s = (samples[-1]['t_ms'] - samples[0]['t_ms']) / 1000.0
        if span_s < 2.0:
            peak = result['peak_vmrss_kb']
            final_val = result['final_vmrss_kb']
            release_ratio = final_val / peak if peak > 0 else 1
            result['growth_kB_per_sample'] = 0
            result['release_ratio'] = round(release_ratio, 2)
            result['first_half_slope'] = 0
            result['second_half_slope'] = 0
            result['overall_slope'] = 0
            if result['returncode'] != 0:
                result['verdict'] = 'FAIL_CRASH'
                result['verdict_msg'] = f"Process crashed (return code {result['returncode']})"
            else:
                result['verdict'] = 'PASS'
                result['verdict_msg'] = (
                    f"Peak={peak}kB Final={final_val}kB (short process: span {round(span_s, 2)}s < 2s, "
                    f"warmup ramp dominates, RSS slope not judged)"
                )
            return result

    xs = list(range(n))
    ys = [s['VmRSS_kB'] for s in samples]
    # Drop trailing death artifacts: Linux reports 0 kB for a reaped pid and
    # Windows can race an exit between poll and the memory query (~32 kB).
    # A live VM process is always multiple MB, so anything below 256 kB at
    # the tail is not a real sample.
    while ys and ys[-1] < 256:
        ys.pop()
        xs.pop()
    n = len(ys)

    def regression(x_range, y_range):
        m_x = sum(x_range) / len(x_range)
        m_y = sum(y_range) / len(y_range)
        num = sum((x_range[i] - m_x) * (y_range[i] - m_y) for i in range(len(x_range)))
        den = sum((x_range[i] - m_x) ** 2 for i in range(len(x_range)))
        return num / den if den != 0 else 0

    peaks_xs = []
    peaks_ys = []
    for i in range(1, n - 1):
        if ys[i] > ys[i - 1] and ys[i] >= ys[i + 1]:
            peaks_xs.append(i)
            peaks_ys.append(ys[i])

    skip = max(1, n // 10)
    overall_slope = regression(xs[skip:], ys[skip:])

    steady_start = max(1, n // 5)
    half = steady_start + (n - steady_start) // 2
    first_slope = regression(xs[steady_start:half], ys[steady_start:half])
    second_slope = regression(xs[half:], ys[half:])

    sawtooth_stable = False
    if len(peaks_xs) >= 4:
        stable_peaks_ys = peaks_ys[1:]
        if len(stable_peaks_ys) >= 3:
            sp_half = len(stable_peaks_ys) // 2
            first_avg = sum(stable_peaks_ys[:sp_half]) / sp_half
            last_avg = sum(stable_peaks_ys[sp_half:]) / (len(stable_peaks_ys) - sp_half)
            peak_avg = sum(stable_peaks_ys) / len(stable_peaks_ys)
            delta = last_avg - first_avg
            relative_growth = abs(delta) / peak_avg if peak_avg > 0 else 0
            if relative_growth < 0.10:
                sawtooth_stable = True

    baseline = result['baseline_vmrss_kb']
    peak = result['peak_vmrss_kb']
    final_val = result['final_vmrss_kb']
    release_ratio = final_val / peak if peak > 0 else 1

    slope = second_slope if second_slope > 0 else overall_slope

    result['growth_kB_per_sample'] = round(slope, 4)
    result['peak_baseline_ratio'] = round(peak / baseline, 2) if baseline > 0 else 1
    result['release_ratio'] = round(release_ratio, 2)
    result['first_half_slope'] = round(first_slope, 4)
    result['second_half_slope'] = round(second_slope, 4)
    result['overall_slope'] = round(overall_slope, 4)

    if result.get('verdict_mode') == 'asan':
        apply_asan_verdict(result)
        return result

    if result['returncode'] != 0:
        result['verdict'] = 'FAIL_CRASH'
        result['verdict_msg'] = f"Process crashed (return code {result['returncode']})"
    elif sawtooth_stable:
        result['verdict'] = 'PASS'
        result['verdict_msg'] = f"Peak={peak}kB Final={final_val}kB (sawtooth peaks stable, growth={round(slope, 2)}kB/sample)"
    elif second_slope <= 0:
        result['verdict'] = 'PASS'
        result['verdict_msg'] = f"Peak={peak}kB Final={final_val}kB (steady state stable, slope={round(second_slope, 2)}kB/sample)"
    elif first_slope > 0 and second_slope < 0.5 * first_slope:
        result['verdict'] = 'PASS'
        result['verdict_msg'] = f"Peak={peak}kB Final={final_val}kB (growth stabilizing: {round(first_slope, 2)} -> {round(second_slope, 2)}kB/sample)"
    elif first_slope > 0 and second_slope >= 0.5 * first_slope:
        # Absolute-growth noise floor: tiny positive slopes on an otherwise
        # flat plateau (page jitter, one-off allocator arena steps) are not
        # leaks. A real leak in these churn workloads grows by megabytes over
        # the run, far above the floor; measured false positives stay <150kB.
        early_steady = sum(ys[steady_start:steady_start + 10]) / max(len(ys[steady_start:steady_start + 10]), 1)
        late_steady = sum(ys[-10:]) / 10
        noise_floor_kb = max(512.0, peak * 0.02)
        if late_steady - early_steady < noise_floor_kb:
            result['verdict'] = 'PASS'
            result['verdict_msg'] = f"Peak={peak}kB Final={final_val}kB (flat plateau: total growth {round(late_steady - early_steady)}kB below noise floor {round(noise_floor_kb)}kB)"
        elif final_val < peak * 0.01 or final_val == 0:
            # "All released at exit" only excuses above-noise growth when the
            # process had actually settled on a plateau before exiting. If RSS
            # was still climbing in the final stretch, the release is just
            # process death — a long-running host (REPL/server) would OOM
            # instead of exiting. That is the leak signature this suite must
            # catch (e.g. a long-lived container growing under per-iteration
            # json churn): peak/baseline explodes while every live sample
            # keeps rising until the process ends.
            tail_start = max(steady_start, int(n * 0.8))
            tail_slope = regression(xs[tail_start:], ys[tail_start:]) if n - tail_start >= 3 else 0.0
            tail_growth = ys[-1] - ys[tail_start] if n > tail_start else 0
            if tail_slope > 0 and tail_growth > noise_floor_kb:
                result['verdict'] = 'FAIL_LEAK'
                result['verdict_msg'] = (
                    f"Peak={peak}kB still growing at exit: tail slope {round(tail_slope, 2)}kB/sample, "
                    f"+{round(tail_growth)}kB over final {n - tail_start} live samples — "
                    f"unbounded growth released only by process death"
                )
            else:
                result['verdict'] = 'PASS'
                result['verdict_msg'] = f"Peak={peak}kB Final={final_val}kB (constant arena growth, all released at exit)"
        else:
            # Two-phase workloads (grow a container, then churn over the
            # settled container) fail the slopes above by design: the growth
            # half drags every window that touches it. The run's own tail is
            # the leak discriminator — a settled workload keeps the block-mean
            # level flat (mean drift ~0 over the final 20% of samples), while
            # a real leak keeps raising the level until exit. Block means, not
            # min/max envelopes: sawtooth phase jitter against fixed block
            # boundaries swings envelopes by megabytes even when the heap the
            # GC stats prove is flat. Threshold: 4x the noise floor (and never
            # below 5% of the peak) stays far under the hundreds-of-MB a live
            # leak drifts in the same window, while tolerating GC-timing
            # jitter between blocks.
            tail_drift = _tail_mean_drift(ys)
            drift_limit_kb = max(noise_floor_kb * 4, peak * 0.05)
            if tail_drift is not None and tail_drift <= drift_limit_kb:
                result['verdict'] = 'PASS'
                result['verdict_msg'] = (
                    f"Peak={peak}kB Final={final_val}kB (growth settled before exit: "
                    f"tail mean drift {round(tail_drift / 1024, 1)}MB <= limit {round(drift_limit_kb / 1024, 1)}MB)"
                )
            else:
                result['verdict'] = 'FAIL_LEAK'
                result['verdict_msg'] = f"Memory growing steadily: {round(first_slope, 2)} -> {round(second_slope, 2)}kB/sample (not stabilizing, {round(final_val)}kB not released)"
    elif overall_slope < 0:
        result['verdict'] = 'PASS'
        result['verdict_msg'] = f"Peak={peak}kB Final={final_val}kB Growth={round(overall_slope, 2)}kB/sample"
    else:
        early_steady = sum(ys[steady_start:steady_start + 10]) / 10
        late_steady = sum(ys[-10:]) / 10
        if late_steady < early_steady * 1.5:
            result['verdict'] = 'PASS'
            result['verdict_msg'] = f"Peak={peak}kB Final={final_val}kB (early={round(early_steady)}kB late={round(late_steady)}kB, growth plateau)"
        else:
            result['verdict'] = 'FAIL_LEAK'
            result['verdict_msg'] = f"Memory growing: early={round(early_steady)}kB late={round(late_steady)}kB (continuous growth)"

    return result


def monitor(cmd, label='', interval=0.01, output=None, verdict_mode='rss'):
    proc = subprocess.Popen(
        cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        # Pin the child's stdin: the monitored programs never read it, and
        # inheriting a redirected/closed stdin from automation hosts would
        # make behavior depend on the caller's context.
        stdin=subprocess.DEVNULL,
        preexec_fn=os.setsid if os.name == 'posix' else None
    )
    pid = proc.pid
    samples = []
    peak_vmrss = 0
    peak_vmdata = 0

    # Drain the child's pipes concurrently with sampling. Without this, a
    # chatty child (e.g. AL_GC_ALLOC_TRACE_MS trace lines on stderr) fills the
    # OS pipe buffer and blocks forever on write while this loop only polls —
    # a classic Popen deadlock; communicate() runs too late (after exit).
    stdout_chunks = []
    stderr_chunks = []

    def drain_pipe(pipe, sink):
        try:
            for chunk in iter(lambda: pipe.read(4096), b''):
                sink.append(chunk)
        except (OSError, ValueError):
            pass

    readers = [
        threading.Thread(target=drain_pipe, args=(proc.stdout, stdout_chunks), daemon=True),
        threading.Thread(target=drain_pipe, args=(proc.stderr, stderr_chunks), daemon=True),
    ]
    for r in readers:
        r.start()

    start = time.monotonic()
    while True:
        ret = proc.poll()
        # Exit first: sampling a process that already died yields an artifact
        # reading (Windows OpenProcess succeeds on a terminated pid and
        # reports a ~32kB working set), which poisons the tail statistics the
        # verdict regresses on.
        if ret is not None:
            break
        now = time.monotonic()

        try:
            vmrss, vmdata, vmsize = _get_memory_kb(pid)
        except (FileNotFoundError, ProcessLookupError, OSError):
            time.sleep(interval)
            continue

        peak_vmrss = max(peak_vmrss, vmrss)
        peak_vmdata = max(peak_vmdata, vmdata)
        samples.append({
            't_ms': round((now - start) * 1000, 1),
            'VmRSS_kB': vmrss,
            'VmData_kB': vmdata,
            'VmSize_kB': vmsize,
        })

        time.sleep(interval)

    try:
        proc.wait(timeout=30)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait(timeout=10)
    for r in readers:
        r.join(timeout=10)
    stderr = b''.join(stderr_chunks)
    stderr_text = stderr.decode('utf-8', 'replace') if isinstance(stderr, bytes) else (stderr or '')
    alloc_samples, stderr_text = parse_alloc_trace(stderr_text)
    stdout = b''.join(stdout_chunks)
    stdout_text = stdout.decode('utf-8', 'replace') if isinstance(stdout, bytes) else (stdout or '')

    result = {
        'label': label,
        'returncode': proc.returncode,
        'verdict_mode': verdict_mode,
        'samples': samples,
        'peak_vmrss_kb': peak_vmrss,
        'peak_vmdata_kb': peak_vmdata,
        'baseline_vmrss_kb': 0,
        'final_vmrss_kb': 0,
        'duration_ms': 0,
        'gc_events': 0,
        'alloc_samples': alloc_samples,
        # ASan error reports land on stderr; keep a bounded extract in the
        # JSON so the verdict stays recomputable from disk (run.sh delegates
        # back into compute_verdict). stdout is kept too: fatal VM reports
        # (ReportError -> std::cout, e.g. MemoryError) land there, and the
        # FAIL_CRASH verdict quotes them.
        'stderr_tail': stderr_text[-8000:],
        'stdout_tail': stdout_text[-2000:],
    }

    if len(samples):
        baseline = sum(s['VmRSS_kB'] for s in samples[:5]) / max(len(samples[:5]), 1)
        final_n = min(5, len(samples))
        final_val = sum(s['VmRSS_kB'] for s in samples[-final_n:]) / final_n

        gc_events = 0
        for i in range(5, len(samples)):
            window = samples[i - 5:i]
            prev_avg = sum(s['VmRSS_kB'] for s in window[:5]) / max(len(window[:5]), 1)
            cur = samples[i]['VmRSS_kB']
            if prev_avg > 0 and prev_avg - cur > prev_avg * 0.20:
                gc_events += 1

        duration = samples[-1]['t_ms'] - samples[0]['t_ms'] if len(samples) > 1 else 0
        result['baseline_vmrss_kb'] = round(baseline, 1)
        result['final_vmrss_kb'] = round(final_val, 1)
        result['duration_ms'] = round(duration, 1)
        result['gc_events'] = gc_events

    result = compute_verdict(result)
    return result


def main():
    import argparse

    parser = argparse.ArgumentParser(description='ALang memory monitor')
    parser.add_argument('--label', default='', help='Test label')
    parser.add_argument('--interval', type=float, default=0.01, help='Sampling interval (seconds)')
    parser.add_argument('--output', default='', help='Output JSON file (stdout if empty)')
    parser.add_argument('--verdict-mode', choices=['rss', 'asan'], default='rss',
                        help='rss: slope-based leak verdict (Release builds); '
                             'asan: exit status + ASan error reports (ASan builds, RSS slope is an allocator artifact)')
    parser.add_argument('cmd', nargs=argparse.REMAINDER, help='Command to execute')

    args = parser.parse_args()
    cmd = args.cmd
    if not cmd:
        print('Usage: mem_monitor.py [--label NAME] [--interval SEC] [--output FILE] -- cmd...')
        sys.exit(1)
    if cmd[0] == '--':
        cmd = cmd[1:]

    result = monitor(cmd, label=args.label, interval=args.interval, verdict_mode=args.verdict_mode)

    if args.output:
        with open(args.output, 'w') as f:
            json.dump(result, f, indent=2)
        print(f'Results written to {args.output}')
    else:
        print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
