#!/usr/bin/env python3
"""
Memory monitor for A-Lang GC verification.

Forks a subprocess, polls /proc/<pid>/status at regular intervals,
records VmRSS and VmData, computes statistics at exit.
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
            with open(f'/proc/{pid}/status') as f:
                data = f.read()
                vmrss = parse_status_field(data, 'VmRSS')
                vmdata = parse_status_field(data, 'VmData')
                vmsize = parse_status_field(data, 'VmSize')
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

    if len(samples) == 0:
        return {
            'label': label,
            'returncode': proc.returncode,
            'samples': [],
            'peak_vmrss_kb': peak_vmrss,
            'peak_vmdata_kb': peak_vmdata,
            'baseline_vmrss_kb': 0,
            'final_vmrss_kb': 0,
            'duration_ms': 0,
            'gc_events': 0,
        }

    baseline = sum(s['VmRSS_kB'] for s in samples[:5]) / max(len(samples[:5]), 1)
    final_n = min(5, len(samples))
    final_val = sum(s['VmRSS_kB'] for s in samples[-final_n:]) / final_n

    # Detect GC events: VmRSS drop > 20% within window of 5 samples
    gc_events = 0
    for i in range(5, len(samples)):
        prev_avg = sum(samples[i - 5]['VmRSS_kB'] for s in samples[i - 5:i]) / 5
        cur = samples[i]['VmRSS_kB']
        if prev_avg > 0 and prev_avg - cur > prev_avg * 0.20:
            gc_events += 1

    duration = samples[-1]['t_ms'] - samples[0]['t_ms'] if len(samples) > 1 else 0

    return {
        'label': label,
        'returncode': proc.returncode,
        'samples': samples,
        'peak_vmrss_kb': peak_vmrss,
        'peak_vmdata_kb': peak_vmdata,
        'baseline_vmrss_kb': round(baseline, 1),
        'final_vmrss_kb': round(final_val, 1),
        'duration_ms': round(duration, 1),
        'gc_events': gc_events,
    }


def main():
    import argparse

    parser = argparse.ArgumentParser(description='A-Lang memory monitor')
    parser.add_argument('--label', default='', help='Test label')
    parser.add_argument('--interval', type=float, default=0.01, help='Sampling interval (seconds)')
    parser.add_argument('--output', default='', help='Output JSON file (stdout if empty)')
    parser.add_argument('cmd', nargs=argparse.REMAINDER, help='Command to execute')

    args = parser.parse_args()
    cmd = args.cmd
    if not cmd:
        print('Usage: mem_monitor.py [--label NAME] [--interval SEC] [--output FILE] -- cmd...')
        sys.exit(1)
    # Strip leading '--' if argparse left it in (happens with REMAINDER + explicit --)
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
