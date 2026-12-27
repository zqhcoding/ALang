#!al
# Memory monitor for ALang GC verification.
#
# Spawns the workload under a pty, polls its RSS via sys.processMemory(pid)
# at a fixed interval, records samples, captures output, and computes the
# statistics and verdict at exit. The pty merges the child's stdout/stderr
# into one stream; that merged stream feeds the ASan/LSan report scan
# (stderr_tail field) and the runtime trace extraction (ALLOC_TRACE
# checkpoints plus the per-round [GCSTATS]/[GCROUND] census lines).
#
# CLI: al mem_monitor.al -- [--label NAME] [--interval SEC] [--output FILE]
#                           [--verdict-mode rss|asan] [--budget SEC]
#                           [-- cmd args...]
#      al mem_monitor.al -- --recompute FILE
#
# --budget kills the child at the wall-clock deadline and records FAIL_BUDGET
# so a stuck or pathologically slow case fails the gate fast instead of
# blocking the whole suite run (the runners pass a per-case budget).
#
# The verdict heuristic is the single source of truth shared with run.sh
# (recompute mode) and run.ps1; plot_mem.py reads the JSON it writes.

import fs
import json
import os
import pty
import sys
import time

ASAN_ERROR_MARKERS = [
    "ERROR: AddressSanitizer",
    "ERROR: LeakSanitizer",
    "AddressSanitizer:DEADLYSIGNAL",
    "SUMMARY: AddressSanitizer"
]

# Display rounding (Python round() substitute; half-away-from-zero is close
# enough for the message and JSON stat fields, which are informational).
function RoundN(x, n) {
    scale = 1
    i = 0
    while i < n {
        scale = scale * 10
        i += 1
    }
    v = x * scale
    if v >= 0 {
        v = int(v + 0.5)
    } else {
        v = int(v - 0.5)
    }
    return v / scale
}

function MaxI(a, b) {
    if a > b {
        return a
    }
    return b
}

# Python dict.get(key, fallback) equivalent: a missing key throws on read,
# so wrap the subscript in try/catch and return the fallback instead.
function GetOr(d, key, fallback) {
    v = fallback
    try {
        v = d[key]
    } catch e {
        v = fallback
    }
    return v
}

# First ASan/LSan report line found in the stream, or "".
function FindAsanError(text) {
    for marker : ASAN_ERROR_MARKERS {
        idx = text.find(marker)
        if idx >= 0 {
            end = text.find("\n", idx)
            if end < 0 {
                end = text.len
            }
            return text.slice(idx, end).trim()
        }
    }
    return ""
}

# First non-empty, non-diagnostic output line (crash reports, VM fatal
# errors); "" when the child produced none. Bracket-prefixed lines are the
# runtime's own diagnostic emitters ([GCSTATS]/[GCROUND]/[SLABLIVE]/...).
function FirstReportLine(text) {
    for line : text.split("\n") {
        line = line.trim()
        if line != "" && !line.startsWith("ALLOC_TRACE ") && !line.startsWith("[") {
            if line.len > 160 {
                return line.slice(0, 160)
            }
            return line
        }
    }
    return ""
}

# Split diagnostic lines out of the merged output:
#   - "ALLOC_TRACE <ms> <bytes> <live>" (AL_GC_ALLOC_TRACE_MS, ASan builds):
#     mid-cycle samples; the live count rides the candidate-pin batch
#     between rounds, so the series is a sawtooth.
#   - "[GCSTATS] live=N ..." (AL_GC_STATS): one per reclaim round, AFTER the
#     round's pin release - the post-round working set, sawtooth-free.
#   - "[GCROUND] ... census=a/b ..." (AL_GC_STATS): the round's root-census
#     ledger (named math-dead anchors / objects the census saved).
# Returns {samples, round_live, census_rounds, census_saved_rounds,
# census_saved_objects, rest}. Extracted lines stay out of `rest` so the
# ASan scan and crash-detail lookup read real report lines, not stats noise.
function ParseTraces(text) {
    samples = []
    roundLive = []
    censusRounds = 0
    censusSavedRounds = 0
    censusSavedObjects = 0
    kept = []
    for line : text.split("\n") {
        if line.startsWith("ALLOC_TRACE ") {
            parts = line.split(" ")
            if parts.len >= 3 {
                ok = true
                tMs = 0.0
                allocBytes = 0
                liveCount = -1
                try {
                    tMs = float(parts[1])
                    allocBytes = int(parts[2])
                    if parts.len >= 4 {
                        liveCount = int(parts[3])
                    }
                } catch e {
                    ok = false
                }
                if ok {
                    samples.push({"t_ms": tMs, "alloc_bytes": allocBytes, "live": liveCount})
                    continue
                }
            }
        } else if line.startsWith("[GCSTATS] ") {
            # live= is the first field after the marker.
            idx = line.find("live=")
            if idx >= 0 {
                rest = line.slice(idx + 5)
                end = rest.find(" ")
                if end < 0 {
                    end = rest.len
                }
                v = -1
                try {
                    v = int(rest.slice(0, end))
                } catch e {
                    v = -1
                }
                if v >= 0 {
                    roundLive.push(v)
                    continue
                }
            }
        } else if line.startsWith("[GCROUND] ") {
            idx = line.find("census=")
            if idx >= 0 {
                rest = line.slice(idx + 7)
                slash = rest.find("/")
                if slash > 0 {
                    end = rest.find(" ")
                    if end < 0 {
                        end = rest.len
                    }
                    named = -1
                    saved = -1
                    try {
                        named = int(rest.slice(0, slash))
                        saved = int(rest.slice(slash + 1, end))
                    } catch e {
                        named = -1
                        saved = -1
                    }
                    if named >= 0 && saved >= 0 {
                        censusRounds += 1
                        if saved > 0 {
                            censusSavedRounds += 1
                            censusSavedObjects += saved
                        }
                        continue
                    }
                }
            }
        }
        kept.push(line)
    }
    return {
        "samples": samples,
        "round_live": roundLive,
        "census_rounds": censusRounds,
        "census_saved_rounds": censusSavedRounds,
        "census_saved_objects": censusSavedObjects,
        "rest": kept.join("\n")
    }
}

function LinearSlope(xs, ys) {
    n = xs.len
    mx = 0.0
    my = 0.0
    i = 0
    while i < n {
        mx += xs[i]
        my += ys[i]
        i += 1
    }
    mx = mx / n
    my = my / n
    num = 0.0
    den = 0.0
    i = 0
    while i < n {
        num += (xs[i] - mx) * (ys[i] - my)
        den += (xs[i] - mx) * (xs[i] - mx)
        i += 1
    }
    if den != 0 {
        return num / den
    }
    return 0.0
}

