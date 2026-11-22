#!/usr/bin/env python3
"""Measure one opossumWM build inside Weston/Xvfb on Linux."""
import argparse
import csv
import json
import os
from pathlib import Path
import subprocess
import time

NS_PER_SECOND = 1_000_000_000
TICKS_PER_SECOND = os.sysconf("SC_CLK_TCK")


def wait_for(condition, label, seconds=15):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if condition():
            return
        time.sleep(0.04)
    raise RuntimeError(f"Timed out waiting for {label}")


def memory(pid):
    values = {}
    for line in Path(f"/proc/{pid}/smaps_rollup").read_text().splitlines():
        name, _, value = line.partition(":")
        if name in {"Rss", "Pss"}:
            values[f"{name.lower()}_kib"] = int(value.split()[0])
    return values


def cpu_ticks(pid):
    fields = Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()
    return int(fields[11]) + int(fields[12])


def measure_idle(pid, seconds):
    start = time.monotonic_ns()
    ticks = cpu_ticks(pid)
    time.sleep(seconds)
    ticks = cpu_ticks(pid) - ticks
    end = time.monotonic_ns()
    cpu_seconds = ticks / TICKS_PER_SECOND
    return (start, end), {
        **memory(pid), "cpu_ticks": ticks,
        "cpu_percent_of_one_core": round(100 * cpu_seconds * NS_PER_SECOND / (end - start), 3),
    }


