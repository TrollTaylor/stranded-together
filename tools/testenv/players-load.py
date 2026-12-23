#!/usr/bin/env python3
"""What more players cost: the phases of a players-load-8 or players-fakes-4 run next to each other, and the load gate's verdict.

  python tools/testenv/players-load.py <run folder>

Reads the two games' logs ('[auto] LOAD PHASE <n> fakes' starts a phase; '[perf] 60 s spread', '[link] stats 10s', the
players' '10s' lines) and resources.csv with progress.jsonl (memory). The gate (docs/hidden-testing.md "Fake guests"): in every
phase the mod's tick has a median at most 2.0 ms above phase 0's and a p99 under 8 ms, the host's GPU memory is at most 1.5 GB
above phase 0's, every fake's body is live with no torn, rejected or failed write, no player's body is taken for a story NPC, and
nobody is lost. Frame times are printed
for reading: they are the whole game's, and two games share this PC's GPU. Exit code: 0 the gate holds, 1 it does not, 2 no data.
"""
import csv
import json
import pathlib
import re
import statistics
import sys

PHASE = re.compile(r"\[auto\] LOAD PHASE (\d+) fakes")
SPREAD = re.compile(r"\[perf\] 60 s spread \(hidden runs\): mod tick p50 ([\d.]+) p95 ([\d.]+) p99 ([\d.]+) ms; frame p50 ([\d.]+) p95 ([\d.]+) p99 ([\d.]+) ms")
STATS = re.compile(r"\[link\] stats 10s: .* tx ([\d.]+) KB/s \(frames ([\d.]+)")
BODY = re.compile(r"\[players\] .* 10s: '([^']*)' body '([^']*)' (live|none) at .*\| torn \+(\d+) rejects \+(\d+) aba \+(\d+) wpm \+(\d+) faults (\d+)")
LIVE = re.compile(r"\[real\d+\] '[^']*' is live: entity ([0-9A-F]+)")
GUARD = re.compile(r"\[double\] guard on .*\(entity ([0-9A-F]+)\)")
LOST = re.compile(r"\[link\] (guest \d+ lost|lost )")


def phases_of(log):
    """[(fakes, {spread, tx, bodies, lost})] in order; a phase ends where the scenario does something else (its windows are done)."""
    out = []
    for line in log.read_text(encoding="utf-8", errors="replace").splitlines():
        m = PHASE.search(line)
        if m:
            out.append((int(m[1]), {"spread": [], "tx": [], "bodies": {}, "bad": 0, "lost": 0, "lost_now": 0}))
            continue
        if not out:
            continue
        p = out[-1][1]
        if m := SPREAD.search(line):
            p["spread"].append([float(x) for x in m.groups()])
            p["lost"] += p["lost_now"]
            p["lost_now"] = 0
        elif m := STATS.search(line):
            p["tx"].append(float(m[1]))
        elif m := BODY.search(line):
            p["bodies"].setdefault(m[1], []).append((m[2], m[3] == "live"))
            p["bad"] += sum(int(x) for x in m.groups()[3:])
        elif LOST.search(line):
            p["lost_now"] += 1  # counts when another minute ends after it: what the scenario does after the phase is no loss
    return out


def taken_for_npcs(log):
    """The further players' bodies that the story NPC guard took for an NPC (the first partner then shows as a porter)."""
    text = log.read_text(encoding="utf-8", errors="replace")
    ours = set(LIVE.findall(text))
    return [e for e in GUARD.findall(text) if e in ours]


def gpu_of(run):
    """fakes -> {game: median dedicated GPU MB} over each phase's minutes."""
    marks = []
    for line in (run / "progress.jsonl").read_text(encoding="utf-8", errors="replace").splitlines():
        try:
            e = json.loads(line)
        except ValueError:
            continue
        if e.get("event") == "step":
            m = re.search(r"log LOAD PHASE (\d+) fakes", e.get("step", ""))
            if m:
                marks.append([int(m[1]), e["t"], None])
            elif marks and "60 s spread" in e.get("step", ""):
                marks[-1][2] = e["t"]
    with open(run / "resources.csv", newline="") as f:
        rows = list(csv.DictReader(f))
    out = {}
    for fakes, start, end in marks:
        if end is None:
            continue
        for game in ("host", "guest", "fakes"):
            mine = [r for r in rows if r["game"] == game and start <= float(r["t_s"]) <= end]
            if mine:
                out.setdefault(fakes, {})[game] = (
                    statistics.median(float(r["gpu_dedicated_mb"]) for r in mine),
                    statistics.median(float(r["private_mb"]) for r in mine),
                )
    return out


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    run = pathlib.Path(sys.argv[1])
    games = {"host": run / "game" / "stranded_together.log", "guest": run / "guest" / "game" / "stranded_together.log"}
    memory = gpu_of(run)
    problems = []
    seen = False
    for game, log in games.items():
        if not log.exists():
            continue
        phases = phases_of(log)
        base = next((p for n, p in phases if n == 0 and p["spread"]), None)
        print(f"{game}:")
        print("  fakes  windows  mod tick p50 / p99 ms   frame p50 / p99 ms   upload KB/s   GPU MB   private MB   bodies live")
        for n, p in phases:
            if not p["spread"]:
                continue
            seen = True
            tick50, tick99 = max(s[0] for s in p["spread"]), max(s[2] for s in p["spread"])
            frame50, frame99 = statistics.median(s[3] for s in p["spread"]), max(s[5] for s in p["spread"])
            gpu, private = memory.get(n, {}).get(game, (0, 0))
            alive = [name for name, seen_ in p["bodies"].items() if seen_ and seen_[-1][1] and name.startswith("Fake ")]
            tx = statistics.median(p["tx"]) if p["tx"] else 0
            print(f"  {n:5}  {len(p['spread']):7}  {tick50:9.1f} / {tick99:<9.1f}  {frame50:8.1f} / {frame99:<8.1f}  {tx:11.1f}  {gpu:7.0f}  {private:11.0f}   {len(alive)}")
            where = f"{game}, {n} fakes"
            if tick99 >= 8:
                problems.append(f"{where}: the mod's tick p99 is {tick99} ms (under 8)")
            if base and tick50 - max(s[0] for s in base["spread"]) > 2.0:
                problems.append(f"{where}: the mod's tick median is {tick50 - max(s[0] for s in base['spread']):.1f} ms above no fakes (2.0)")
            if len(alive) < n:
                problems.append(f"{where}: {len(alive)} of {n} bodies are live")
            if p["bad"]:
                problems.append(f"{where}: {p['bad']} torn, rejected or failed writes")
            if p["lost"]:
                problems.append(f"{where}: {p['lost']} link(s) lost")
            zero = memory.get(0, {}).get(game)
            if game == "host" and zero and gpu - zero[0] > 1536:
                problems.append(f"{where}: {gpu - zero[0]:.0f} MB more GPU memory than with no fakes (1536)")
        for e in taken_for_npcs(log):
            problems.append(f"{game}: the story NPC guard took a player's body ({e}) for an NPC")
        if phases and not base:
            problems.append(f"{game}: no minute without fakes to compare with")
    fakes = {n: m["fakes"][1] for n, m in memory.items() if "fakes" in m}
    if fakes:
        print("the fakes' own process: " + ", ".join(f"{n}: {mb:.0f} MB" for n, mb in fakes.items()))
    if not seen:
        print("no phase with a whole minute in this run")
        return 2
    print("the load gate: " + ("holds" if not problems else "does NOT hold"))
    for p in problems:
        print("  " + p)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