# Slope of y over its own indices (x = 0..n-1). Matches the Python
# regression over range indices: x-mean is the index mean (n-1)/2,
# y-mean the ys mean.
function Regression(ys) {
    n = ys.len
    mx = (n - 1) / 2.0
    my = 0.0
    i = 0
    while i < n {
        my += ys[i]
        i += 1
    }
    my = my / n
    num = 0.0
    den = 0.0
    i = 0
    while i < n {
        num += (i - mx) * (ys[i] - my)
        den += (i - mx) * (i - mx)
        i += 1
    }
    if den != 0 {
        return num / den
    }
    return 0.0
}

# Drift of the block-mean RSS level over the final `frac` of samples.
#
# Splits the tail into `windows` blocks and linearly regresses each block's
# MEAN. Returns the total kB the mean level moved across the tail, or void
# when there are too few samples for the blocks to span multiple GC sawtooth
# cycles. A settled workload has ~0 mean drift; a leak keeps raising the
# whole level until exit. Block means (not per-block min/max envelopes) are
# the leak signal: a real leak lifts the floor and the ceiling together,
# which moves the means, while sawtooth phase jitter against fixed block
# boundaries swings the min/max envelopes by megabytes on a heap the GC
# stats prove is flat.
function TailMeanDrift(ys, frac = 0.8, windows = 8) {
    tailN = int(ys.len * frac)
    tail = ys.slice(tailN)
    block = MaxI(20, int(tail.len / windows))
    if tail.len < block * 4 {
        return void
    }
    means = []
    j = 0
    while j + block <= tail.len {
        chunk = tail.slice(j, j + block)
        s = 0.0
        for v : chunk {
            s += v
        }
        means.push(s / chunk.len)
        j += block
    }
    if means.len < 4 {
        return void
    }
    # Total kB the mean level moved across the tail (regression slope times
    # the index span).
    slope = Regression(means)
    return slope * (means.len - 1)
}

# Census-saved annotation: a nonzero censusSaved ledger means the root
# anchor overruled the trial-deletion math (math-dead objects named by a
# live root are retained by design). Persistent nonzero counts are
# live-anchor accounting drift - surfaced as a note, not a verdict.
function BuildCensusNote(result) {
    savedRounds = GetOr(result, "census_saved_rounds", 0)
    if savedRounds <= 0 {
        return ""
    }
    savedObjects = GetOr(result, "census_saved_objects", 0)
    rounds = GetOr(result, "census_rounds", 0)
    return %", census saved {savedObjects} objects in {savedRounds}/{rounds} rounds (math/root divergence, retained by design)"
}

# Round-end live envelope judgment (the cycle-aware primary signal).
#
# [GCSTATS] samples the object census once per reclaim round, AFTER the
# round's candidate-pin release, so the series is the post-round working
# set - unlike the mid-cycle ALLOC_TRACE live, which rides the candidate
# pin batch between rounds (bounded by the round cadence, released at
# every round tail) and sawtooths with the workload's purple rate.
#
# Cycle-mode breathing therefore cannot lift the ROUND-END envelope: the
# pin backlog is one round window deep (a fixed amplitude per phase), and
# phase transitions return the level. The leak test on this series is
# running-max novelty (see below) - a leak keeps making new post-round
# highs to the very end, while bounded workloads revisit or stay under
# their prior range. Returns false (and leaves the verdict untouched)
# when the run has too few rounds or too short a span - the caller falls
# back to the ALLOC_TRACE analysis.
function ApplyRoundLiveEnvelope(result) {
    roundLive = GetOr(result, "round_live_samples", [])
    n = roundLive.len
    if n < 10 {
        return false
    }
    spanMs = GetOr(result, "duration_ms", 0)
    if spanMs > 0 && spanMs < 2000 {
        return false
    }
    half = int(n / 2)
    headMax = roundLive[0]
    i = 1
    while i < half {
        if roundLive[i] > headMax {
            headMax = roundLive[i]
        }
        i += 1
    }
    tailMin = roundLive[half]
    peak = headMax
    i = half
    while i < n {
        if roundLive[i] < tailMin {
            tailMin = roundLive[i]
        }
        if roundLive[i] > peak {
            peak = roundLive[i]
        }
        i += 1
    }
    result["round_live_head_max"] = headMax
    result["round_live_tail_min"] = tailMin
    result["round_live_final"] = roundLive[n - 1]
    result["round_live_peak"] = peak
    # The leak test on this series is RUNNING-MAX NOVELTY, not a level
    # comparison: a leak keeps making new post-round highs to the very end,
    # while bounded workloads (flat plateaus, phase steps up AND back,
    # round-cadence breathing) revisit or stay under their prior range. One
    # novel round is a phase transition; the LAST THREE rounds must all be
    # consecutive new highs (beyond max(64, max/64) noise margin) to fail.
    # Level tests (tail-min vs head-max) misjudge stepped plateaus - a
    # workload's final phase may legitimately sit above every earlier phase.
    novelStreak = 0
    runningMax = roundLive[0]
    i = 1
    while i < n {
        margin = runningMax / 64
        if margin < 64 {
            margin = 64
        }
        if roundLive[i] > runningMax + margin {
            novelStreak += 1
        } else {
            novelStreak = 0
        }
        if roundLive[i] > runningMax {
            runningMax = roundLive[i]
        }
        i += 1
    }
    result["round_live_novel_highs_tail"] = novelStreak
    censusNote = BuildCensusNote(result)
    if novelStreak >= 3 {
        result["verdict"] = "FAIL_LEAK"
        result["verdict_msg"] = %"GC round-end live climbing at exit: the last {novelStreak} of {n} reclaim rounds each set a new post-round high (running max {runningMax}, final {roundLive[n - 1]}, peak {peak}) - monotone working-set growth released only by process death{censusNote}"
    } else {
        result["verdict"] = "PASS"
        result["verdict_msg"] = %"ASan check: clean exit, no ASan reports, round-end live envelope bounded (head max {headMax}, tail min {tailMin}, final {roundLive[n - 1]}, peak {peak} over {n} rounds; within-phase oscillation is the round-cadence backlog){censusNote}"
    }
    return true
}

