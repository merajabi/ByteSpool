#!/usr/bin/env python3
"""Compare and export ByteSpool benchmark results (Google Benchmark JSON files).

Standard library only.

    bench_tool.py compare baseline.json candidate.json
    bench_tool.py compare old.json new.json --metric cpu_time --threshold 3
    bench_tool.py compare old.json new.json --only Reader/NoOp --fail-on-regression
    bench_tool.py export bench_results/*.json -o history.csv

How a change is judged
  * The median of the repetitions is compared (the median ignores one noisy run).
  * A change counts only if it is larger than --threshold percent AND the
    repetition ranges of the two runs do not overlap. Otherwise it is "unchanged".
  * Results made under different conditions (build type, flags, CPU, dataset)
    produce a warning, and --strict turns that warning into an error.
"""
from __future__ import annotations

import argparse
import csv
import json
import statistics
import sys
from dataclasses import dataclass, field
from pathlib import Path

TIME_UNIT_TO_NS = {"ns": 1.0, "us": 1e3, "ms": 1e6, "s": 1e9}

# metric name -> (key in the JSON entry, higher is better, display scale, unit shown)
METRICS = {
    "throughput": ("bytes_per_second", True, 1.0 / (1024 * 1024), "MiB/s"),
    "frames": ("frames/s", True, 1e-6, "Mframes/s"),
    "real_time": ("real_time", False, 1e-3, "us"),  # converted to ns first
    "cpu_time": ("cpu_time", False, 1e-3, "us"),
}

# Counters that do not depend on timing: any difference is a real change.
DETERMINISTIC_COUNTERS = (
    "allocations/iteration",
    "allocated_bytes/iteration",
    "peak_buffer_capacity/iteration",
)

# If one of these differs between two files, the timings are not directly comparable.
COMPARABILITY_KEYS = (
    "bytespool_bench_schema", "build_type", "compiler", "compiler_flags",
    "standard_library", "library_build_type", "cpu_model", "hardware_threads",
    "input_size_bytes", "dataset_specs", "reader_chunk_sizes", "file_chunk_sizes",
    "callback_chunk_size",
)

# Shown for information only.
INFORMATIONAL_KEYS = (
    "git_commit", "git_dirty", "run_label", "run_started_utc",
    "cpu_governor", "cpu_scaling_enabled", "file_directory",
)


@dataclass
class Run:
    """One loaded result file."""
    path: Path
    context: dict
    samples: dict = field(default_factory=dict)  # name -> list of per-repetition entries
    medians: dict = field(default_factory=dict)  # name -> median aggregate entry
    failed: list = field(default_factory=list)   # names that reported an error

    def names(self) -> set:
        return set(self.samples) | set(self.medians)


@dataclass
class Stat:
    """Summary of the repetitions of one metric."""
    median: float
    low: float
    high: float
    count: int

    @property
    def spread_percent(self) -> float:
        return 100.0 * (self.high - self.low) / self.median if self.median else 0.0


def load_run(path) -> Run:
    """Reads a Google Benchmark JSON file."""
    with open(path, encoding="utf-8") as handle:
        document = json.load(handle)
    run = Run(Path(path), document.get("context", {}))
    for entry in document.get("benchmarks", []):
        name = entry.get("run_name", entry.get("name", "?"))
        if entry.get("error_occurred"):
            run.failed.append(name)
            continue
        if entry.get("run_type", "iteration") == "iteration":
            run.samples.setdefault(name, []).append(entry)
        elif entry.get("aggregate_name") == "median":
            run.medians[name] = entry
    return run


def read_value(entry: dict, key: str):
    """Returns a numeric field of an entry; times are converted to nanoseconds."""
    if key not in entry:
        return None
    value = float(entry[key])
    if key in ("real_time", "cpu_time"):
        value *= TIME_UNIT_TO_NS[entry.get("time_unit", "ns")]
    return value


def collect(run: Run, name: str, key: str) -> list:
    """All values of one field for a benchmark (one per repetition).

    Falls back to the stored median when the file has no per-repetition rows.
    """
    entries = run.samples.get(name) or ([run.medians[name]] if name in run.medians else [])
    values = [read_value(entry, key) for entry in entries]
    return [value for value in values if value is not None]


def summarize(values: list) -> Stat:
    return Stat(statistics.median(values), min(values), max(values), len(values))


def ranges_overlap(first: Stat, second: Stat) -> bool:
    return first.low <= second.high and second.low <= first.high


def judge(base: Stat, cand: Stat, higher_is_better: bool, threshold: float):
    """Returns (relative change, verdict) for a baseline and a candidate."""
    if base.median == 0:
        return 0.0, "unchanged"
    change = (cand.median - base.median) / base.median
    gain = change if higher_is_better else -change
    big_enough = abs(change) > threshold
    separated = base.count < 2 or cand.count < 2 or not ranges_overlap(base, cand)
    if big_enough and separated:
        return change, ("improved" if gain > 0 else "regressed")
    return change, "unchanged"


def context_differences(base: dict, cand: dict):
    """Returns (blocking warnings, informational notes) about two contexts."""
    blocking = []
    for key in COMPARABILITY_KEYS:
        if base.get(key) != cand.get(key):
            blocking.append(f"{key}: {base.get(key)!r} -> {cand.get(key)!r}")
    notes = []
    for key in INFORMATIONAL_KEYS:
        if base.get(key) != cand.get(key):
            notes.append(f"{key}: {base.get(key)!r} -> {cand.get(key)!r}")
    return blocking, notes


