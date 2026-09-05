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
        if result['returncode'] != 0:
            result['verdict'] = 'FAIL_CRASH'
            result['verdict_msg'] = f"Process crashed (return code {result['returncode']})"
        else:
            result['verdict'] = 'PASS'
            result['verdict_msg'] = f"Short process (samples={n}), peak={peak}kB final={final_val}kB"
        return result

    xs = list(range(n))
    ys = [s['VmRSS_kB'] for s in samples]
    while ys and ys[-1] == 0:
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


def monitor(cmd, label='', interval=0.01, output=None):
    proc = subprocess.Popen(
        cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        preexec_fn=os.setsid if os.name == 'posix' else None
    )
    pid = proc.pid
    samples = []
    peak_vmrss = 0
    peak_vmdata = 0

    start = time.monotonic()
    while True:
        ret = proc.poll()
        now = time.monotonic()

        try:
            vmrss, vmdata, vmsize = _get_memory_kb(pid)
        except (FileNotFoundError, ProcessLookupError, OSError):
            if ret is not None:
                break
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

        if ret is not None:
            break
        time.sleep(interval)

    stdout, stderr = proc.communicate(timeout=10)

    result = {
        'label': label,
        'returncode': proc.returncode,
        'samples': samples,
        'peak_vmrss_kb': peak_vmrss,
        'peak_vmdata_kb': peak_vmdata,
        'baseline_vmrss_kb': 0,
        'final_vmrss_kb': 0,
        'duration_ms': 0,
        'gc_events': 0,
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
    parser.add_argument('cmd', nargs=argparse.REMAINDER, help='Command to execute')

    args = parser.parse_args()
    cmd = args.cmd
    if not cmd:
        print('Usage: mem_monitor.py [--label NAME] [--interval SEC] [--output FILE] -- cmd...')
        sys.exit(1)
    if cmd[0] == '--':
        cmd = cmd[1:]

    result = monitor(cmd, label=args.label, interval=args.interval)

    if args.output:
        with open(args.output, 'w') as f:
            json.dump(result, f, indent=2)
        print(f'Results written to {args.output}')
    else:
        print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