# ASan-mode verdict: exit status + ASan reports + GC heap byte slope.
#
# The RSS-slope leak heuristic is meaningless under an ASan build (the
# allocator quarantines freed chunks and adds redzones, so RSS climbs even
# when every allocation is released). Release runs keep the RSS verdict; ASan
# runs are judged by: process exit status, ASan/LSan runtime error reports,
# and the GC heap's object census. __sanitizer_get_current_allocated_bytes is
# NOT usable as the signal: the MSVC ASan runtime's counter collapses toward 0
# after any large free, and mmap'd slab pages are invisible to it on Linux.
#
# The census is read at two cadences. Primary: the round-end envelope
# ([GCSTATS], one sample per reclaim round, post-pin-release - see
# ApplyRoundLiveEnvelope). Fallback for stats-less runs and short spans: the
# mid-cycle ALLOC_TRACE live floor and its dip trend. Short spans are skipped
# entirely - VM startup (parse/compile/module init) ramps live bytes for the
# first few hundred ms, and a run shorter than the ramp cannot be
# distinguished from a leak; mid-run workload steps that settle back to a
# plateau are bounded growth, not leaks.
function ApplyAsanVerdict(result) {
    asanLine = FindAsanError(GetOr(result, "stderr_tail", ""))
    alloc = GetOr(result, "alloc_samples", [])
    if result.returncode != 0 {
        if asanLine != "" {
            # ASan/LSan reports abort the process with a non-zero exit code
            # (LSan's default leak exitcode is 23, fatal ASan errors abort),
            # so returncode alone would mislabel a diagnosed sanitizer error
            # as a plain crash. The report marker is the accurate class; the
            # exit code stays as context.
            result["verdict"] = "FAIL_ASAN"
            result["verdict_msg"] = %"ASan runtime error (exit code {result.returncode}): {asanLine}"
            return
        }
        result["verdict"] = "FAIL_CRASH"
        # Fatal VM reports land on stdout (ReportError uses std::cout), e.g.
        # "file:line:col: MemoryError: out of memory" - surface the first
        # report line so the JSON explains the crash.
        detail = FirstReportLine(GetOr(result, "stderr_tail", ""))
        if detail != "" {
            result["verdict_msg"] = %"Process crashed (return code {result.returncode}): {detail}"
        } else {
            result["verdict_msg"] = %"Process crashed (return code {result.returncode})"
        }
        return
    }
    if asanLine != "" {
        result["verdict"] = "FAIL_ASAN"
        result["verdict_msg"] = %"ASan runtime error: {asanLine}"
        return
    }
    # Cycle-aware primary signal: the post-round census envelope (when the
    # run fired enough reclaim rounds). Falls through to the ALLOC_TRACE
    # analysis for stats-less runs and short spans.
    if ApplyRoundLiveEnvelope(result) {
        return
    }
    if alloc.len >= 10 {
        ys = []
        ts = []
        for s : alloc {
            ys.push(s.alloc_bytes)
            ts.push(s.t_ms)
        }
        peak = 0
        for v : ys {
            if v > peak {
                peak = v
            }
        }
        floor = MaxI(512 * 1024, peak * 0.05)
        spanS = (ts[ts.len - 1] - ts[0]) / 1000.0
        result["alloc_growth_bytes"] = 0
        result["alloc_tail_slope_bytes_per_s"] = 0.0
        if spanS < 2.0 {
            result["verdict"] = "PASS"
            result["verdict_msg"] = %"ASan check: clean exit, no ASan reports (heap-byte slope skipped: trace span {RoundN(spanS, 1)}s < 2s, startup ramp dominates)"
            AnnotateRoundCensus(result)
            return
        }
        samplesPerS = (alloc.len - 1) / spanS
        tailN = MaxI(3, int(ys.len / 4))
        tailStart = ys.len - tailN
        tailYs = ys.slice(tailStart)
        tailSlope = LinearSlope(RangeList(tailN), tailYs)
        tailGrowth = ys[ys.len - 1] - ys[tailStart]
        result["alloc_growth_bytes"] = RoundN(tailGrowth, 0)
        result["alloc_tail_slope_bytes_per_s"] = RoundN(tailSlope * samplesPerS, 1)
        # Live-object growth is the leak signal: ReservedBytes is a ratchet
        # for churn workloads (slab pages never return to the OS and the
        # carve plateau tracks the workload's transient per-round demand --
        # e.g. larger exception payloads later in a run), so reserved-growth
        # alone misjudges steady-live churn as a leak.
        #
        # The live count sampled mid-cycle is a SAWTOOTH (between-sweep
        # population), so point comparisons are phase noise. A GC-heap leak
        # raises the POST-SWEEP FLOOR: compare the minimum live count of the
        # tail quarter against the minimum of the head quarter. Traces
        # without live counts fall back to the reserved judgement.
        liveOk = true
        for s : alloc {
            if s["live"] < 0 {
                liveOk = false
                break
            }
        }
        if liveOk {
            liveYs = []
            for s : alloc {
                liveYs.push(s["live"])
            }
            # Compare the two ADJACENT quarters (second-to-last vs last):
            # the head of the trace may legitimately hold the workload's
            # own retention-growth phase (e.g. bigstring_container_churn
            # grows its container in phase 1), so a trace-start baseline
            # would flag legitimate retention as floor growth. Adjacent
            # quarters sit in the same steady state for non-leaking runs
            # and both rise together for a real leak.
            headN = MaxI(3, int(liveYs.len / 4))
            headStart = liveYs.len - 2 * headN
            if headStart < 0 {
                headStart = 0
            }
            headMin = liveYs[headStart]
            for i : RangeList(headN) {
                if liveYs[headStart + i] < headMin {
                    headMin = liveYs[headStart + i]
                }
            }
            tailMin = liveYs[tailStart]
            for i : RangeList(tailN) {
                if liveYs[tailStart + i] < tailMin {
                    tailMin = liveYs[tailStart + i]
                }
            }
            floorGrowth = tailMin - headMin
            result["live_floor_growth_objects"] = floorGrowth
            result["live_floor_head"] = headMin
            result["live_floor_tail"] = tailMin
            if floorGrowth > 8 {
                # The head quarter can latch a deep post-sweep dip (a sweep
                # that ran while churn garbage was mostly dead), while the
                # tail quarter holds the settled residency after the workload
                # stopped churning - the min-vs-min delta then measures
                # warm-up, not a leak. A real leak raises the post-sweep
                # floor throughout, so second-chance on the tail-half dip
                # trend: dips are the sawtooth's local minima (post-sweep
                # survivor counts); a leak climbs them, a bounded plateau
                # stays flat or declines.
                dipIdxs = []
                i = 1
                while i < liveYs.len - 1 {
                    if liveYs[i] < liveYs[i - 1] && liveYs[i] < liveYs[i + 1] {
                        dipIdxs.push(i)
                    }
                    i += 1
                }
                tailHalfStart = int(liveYs.len / 2)
                tailDipXs = []
                tailDipYs = []
                for idx : dipIdxs {
                    if idx >= tailHalfStart {
                        tailDipXs.push(alloc[idx].t_ms)
                        tailDipYs.push(liveYs[idx])
                    }
                }
                if tailDipYs.len >= 3 {
                    # Theil-Sen (median pairwise slope), not a least-squares
                    # fit: the dip series oscillates with the workload's sweep
                    # cadence, so a mean-based fit tilts with the window's
                    # phase and reads a bounded residency step as a climb.
                    # Cap the points (even subsample) so the pairwise pass
                    # stays cheap on sweep-heavy traces.
                    fitXs = []
                    fitYs = []
                    fitN = tailDipYs.len
                    if fitN > 32 {
                        stepF = fitN / 32.0
                        j = 0
                        while j < 32 {
                            k = int(j * stepF)
                            if k >= fitN {
                                k = fitN - 1
                            }
                            fitXs.push(tailDipXs[k])
                            fitYs.push(tailDipYs[k])
                            j += 1
                        }
                    } else {
                        for idx : RangeList(fitN) {
                            fitXs.push(tailDipXs[idx])
                            fitYs.push(tailDipYs[idx])
                        }
                    }
                    slopes = []
                    a = 0
                    while a < fitXs.len - 1 {
                        b = a + 1
                        while b < fitXs.len {
                            if fitXs[b] != fitXs[a] {
                                slopes.push((fitYs[b] - fitYs[a]) / (fitXs[b] - fitXs[a]))
                            }
                            b += 1
                        }
                        a += 1
                    }
                    s = 1
                    while s < slopes.len {
                        v = slopes[s]
                        w = s - 1
                        while w >= 0 && slopes[w] > v {
                            slopes[w + 1] = slopes[w]
                            w -= 1
                        }
                        slopes[w + 1] = v
                        s += 1
                    }
                    mid = int(slopes.len / 2)
                    dipSlopeS = 0.0
                    if slopes.len % 2 == 1 {
                        dipSlopeS = slopes[mid] * 1000.0
                    } else {
                        dipSlopeS = (slopes[mid - 1] + slopes[mid]) / 2.0 * 1000.0
                    }
                    if dipSlopeS > 150.0 {
                        result["verdict"] = "FAIL_LEAK"
                        result["verdict_msg"] = %"GC live floor growing under ASan at exit: +{floorGrowth} objects (head min {headMin}, tail min {tailMin} over {RoundN(spanS, 1)}s, tail dip slope {RoundN(dipSlopeS, 1)} obj/s), reserved +{RoundN(tailGrowth / 1024, 0)}kB (tail slope {RoundN(tailSlope * samplesPerS / 1024, 1)}kB/s)"
                    } else {
                        result["verdict"] = "PASS"
                        result["verdict_msg"] = %"ASan check: clean exit, no ASan reports, GC live floor +{floorGrowth} objects (head min {headMin}, tail min {tailMin}) but tail dip slope {RoundN(dipSlopeS, 1)} obj/s (bounded residency, not a leak)"
                    }
                    return
                }
                result["verdict"] = "PASS"
                result["verdict_msg"] = %"ASan check: clean exit, no ASan reports, GC live floor +{floorGrowth} objects (head min {headMin}, tail min {tailMin}) but too few sweep dips in the tail half (allocation ceased; live bounded by the young threshold)"
                return
            }
            result["verdict"] = "PASS"
            result["verdict_msg"] = %"ASan check: clean exit, no ASan reports, GC live floor stable (head min {headMin}, tail min {tailMin}; reserved +{RoundN(tailGrowth / 1024, 0)}kB is the page-carve ratchet, floor flat)"
            return
        }
        if tailGrowth > floor && tailSlope > 0 {
            result["verdict"] = "FAIL_LEAK"
            result["verdict_msg"] = %"GC heap bytes growing under ASan at exit: +{RoundN(tailGrowth / 1024, 0)}kB over the final {tailN} samples ({RoundN(spanS, 1)}s traced, tail slope {RoundN(tailSlope * samplesPerS / 1024, 1)}kB/s), peak heap {RoundN(peak / 1024, 0)}kB, floor {RoundN(floor / 1024, 0)}kB"
        } else {
            result["verdict"] = "PASS"
            result["verdict_msg"] = %"ASan check: clean exit, no ASan reports, GC heap bytes stable (tail growth {RoundN(tailGrowth / 1024, 0)}kB <= floor {RoundN(floor / 1024, 0)}kB)"
        }
        return
    }
    if alloc.len > 0 {
        result["verdict"] = "PASS"
        result["verdict_msg"] = %"ASan check: clean exit, no ASan reports (only {alloc.len} ALLOC_TRACE samples < 10; heap-byte slope skipped)"
        return
    }
    result["verdict"] = "PASS"
    result["verdict_msg"] = "ASan check: clean exit, no ASan reports (no ALLOC_TRACE samples; AL_GC_ALLOC_TRACE_MS unset or no heap allocations)"
}