def timing(values):
    if not values:
        return None
    ordered = sorted(values)
    return {
        "samples": len(ordered),
        "median_ms": round(ordered[(len(ordered) - 1) // 2] / 1e6, 3),
        "p95_ms": round(ordered[(95 * len(ordered) + 99) // 100 - 1] / 1e6, 3),
    }


def summarize(trace, ranges):
    frame_work, intervals = [], []
    frames = submitted = presented = discarded = failed = 0
    for start, end in ranges:
        presentations = {}
        for row in trace:
            timestamp = int(row["monotonic_ns"])
            if not start <= timestamp < end:
                continue
            result = row["result"]
            if row["event"] == "frame":
                frames += 1
                if result == "submitted":
                    submitted += 1
                    frame_work.append(int(row["work_ns"]))
                failed += result == "error"
            elif result == "presented":
                presented += 1
                presentations.setdefault(row["output"], []).append(timestamp)
            elif result == "discarded":
                discarded += 1
        for timestamps in presentations.values():
            unique = sorted(set(timestamps))
            intervals.extend(b - a for a, b in zip(unique, unique[1:]))
    return {
        "frame_callbacks": frames, "submitted": submitted, "presented": presented,
        "discarded": discarded, "failed": failed, "handler_work": timing(frame_work),
        "presentation_interval": timing(intervals),
    }


def benchmark(wm, directory, clients, idle_seconds, switches, preset):
    directory.mkdir()
    runtime = directory / "runtime"
    runtime.mkdir(mode=0o700)
    env = dict(os.environ, XDG_RUNTIME_DIR=str(runtime), XDG_CONFIG_HOME=str(directory / "config"))
    env.pop("WAYLAND_SOCKET", None)
    env.pop("WAYLAND_DISPLAY", None)
    config = directory / "benchmark.toml"
    config.write_text(
        f'[theme]\npreset = "{preset}"\n'
        '[[rules]]\napp_id = "bench.two"\nworkspace = 2\n'
    )
    processes = []

    def start(command, name, child_env):
        with (directory / f"{name}.log").open("wb") as output:
            child = subprocess.Popen(command, env=child_env, stdout=output, stderr=subprocess.STDOUT)
        processes.append(child)
        return child

    def key(chord):
        subprocess.run(["xdotool", "key", chord], check=True, timeout=5)

    trace_file = directory / "frames.tsv"
    try:
        start([
            "weston", "-B", "x11", "--renderer=pixman", "--shell=kiosk-shell.so",
            "--width=1100", "--height=740", "--no-config", "--idle-time=0", "--socket=bench-parent",
        ], "weston", env)
        wait_for(lambda: (runtime / "bench-parent").is_socket(), "Weston")
        compositor = start([
            str(wm), "--nested", "--verbose", "--config", str(config), "--frame-trace", str(trace_file),
        ], "compositor", dict(env, WAYLAND_DISPLAY="bench-parent", WLR_RENDERER="pixman"))
        wm_log = directory / "compositor.log"

        def socket_name():
            for line in wm_log.read_text(errors="replace").splitlines():
                if line.startswith("WAYLAND_DISPLAY="):
                    return line.partition("=")[2]
            return None

        wait_for(socket_name, "the compositor socket")
        window = subprocess.check_output(
            ["xdotool", "search", "--sync", "--onlyvisible", "--class", "weston"],
            text=True, timeout=10,
        ).splitlines()[0]
        subprocess.run(["xdotool", "windowfocus", window, "mousemove", "--window", window, "550", "370"],
                       check=True, timeout=5)
        time.sleep(0.8)
        empty_range, empty = measure_idle(compositor.pid, idle_seconds)

        client_env = dict(env, WAYLAND_DISPLAY=socket_name())
        for index in range(clients):
            app = "bench.one" if index % 2 == 0 else "bench.two"
            start(["foot", "-c", "/dev/null", "-a", app, "sleep", "infinity"], f"foot-{index}", client_env)
        wait_for(lambda: wm_log.read_text(errors="replace").count("Mapped bench.") >= clients,
                 f"{clients} Foot windows")
        # Display both workspaces before measuring so each run warms both sets of client buffers.
        key("super+2")
        time.sleep(0.7)
        key("super+1")
        time.sleep(0.7)
        tiled_range, tiled = measure_idle(compositor.pid, idle_seconds)

        switch_ranges = []
        for index in range(switches):
            start_ns = time.monotonic_ns()
            key("super+2" if index % 2 == 0 else "super+1")
            time.sleep(0.4)
            switch_ranges.append((start_ns, time.monotonic_ns()))

        compositor.terminate()
        if compositor.wait(timeout=6) != 0:
            raise RuntimeError(f"Compositor shutdown failed. See {wm_log}")
    finally:
        for process in reversed(processes):
            if process.poll() is None:
                process.terminate()
        for process in reversed(processes):
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=3)

    with trace_file.open() as trace:
        rows = list(csv.DictReader(trace, delimiter="\t"))
    transitions = summarize(rows, switch_ranges)
    if transitions["submitted"] < switches or transitions["presented"] == 0 or transitions["failed"] != 0:
        raise RuntimeError(f"Workspace switches did not render as expected. See {wm_log}")
    result = {
        "preset": preset, "windows": clients, "idle_seconds": idle_seconds, "workspace_switches": switches,
        "empty_idle": {**empty, **summarize(rows, [empty_range])},
        "tiled_idle": {**tiled, **summarize(rows, [tiled_range])},
        "switching": transitions,
    }
    # Remove the private sockets, leaving the experiment logs available.
    runtime.rmdir()
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compositor", type=Path)
    parser.add_argument("results", type=Path, help="new directory for the run logs and results")
    parser.add_argument("--clients", type=int, default=24)
    parser.add_argument("--idle-seconds", type=float, default=4)
    parser.add_argument("--switches", type=int, default=14)
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--preset", choices=("dark", "low-effects"), default="dark")
    args = parser.parse_args()
    if not os.environ.get("DISPLAY"):
        parser.error("run under xvfb-run")
    if not (2 <= args.clients <= 64 and args.runs >= 1 and args.switches >= 2 and args.idle_seconds > 0):
        parser.error("use 2–64 clients, positive idle time, at least two switches and one run")
    wm = args.compositor.resolve(strict=True)
    directory = args.results.resolve()
    directory.mkdir()
    results = []
    for run in range(args.runs):
        result = benchmark(wm, directory / f"run-{run + 1}", args.clients, args.idle_seconds,
                           args.switches, args.preset)
        results.append(result)
        print(json.dumps(result), flush=True)
    (directory / "results.json").write_text(json.dumps(results, indent=2) + "\n")


if __name__ == "__main__":
    main()