def command_compare(args) -> int:
    base = load_run(args.baseline)
    cand = load_run(args.candidate)
    json_key, higher_is_better, scale, unit = METRICS[args.metric]
    threshold = args.threshold / 100.0

    blocking, notes = context_differences(base.context, cand.context)
    print(f"baseline : {base.path}")
    print(f"candidate: {cand.path}")
    for line in notes:
        print(f"  note   : {line}")
    for line in blocking:
        print(f"  WARNING: not comparable - {line}")
    if blocking and args.strict:
        print("refusing to compare (--strict)", file=sys.stderr)
        return 3

    names = sorted(name for name in (base.names() | cand.names()) if args.only in name)
    print(f"\nmetric: {args.metric} ({unit}), threshold: {args.threshold}%\n")
    print(f"{'benchmark':<62} {'baseline':>11} {'candidate':>11} {'change':>8} "
          f"{'spread b/c':>12}  verdict")

    regressions = improvements = 0
    only_in_one = []
    for name in names:
        base_values = collect(base, name, json_key)
        cand_values = collect(cand, name, json_key)
        if not base_values or not cand_values:
            only_in_one.append(name)
            continue
        base_stat, cand_stat = summarize(base_values), summarize(cand_values)
        change, verdict = judge(base_stat, cand_stat, higher_is_better, threshold)
        regressions += verdict == "regressed"
        improvements += verdict == "improved"
        print(f"{name:<62} {base_stat.median * scale:>11,.2f} {cand_stat.median * scale:>11,.2f} "
              f"{change * 100:>+7.1f}% "
              f"{base_stat.spread_percent:>5.1f}/{cand_stat.spread_percent:<5.1f}%  {verdict}")

    # Allocation and buffer counters are exact, so any difference is reported.
    counter_lines = []
    for name in names:
        for counter in DETERMINISTIC_COUNTERS:
            before, after = collect(base, name, counter), collect(cand, name, counter)
            if before and after and statistics.median(before) != statistics.median(after):
                counter_lines.append(f"  {name}  {counter}: "
                                     f"{statistics.median(before):,.0f} -> "
                                     f"{statistics.median(after):,.0f}")
    if counter_lines:
        print("\nCounter changes (exact values):")
        print("\n".join(counter_lines))

    if only_in_one:
        print("\nPresent in only one file (or without this metric):")
        print("\n".join(f"  {name}" for name in only_in_one))
    for label, run in (("baseline", base), ("candidate", cand)):
        if run.failed:
            print(f"\nBenchmarks that reported an error in the {label}:")
            print("\n".join(f"  {name}" for name in sorted(set(run.failed))))

    print(f"\nsummary: {improvements} improved, {regressions} regressed, "
          f"{len(names) - improvements - regressions - len(only_in_one)} unchanged")
    return 1 if (args.fail_on_regression and regressions) else 0


EXPORT_COLUMNS = [
    "run_started_utc", "git_commit", "git_dirty", "run_label", "build_type",
    "file", "benchmark", "label", "repetitions",
    "throughput_bytes_per_s_median", "throughput_bytes_per_s_min",
    "throughput_bytes_per_s_max", "frames_per_s_median",
    "real_time_ns_median", "cpu_time_ns_median",
    "allocations_per_iteration", "allocated_bytes_per_iteration",
    "peak_buffer_capacity_per_iteration",
]


def median_or_blank(values: list):
    return statistics.median(values) if values else ""


def command_export(args) -> int:
    runs = sorted((load_run(path) for path in args.files),
                  key=lambda run: run.context.get("run_started_utc", ""))
    output = open(args.output, "w", newline="", encoding="utf-8") if args.output else sys.stdout
    try:
        writer = csv.writer(output)
        writer.writerow(EXPORT_COLUMNS)
        for run in runs:
            context = run.context
            for name in sorted(run.names()):
                entries = run.samples.get(name) or [run.medians[name]]
                throughput = collect(run, name, "bytes_per_second")
                writer.writerow([
                    context.get("run_started_utc", ""), context.get("git_commit", ""),
                    context.get("git_dirty", ""), context.get("run_label", ""),
                    context.get("build_type", ""), run.path.name, name,
                    entries[0].get("label", ""), len(entries),
                    median_or_blank(throughput),
                    min(throughput) if throughput else "",
                    max(throughput) if throughput else "",
                    median_or_blank(collect(run, name, "frames/s")),
                    median_or_blank(collect(run, name, "real_time")),
                    median_or_blank(collect(run, name, "cpu_time")),
                    median_or_blank(collect(run, name, "allocations/iteration")),
                    median_or_blank(collect(run, name, "allocated_bytes/iteration")),
                    median_or_blank(collect(run, name, "peak_buffer_capacity/iteration")),
                ])
    finally:
        if args.output:
            output.close()
    return 0


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="Compare and export ByteSpool benchmark results.")
    commands = parser.add_subparsers(dest="command", required=True)

    compare = commands.add_parser("compare", help="compare two result files")
    compare.add_argument("baseline", help="older result file")
    compare.add_argument("candidate", help="newer result file")
    compare.add_argument("--metric", choices=sorted(METRICS), default="throughput")
    compare.add_argument("--threshold", type=float, default=5.0,
                         help="smallest change in percent that counts (default: 5)")
    compare.add_argument("--only", default="", help="only benchmarks whose name contains this text")
    compare.add_argument("--strict", action="store_true",
                         help="refuse to compare files made under different conditions")
    compare.add_argument("--fail-on-regression", action="store_true",
                         help="exit with status 1 if any benchmark regressed")
    compare.set_defaults(handler=command_compare)

    export = commands.add_parser("export", help="write one CSV row per benchmark per file")
    export.add_argument("files", nargs="+", help="result files")
    export.add_argument("-o", "--output", help="CSV file (default: standard output)")
    export.set_defaults(handler=command_export)

    arguments = parser.parse_args(argv)
    return arguments.handler(arguments)


if __name__ == "__main__":
    sys.exit(main())