function RangeList(n) {
    xs = []
    i = 0
    while i < n {
        xs.push(i)
        i += 1
    }
    return xs
}

# Count occurrences of a marker line prefix in the merged child output.
function CountMarker(text, marker) {
    if text == "" || marker == "" {
        return 0
    }
    return text.split(marker).len - 1
}

# Round-census annotation for the skipped (<2s) verdicts. Two honest faces:
#   - zero reclaim rounds: nothing was ever collectable-judged, so the
#     plateau the skip blessed may be un-reclaimed cyclic garbage - a
#     WARNING, not a pass note (collector mode named: cycle = the suite's
#     pinned production collector, full = the forensic mark-sweep A/B);
#   - rounds fired: the count itself (the skip still applies - a startup ramp
#     is indistinguishable from a leak at that scale - but the record shows
#     the collector ran). AL_GC_STATS=1 makes the count observable; with
#     stats off the count is unknown and nothing is appended - no false
#     alarms.
function AnnotateRoundCensus(result) {
    mode = os.getEnv("AL_GC_MODE", "") == "full" ? "FULL mark-sweep" : "cycle collector"
    if os.getEnv("AL_GC_STATS", "") != "1" {
        return
    }
    rounds = GetOr(result, "gc_stats_rounds", -1)
    if rounds == 0 {
        result["verdict_msg"] = result.verdict_msg + %"(WARNING: {mode}, zero reclaim rounds observed - cyclic garbage was not collected; leak judgment not exercised)"
    } else if rounds > 0 {
        result["verdict_msg"] = result.verdict_msg + %", {rounds} GC rounds observed ({mode})"
    }
}

