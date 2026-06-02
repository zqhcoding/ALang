#!/usr/bin/env python3
"""Plot memory usage curves for each GC/RC test pattern.

Reads JSON results from mem_suite/results/*.json and generates
a multi-panel figure with one subplot per test, showing VmRSS
over time. Annotates peak, final, growth rate, and verdict.
"""

import json
import os
import sys
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
import matplotlib.ticker as ticker

RESULTS_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "results")

TEST_ORDER = [
    "control", "rc_release", "rc_loop", "rc_string", "rc_nested",
    "gc_cycle_basic", "gc_cycle_self", "gc_cycle_mixed",
    "stress_heavy", "edge",
]

CATEGORY_LABELS = {
    "control":       "Control (baseline)",
    "rc_release":    "RC — one-shot release",
    "rc_loop":       "RC — loop allocate/release",
    "rc_string":     "RC — string intern",
    "rc_nested":     "RC — nested object",
    "gc_cycle_basic": "GC — cycle A↔B",
    "gc_cycle_self":  "GC — self-cycle A→A",
    "gc_cycle_mixed": "GC — mixed cycles",
    "stress_heavy":   "GC — heavy stress",
    "edge":           "Edge cases",
}

def get_color(name):
    if name == "control":
        return "#888888"
    if name.startswith("rc_"):
        return "#2176FF"
    if name.startswith("gc_cycle"):
        return "#FF8C00"
    if name == "stress_heavy":
        return "#E03030"
    if name == "edge":
        return "#33A533"
    return "#666666"


def plot_all(results_dir, output_path):
    tests = []
    for name in TEST_ORDER:
        json_path = os.path.join(results_dir, f"{name}.json")
        if not os.path.exists(json_path):
            continue
        d = json.load(open(json_path))
        tests.append((name, d))

    n = len(tests)
    ncols = 2
    nrows = (n + ncols - 1) // ncols

    fig, axes = plt.subplots(nrows, ncols, figsize=(14, 2.4 * nrows),
                             sharey=False, squeeze=False)

    fig.suptitle("A-Lang RC/GC Memory Verification Suite\n"
                 "VmRSS curves  |  Blue=RC  Orange=GC-cycle  Red=stress  Green=edge  Gray=control",
                 fontsize=13, fontweight='bold', y=1.00)

    for idx, (name, d) in enumerate(tests):
        row, col = idx // ncols, idx % ncols
        ax = axes[row][col]

        samples = d["samples"]
        ts = [s["t_ms"] for s in samples]
        rss = [s["VmRSS_kB"] for s in samples]

        color = get_color(name)
        ax.plot(ts, rss, color=color, linewidth=1.0, alpha=0.85)
        ax.fill_between(ts, rss, alpha=0.08, color=color)

        # Peak annotation — placed below the peak point
        peak = d["peak_vmrss_kb"]
        peak_idx = max(range(len(rss)), key=lambda i: rss[i])
        ax.annotate(f"peak={peak:.0f}kB",
                    xy=(ts[peak_idx], rss[peak_idx]),
                    xytext=(0, -12), textcoords="offset points",
                    fontsize=7, color="#C03030", fontweight='bold',
                    ha='center', va='top')

        # Final annotation — placed below the final point
        final = d["final_vmrss_kb"]
        ax.annotate(f"final={final:.0f}kB",
                    xy=(ts[-1], rss[-1]),
                    xytext=(0, -12), textcoords="offset points",
                    fontsize=7, color="#3060C0", fontweight='bold',
                    ha='right', va='top')

        # Title: name + category label
        verdict = d["verdict"]
        growth = d["growth_kB_per_sample"]
        release = d["release_ratio"]
        badge_color = "#33A533" if verdict == "PASS" else "#E03030"
        cat_label = CATEGORY_LABELS.get(name, name)
        ax.set_title(f"{name}: {cat_label}", fontsize=9.5,
                     fontweight='bold', color=badge_color, loc='left')

        # Stats annotation in top-right corner
        detail = f"verdict={verdict}  growth={growth:.2f} kB/s  release={release:.0%}"
        ax.text(0.98, 0.95, detail, transform=ax.transAxes,
                fontsize=7, ha='right', va='top', color="#444444")

        ax.set_xlabel("time (ms)", fontsize=8)
        ax.set_ylabel("VmRSS (kB)", fontsize=8)
        ax.tick_params(labelsize=7)
        ax.xaxis.set_major_formatter(ticker.ScalarFormatter(useMathText=True))
        ax.xaxis.get_major_formatter().set_powerlimits((3, 4))
        ax.grid(True, alpha=0.2)
        ax.margins(x=0.02, y=0.08)

    # Hide unused subplots
    for idx in range(n, nrows * ncols):
        row, col = idx // ncols, idx % ncols
        axes[row][col].set_visible(False)

    plt.tight_layout(rect=[0, 0, 1, 0.94])
    plt.savefig(output_path, dpi=150, bbox_inches='tight')
    print(f"Saved memory curves to {output_path}")


if __name__ == "__main__":
    results_dir = sys.argv[1] if len(sys.argv) > 1 else RESULTS_DIR
    output_path = sys.argv[2] if len(sys.argv) > 2 else os.path.join(results_dir, "mem_curves.png")
    plot_all(results_dir, output_path)