# End-state live ceiling (the short-span honesty fix): the RSS-slope
# judgment legitimately skips short spans (warmup ramp dominates), but a
# short-span SKIP must not mean blind PASS - the per-round [GCSTATS] census
# is a precise end-state object count, and a case can declare a ceiling for
# it. A breach is the linear-retention signature (the exception-churn face:
# ~960k live at exit while every workload assert passed).
function EndLiveCeilingBreach(result) {
    ceiling = GetOr(result, "max_end_live", 0)
    if ceiling <= 0 {
        return false
    }
    roundLive = GetOr(result, "round_live_samples", [])
    if roundLive.len == 0 {
        return false
    }
    finalLive = roundLive[roundLive.len - 1]
    result["end_live_final"] = finalLive
    result["end_live_ceiling"] = ceiling
    return finalLive > ceiling
}

function ComputeVerdict(result) {
    if GetOr(result, "budget_exceeded", false) {
        return result
    }
    samples = GetOr(result, "samples", [])
    n = samples.len
    if n < 10 {
        peak = result.peak_vmrss_kb
        finalVal = result.final_vmrss_kb
        releaseRatio = 1
        if peak > 0 {
            releaseRatio = finalVal / peak
        }
        # Keep stat fields complete even for short processes - downstream
        # consumers (plot_mem.py) read them unconditionally.
        result["growth_kB_per_sample"] = 0
        result["release_ratio"] = RoundN(releaseRatio, 2)
        if GetOr(result, "verdict_mode", "") == "asan" {
            ApplyAsanVerdict(result)
            return result
        }
        if result.returncode != 0 {
            result["verdict"] = "FAIL_CRASH"
            result["verdict_msg"] = %"Process crashed (return code {result.returncode})"
        } else if EndLiveCeilingBreach(result) {
            result["verdict"] = "FAIL_LEAK"
            result["verdict_msg"] = %"Short process end-state live {result['end_live_final']} > ceiling {result['end_live_ceiling']} (linear retention)"
            AnnotateRoundCensus(result)
        } else {
            result["verdict"] = "PASS"
            result["verdict_msg"] = %"Short process (samples={n}), peak={peak}kB final={finalVal}kB"
            AnnotateRoundCensus(result)
        }
        return result
    }

    if GetOr(result, "verdict_mode", "") == "rss" {
        # Same ramp rule as the ASan mode below: a run shorter than the VM's
        # startup/first-collection ramp cannot be distinguished from a leak.
        # The RSS of a short churn process (e.g. a 100ms alloc/free battery
        # that exits mid-first-GC-cycle) climbs monotonically by design - the
        # slab arena grows until the first sweeps happen. Judging that climb
        # with the steady-state slopes produces false FAIL_LEAKs.
        spanS = (samples[n - 1].t_ms - samples[0].t_ms) / 1000.0
        if spanS < 2.0 {
            peak = result.peak_vmrss_kb
            finalVal = result.final_vmrss_kb
            releaseRatio = 1
            if peak > 0 {
                releaseRatio = finalVal / peak
            }
            result["growth_kB_per_sample"] = 0
            result["release_ratio"] = RoundN(releaseRatio, 2)
            result["first_half_slope"] = 0
            result["second_half_slope"] = 0
            result["overall_slope"] = 0
            if result.returncode != 0 {
                result["verdict"] = "FAIL_CRASH"
                result["verdict_msg"] = %"Process crashed (return code {result.returncode})"
            } else if EndLiveCeilingBreach(result) {
                result["verdict"] = "FAIL_LEAK"
                result["verdict_msg"] = %"Short process end-state live {result['end_live_final']} > ceiling {result['end_live_ceiling']} (linear retention)"
                AnnotateRoundCensus(result)
            } else {
                result["verdict"] = "PASS"
                result["verdict_msg"] = %"Peak={peak}kB Final={finalVal}kB (short process: span {RoundN(spanS, 2)}s < 2s, warmup ramp dominates, RSS slope not judged)"
                AnnotateRoundCensus(result)
            }
            return result
        }
    }

    ys = []
    for s : samples {
        ys.push(s.VmRSS_kB)
    }
    # Drop trailing death artifacts: Linux reports 0 kB for a reaped pid and
    # Windows can race an exit between poll and the memory query (~32 kB).
    # A live VM process is always multiple MB, so anything below 256 kB at
    # the tail is not a real sample.
    while ys.len > 0 && ys[ys.len - 1] < 256 {
        ys.pop()
    }
    n = ys.len

    peaksYs = []
    i = 1
    while i < n - 1 {
        if ys[i] > ys[i - 1] && ys[i] >= ys[i + 1] {
            peaksYs.push(ys[i])
        }
        i += 1
    }

    skip = MaxI(1, int(n / 10))
    overallSlope = Regression(ys.slice(skip))

    steadyStart = MaxI(1, int(n / 5))
    half = steadyStart + int((n - steadyStart) / 2)
    firstSlope = Regression(ys.slice(steadyStart, half))
    secondSlope = Regression(ys.slice(half))

    sawtoothStable = false
    if peaksYs.len >= 4 {
        stablePeaksYs = peaksYs.slice(1)
        if stablePeaksYs.len >= 3 {
            spHalf = int(stablePeaksYs.len / 2)
            firstAvg = 0.0
            i = 0
            while i < spHalf {
                firstAvg += stablePeaksYs[i]
                i += 1
            }
            firstAvg = firstAvg / spHalf
            lastAvg = 0.0
            i = spHalf
            while i < stablePeaksYs.len {
                lastAvg += stablePeaksYs[i]
                i += 1
            }
            lastAvg = lastAvg / (stablePeaksYs.len - spHalf)
            peakAvg = 0.0
            for v : stablePeaksYs {
                peakAvg += v
            }
            peakAvg = peakAvg / stablePeaksYs.len
            delta = lastAvg - firstAvg
            relativeGrowth = 0
            if peakAvg > 0 {
                relativeGrowth = abs(delta) / peakAvg
            }
            if relativeGrowth < 0.10 {
                sawtoothStable = true
            }
        }
    }

    baseline = result.baseline_vmrss_kb
    peak = result.peak_vmrss_kb
    finalVal = result.final_vmrss_kb
    releaseRatio = 1
    if peak > 0 {
        releaseRatio = finalVal / peak
    }

    slope = overallSlope
    if secondSlope > 0 {
        slope = secondSlope
    }

    result["growth_kB_per_sample"] = RoundN(slope, 4)
    if baseline > 0 {
        result["peak_baseline_ratio"] = RoundN(peak / baseline, 2)
    } else {
        result["peak_baseline_ratio"] = 1
    }
    result["release_ratio"] = RoundN(releaseRatio, 2)
    result["first_half_slope"] = RoundN(firstSlope, 4)
    result["second_half_slope"] = RoundN(secondSlope, 4)
    result["overall_slope"] = RoundN(overallSlope, 4)

    if GetOr(result, "verdict_mode", "") == "asan" {
        ApplyAsanVerdict(result)
        return result
    }

    if result.returncode != 0 {
        result["verdict"] = "FAIL_CRASH"
        result["verdict_msg"] = %"Process crashed (return code {result.returncode})"
    } else if sawtoothStable {
        result["verdict"] = "PASS"
        result["verdict_msg"] = %"Peak={peak}kB Final={finalVal}kB (sawtooth peaks stable, growth={RoundN(slope, 2)}kB/sample)"
    } else if secondSlope <= 0 {
        result["verdict"] = "PASS"
        result["verdict_msg"] = %"Peak={peak}kB Final={finalVal}kB (steady state stable, slope={RoundN(secondSlope, 2)}kB/sample)"
    } else if firstSlope > 0 && secondSlope < 0.5 * firstSlope {
        result["verdict"] = "PASS"
        result["verdict_msg"] = %"Peak={peak}kB Final={finalVal}kB (growth stabilizing: {RoundN(firstSlope, 2)} -> {RoundN(secondSlope, 2)}kB/sample)"
    } else if firstSlope > 0 && secondSlope >= 0.5 * firstSlope {
        # Absolute-growth noise floor: tiny positive slopes on an otherwise
        # flat plateau (page jitter, one-off allocator arena steps) are not
        # leaks. A real leak in these churn workloads grows by megabytes over
        # the run, far above the floor; measured false positives stay <150kB.
        earlySteady = MeanOf(ys.slice(steadyStart, steadyStart + 10))
        lateSteady = MeanOf(ys.slice(ys.len - 10))
        noiseFloorKb = MaxI(512.0, peak * 0.02)
        if lateSteady - earlySteady < noiseFloorKb {
            result["verdict"] = "PASS"
            result["verdict_msg"] = %"Peak={peak}kB Final={finalVal}kB (flat plateau: total growth {RoundN(lateSteady - earlySteady, 0)}kB below noise floor {RoundN(noiseFloorKb, 0)}kB)"
        } else if finalVal < peak * 0.01 || finalVal == 0 {
            # "All released at exit" only excuses above-noise growth when the
            # process had actually settled on a plateau before exiting. If RSS
            # was still climbing in the final stretch, the release is just
            # process death - a long-running host (REPL/server) would OOM
            # instead of exiting. That is the leak signature this suite must
            # catch (e.g. a long-lived container growing under per-iteration
            # json churn): peak/baseline explodes while every live sample
            # keeps rising until the process ends.
            tailStart = MaxI(steadyStart, int(n * 0.8))
            tailSlope = 0.0
            tailGrowth = 0
            if n - tailStart >= 3 {
                tailSlope = Regression(ys.slice(tailStart))
                tailGrowth = ys[ys.len - 1] - ys[tailStart]
            }
            if tailSlope > 0 && tailGrowth > noiseFloorKb {
                result["verdict"] = "FAIL_LEAK"
                result["verdict_msg"] = %"Peak={peak}kB still growing at exit: tail slope {RoundN(tailSlope, 2)}kB/sample, +{RoundN(tailGrowth, 0)}kB over final {n - tailStart} live samples - unbounded growth released only by process death"
            } else {
                result["verdict"] = "PASS"
                result["verdict_msg"] = %"Peak={peak}kB Final={finalVal}kB (constant arena growth, all released at exit)"
            }
        } else {
            # Two-phase workloads (grow a container, then churn over the
            # settled container) fail the slopes above by design: the growth
            # half drags every window that touches it. The run's own tail is
            # the leak discriminator - a settled workload keeps the block-mean
            # level flat (mean drift ~0 over the final 20% of samples), while
            # a real leak keeps raising the level until exit. Block means, not
            # min/max envelopes: sawtooth phase jitter against fixed block
            # boundaries swings envelopes by megabytes even when the heap the
            # GC stats prove is flat. Threshold: 4x the noise floor (and never
            # below 5% of the peak) stays far under the hundreds-of-MB a live
            # leak drifts in the same window, while tolerating GC-timing
            # jitter between blocks.
            tailDrift = TailMeanDrift(ys)
            driftLimitKb = MaxI(noiseFloorKb * 4, peak * 0.05)
            # Burst tolerance: a phase-transition carve burst (a workload
            # shape change carves a bounded step, then the freelist settles)
            # can land just inside the 20% tail window, dragging its block
            # means even though the run converged before exit. Re-check with
            # a short tail (final 8%): a converged burst is flat there, while
            # a real leak keeps raising the level until exit and fails both
            # windows.
            tailDriftShort = TailMeanDrift(ys, 0.92)
            if tailDrift != void && tailDrift <= driftLimitKb {
                result["verdict"] = "PASS"
                result["verdict_msg"] = %"Peak={peak}kB Final={finalVal}kB (growth settled before exit: tail mean drift {RoundN(tailDrift / 1024, 1)}MB <= limit {RoundN(driftLimitKb / 1024, 1)}MB)"
            } else if tailDriftShort != void && tailDriftShort <= driftLimitKb {
                result["verdict"] = "PASS"
                result["verdict_msg"] = %"Peak={peak}kB Final={finalVal}kB (phase burst converged before exit: short-tail mean drift {RoundN(tailDriftShort / 1024, 1)}MB <= limit {RoundN(driftLimitKb / 1024, 1)}MB)"
            } else {
                result["verdict"] = "FAIL_LEAK"
                result["verdict_msg"] = %"Memory growing steadily: {RoundN(firstSlope, 2)} -> {RoundN(secondSlope, 2)}kB/sample (not stabilizing, {RoundN(finalVal, 0)}kB not released)"
            }
        }
    } else if overallSlope < 0 {
        result["verdict"] = "PASS"
        result["verdict_msg"] = %"Peak={peak}kB Final={finalVal}kB Growth={RoundN(overallSlope, 2)}kB/sample"
    } else {
        earlySteady = MeanOf(ys.slice(steadyStart, steadyStart + 10))
        lateSteady = MeanOf(ys.slice(ys.len - 10))
        if lateSteady < earlySteady * 1.5 {
            result["verdict"] = "PASS"
            result["verdict_msg"] = %"Peak={peak}kB Final={finalVal}kB (early={RoundN(earlySteady, 0)}kB late={RoundN(lateSteady, 0)}kB, growth plateau)"
        } else {
            # The early window can land mid-ramp on a slower host: the ramp
            # then inflates earlySteady and the 1.5x ratio reads the climb
            # INTO the plateau as growth. The run's own tail is the
            # discriminator (the same block-mean contract the arena branch
            # above trusts): a settled plateau keeps the block-mean level
            # flat over the final stretch, while a real leak keeps raising
            # the level until exit.
            tailDrift = TailMeanDrift(ys)
            noiseFloorKb = MaxI(512.0, peak * 0.02)
            driftLimitKb = MaxI(noiseFloorKb * 4, peak * 0.05)
            # Burst tolerance (same contract as the arena branch above): the
            # carve burst of a phase transition may sit inside the 20% tail
            # window; the final-8% window decides whether the level settled
            # (a real leak keeps climbing through both windows).
            tailDriftShort = TailMeanDrift(ys, 0.92)
            if tailDrift != void && tailDrift <= driftLimitKb {
                result["verdict"] = "PASS"
                result["verdict_msg"] = %"Peak={peak}kB Final={finalVal}kB (early={RoundN(earlySteady, 0)}kB late={RoundN(lateSteady, 0)}kB ramp into a settled plateau: tail mean drift {RoundN(tailDrift / 1024, 1)}MB <= limit {RoundN(driftLimitKb / 1024, 1)}MB)"
            } else if tailDriftShort != void && tailDriftShort <= driftLimitKb {
                result["verdict"] = "PASS"
                result["verdict_msg"] = %"Peak={peak}kB Final={finalVal}kB (early={RoundN(earlySteady, 0)}kB late={RoundN(lateSteady, 0)}kB phase burst converged before exit: short-tail mean drift {RoundN(tailDriftShort / 1024, 1)}MB <= limit {RoundN(driftLimitKb / 1024, 1)}MB)"
            } else {
                result["verdict"] = "FAIL_LEAK"
                result["verdict_msg"] = %"Memory growing: early={RoundN(earlySteady, 0)}kB late={RoundN(lateSteady, 0)}kB (continuous growth)"
            }
        }
    }

    return result
}

function MeanOf(vals) {
    if vals.len == 0 {
        return 0
    }
    s = 0.0
    for v : vals {
        s += v
    }
    return s / vals.len
}

# Spawn the workload under a pty, sample its RSS, drain its merged output
# and compute the verdict. The child inherits this process's environment
# (AL_CO_*, AL_GC_THRESHOLD, AL_GC_ALLOC_TRACE_MS, ASAN_OPTIONS). budgetSec
# bounds the child's wall time: past the deadline the child is killed and
# the verdict is FAIL_BUDGET (0 disables the budget).
function Monitor(cmd, label, intervalSec, verdictMode, budgetSec, maxEndLive) {
    p = pty.spawn(cmd, 24, 80)
    pid = p.pid()
    budgetMs = int(budgetSec * 1000)
    budgetBust = false
    samples = []
    peakVmrss = 0
    peakVmdata = 0
    # Capture buffer: chunks accumulate in a list and join once at exit.
    # The old `out = out + c` per-read concatenation is O(n^2) in the total
    # capture volume and churns a fresh garbage string per 2ms read - on
    # high-round workloads (fs_finalize emits ~5 diagnostic lines per round
    # for thousands of rounds) the monitor's own VM spent most of its CPU in
    # string-garbage GC rounds and could not drain the pty fast enough, so
    # the CHILD blocked in stderr write() and the wall clock exploded.
    outParts = []
    readMs = int(intervalSec * 1000)
    if readMs < 1 {
        readMs = 1
    }
    # RSS sampling granularity: the ASan verdict path judges the round-end
    # census and the ALLOC_TRACE series, not RSS curves, so the per-poll
    # sample dict is pure monitor-heap churn over a long run - hundreds of
    # thousands of retained dicts made the monitor's own GC rounds dominate
    # its CPU and starve the pty drain, back-pressuring the child's stderr
    # writes (fs_finalize: thousands of diagnostic lines per second of
    # rounds). ASan mode samples RSS at ~250ms; rss mode keeps full
    # resolution (its verdicts read the RSS curves directly).
    rssEvery = 1
    if verdictMode == "asan" {
        rssEvery = 125
    }
    pollCount = 0
    startMs = time.monotonicMs()
    running = true
    while running {
        # Case budget: kill the child at the deadline so a stuck workload
        # fails its own case instead of blocking the whole suite run.
        if budgetMs > 0 && time.monotonicMs() - startMs > budgetMs {
            p.kill()
            budgetBust = true
            break
        }
        # Sample only a live process: polling first would race the exit, but
        # p.poll() reports liveness, so sample then re-check - a sample taken
        # a moment before exit is still real. Sampling a reaped pid throws
        # (OSError) and is skipped.
        pollCount += 1
        sampled = false
        m = void
        if pollCount % rssEvery == 0 {
            try {
                m = sys.processMemory(pid)
                sampled = true
            } catch e {
                sampled = false
            }
        }
        if sampled {
            rssKb = m.rssKb
            dataKb = m.dataKb
            sizeKb = m.sizeKb
            if rssKb > peakVmrss {
                peakVmrss = rssKb
            }
            if dataKb > peakVmdata {
                peakVmdata = dataKb
            }
            samples.push({
                "t_ms": time.monotonicMs() - startMs,
                "VmRSS_kB": rssKb,
                "VmData_kB": dataKb,
                "VmSize_kB": sizeKb
            })
        }
        c = p.read(readMs)
        if c != "" {
            outParts.push(c)
        }
        # poll() returns true while the child is alive.
        if !p.poll() {
            running = false
        }
    }
    rc = p.wait()
    # Drain whatever is still buffered in the pty after exit.
    quiet = 0
    while quiet < 20 {
        c = p.read(30)
        if c == "" {
            quiet += 1
        } else {
            quiet = 0
            outParts.push(c)
        }
    }
    p.close()
    out = outParts.join("")

    parsed = ParseTraces(out)
    result = {
        "label": label,
        "max_end_live": maxEndLive,
        "returncode": rc,
        "verdict_mode": verdictMode,
        "budget_sec": budgetSec,
        "budget_exceeded": budgetBust,
        "samples": samples,
        "peak_vmrss_kb": peakVmrss,
        "peak_vmdata_kb": peakVmdata,
        "baseline_vmrss_kb": 0,
        "final_vmrss_kb": 0,
        "duration_ms": 0,
        "gc_events": 0,
        "gc_stats_rounds": CountMarker(out, "[GCSTATS]"),
        "round_live_samples": parsed.round_live,
        "census_rounds": parsed.census_rounds,
        "census_saved_rounds": parsed.census_saved_rounds,
        "census_saved_objects": parsed.census_saved_objects,
        "alloc_samples": parsed.samples,
        # The pty merges the child's stdout and stderr into one stream; the
        # ASan scan and the crash-detail lookup both read it from
        # stderr_tail (stdout_tail stays empty).
        "stderr_tail": parsed.rest,
        "stdout_tail": ""
    }
    # Bound the stored tails (the Python original kept the last 8000/2000
    # chars; the merged stream uses the stderr_tail budget).
    if result.stderr_tail.len > 8000 {
        result["stderr_tail"] = result.stderr_tail.slice(result.stderr_tail.len - 8000)
    }

    if samples.len > 0 {
        headN = samples.len
        if headN > 5 {
            headN = 5
        }
        baseline = 0.0
        i = 0
        while i < headN {
            baseline += samples[i].VmRSS_kB
            i += 1
        }
        baseline = baseline / headN
        finalN = headN
        finalVal = 0.0
        i = samples.len - finalN
        while i < samples.len {
            finalVal += samples[i].VmRSS_kB
            i += 1
        }
        finalVal = finalVal / finalN

        gcEvents = 0
        i = 5
        while i < samples.len {
            prevAvg = 0.0
            j = i - 5
            while j < i {
                prevAvg += samples[j].VmRSS_kB
                j += 1
            }
            prevAvg = prevAvg / 5
            cur = samples[i].VmRSS_kB
            if prevAvg > 0 && prevAvg - cur > prevAvg * 0.20 {
                gcEvents += 1
            }
            i += 1
        }

        duration = 0
        if samples.len > 1 {
            duration = samples[samples.len - 1].t_ms - samples[0].t_ms
        }
        result["baseline_vmrss_kb"] = RoundN(baseline, 1)
        result["final_vmrss_kb"] = RoundN(finalVal, 1)
        result["duration_ms"] = duration
        result["gc_events"] = gcEvents
    }

    if budgetBust {
        # Verdict is recorded before ComputeVerdict and short-circuits it:
        # a killed run's partial samples must not be re-judged by the
        # leak heuristics (also holds under --recompute, which reads the
        # stored budget_exceeded flag).
        elapsedMs = time.monotonicMs() - startMs
        elapsedTxt = %"{int(elapsedMs / 1000)}.{int(elapsedMs % 1000 / 100)}s"
        rounds = GetOr(result, "gc_stats_rounds", 0)
        detail = FirstReportLine(result.stderr_tail)
        if detail != "" {
            result["verdict"] = "FAIL_BUDGET"
            result["verdict_msg"] = %"Workload killed at the {budgetSec}s case budget (elapsed {elapsedTxt}, {rounds} GC rounds, peak {peakVmrss}kB): {detail}"
        } else {
            result["verdict"] = "FAIL_BUDGET"
            result["verdict_msg"] = %"Workload killed at the {budgetSec}s case budget (elapsed {elapsedTxt}, {rounds} GC rounds, peak {peakVmrss}kB) with no report line - stuck or pathologically slow"
        }
        return result
    }
    return ComputeVerdict(result)
}

function Usage() {
    print("Usage: al mem_monitor.al -- [--label NAME] [--interval SEC] [--output FILE] [--verdict-mode rss|asan] [--budget SEC] [--max-end-live N] [-- cmd...]")
    print("       al mem_monitor.al -- --recompute FILE")
}

args = sys.argv
i = 1
label = ""
interval = 0.01
output = ""
verdictMode = "rss"
budget = 0.0
maxEndLive = 0
recompute = ""
cmd = []
while i < args.len {
    a = args[i]
    if a == "--" {
        cmd = args.slice(i + 1)
        break
    } else if a == "--label" {
        i += 1
        if i >= args.len {
            print("--label needs a value")
            Usage()
            sys.exit(1)
        }
        label = args[i]
    } else if a == "--interval" {
        i += 1
        if i >= args.len {
            print("--interval needs a value")
            Usage()
            sys.exit(1)
        }
        interval = float(args[i])
    } else if a == "--output" {
        i += 1
        if i >= args.len {
            print("--output needs a value")
            Usage()
            sys.exit(1)
        }
        output = args[i]
    } else if a == "--verdict-mode" {
        i += 1
        if i >= args.len {
            print("--verdict-mode needs a value")
            Usage()
            sys.exit(1)
        }
        verdictMode = args[i]
        if verdictMode != "rss" && verdictMode != "asan" {
            print(%"--verdict-mode must be rss or asan, got '{verdictMode}'")
            Usage()
            sys.exit(1)
        }
    } else if a == "--budget" {
        i += 1
        if i >= args.len {
            print("--budget needs a value")
            Usage()
            sys.exit(1)
        }
        budget = float(args[i])
        if budget < 0 {
            print(%"--budget must be >= 0, got '{args[i]}'")
            Usage()
            sys.exit(1)
        }
    } else if a == "--max-end-live" {
        i += 1
        if i >= args.len {
            print("--max-end-live needs a value")
            Usage()
            sys.exit(1)
        }
        maxEndLive = int(args[i])
        if maxEndLive < 0 {
            print(%"--max-end-live must be >= 0, got '{args[i]}'")
            Usage()
            sys.exit(1)
        }
    } else if a == "--recompute" {
        i += 1
        if i >= args.len {
            print("--recompute needs a value")
            Usage()
            sys.exit(1)
        }
        recompute = args[i]
    } else {
        print(%"unknown argument '{a}'")
        Usage()
        sys.exit(1)
    }
    i += 1
}

if recompute != "" {
    # Recompute the verdict from the JSON on disk (single source of truth:
    # run.sh delegates here so stored results always reflect current logic).
    d = json.loads(fs.readFile(recompute))
    d = ComputeVerdict(d)
    fs.writeFile(recompute, json.dumps(d, 2))
    print(%"Recomputed verdict written to {recompute}")
    sys.exit(0)
}

if cmd.len == 0 {
    Usage()
    sys.exit(1)
}

result = Monitor(cmd, label, interval, verdictMode, budget, maxEndLive)

if output != "" {
    fs.writeFile(output, json.dumps(result, 2))
    print(%"Results written to {output}")
} else {
    print(json.dumps(result, 2))
}
