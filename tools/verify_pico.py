#!/usr/bin/env python3
"""Verify a PicoLoco Pico 2 W on the LAN (NFR-2, AD-3, AD-4, AD-8, AD-10, AD-11).

Usage:
  python3 tools/verify_pico.py soak [--host HOST] [--out DIR] [--hours 48]
      [--read-every 2.5] [--diag-every 15] [--command-every 600]
  python3 tools/verify_pico.py hang [--host HOST] [--out DIR] [--timeout 120]
  python3 tools/verify_pico.py report DIR
  python3 tools/verify_pico.py slots DUMP

soak    The endurance run. It reads GET /api/state every --read-every
        seconds, as an open console does, which keeps the Pico polling
        Spotify; samples GET /api/diag every --diag-every seconds; and every
        --command-every seconds (0: never) reads GET /api/state once more
        and, when that read shows a volume the Pico can set, posts
        POST /api/volume?percent=<that level>, which sounds the same. A
        command whose read fails, or whose volume can't be set, is skipped.
        It appends each sample to DIR/samples.jsonl as it goes, and Ctrl-C
        ends it early. Then it writes DIR/report.json and DIR/report.md, and
        prints report.md.
hang    The watchdog check, on a Debug build. It reads GET /api/diag, posts
        POST /api/debug/hang, then polls GET /api/diag every second until a
        reply's uptime is below the time since the 202, for up to --timeout
        seconds. It writes DIR/hang.json and prints a summary.
report  Rebuilds DIR/report.json and DIR/report.md from DIR/samples.jsonl,
        and prints report.md.
slots   Decodes the two config sectors (AD-8) in DUMP, which
        `picotool save -r 0x103FD000 0x103FF000 DUMP` saves from a Pico in
        BOOTSEL mode, for the power-cut check: it prints each slot's state
        and the newest valid record, never the refresh token, its length or
        the generation, and writes no file.

A soak is FAIL when the Pico rebooted (its uptime dropped, its reset_reason
changed, or its uptime advanced more than 30 s less than the wall clock),
its peak RAM went over 400 KiB, its heap kept growing (at one connection
shape, the lowest heap in use rose more than 4096 bytes from the second
quarter to the third, and again from the third to the last), or within one
diagnostics sample two upstream requests overlapped or polls came faster
than their schedule. Otherwise it is INCOMPLETE when it stopped early
(Ctrl-C, no end line, or more than 1 ms short of the hours requested); saw
no successful command, playback poll or device poll; went longer than a
request kind's cap without a success of that kind, counting from the run's
start to its end (renewals 3900 s, playback and device polls 600 s each,
commands three times --command-every, or 1800 s when it is 0); had more
than 1% of its state reads fail; saw no successful diagnostics sample, or
more than 600 s without one; or found no connection shape in all three of
the second, third and last quarters, so growth is unmeasured. Otherwise it
is PASS. A hang is PASS when the Pico comes back with the reset reason
"watchdog". soak, hang and report exit 0 only for PASS; slots exits 0 once
it has decoded the dump.

DIR defaults to build/verify_pico/<soak|hang>-<UTC YYYYmmddTHHMMSSZ>. Each
request times out after 5 s, or 2 s while hang waits for the reboot. The
files hold only what /api/state, /api/diag and the tool's own requests
return, and none of them holds a credential. A slots DUMP does hold the
refresh token in plain text: keep it private, and delete it after use.
"""

from __future__ import annotations

import argparse
import datetime
import http.client
import json
import math
import socket
import struct
import sys
import time
import zlib
from pathlib import Path
from typing import Any, Callable, Dict, Iterator, List, Optional, Tuple

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_HOST = "picoloco.local"
MDNS_NAME = "picoloco.local"

REQUEST_TIMEOUT_S = 5.0
REBOOT_POLL_TIMEOUT_S = 2.0
HANG_POLL_INTERVAL_S = 1.0
PROGRESS_EVERY_S = 300.0

RAM_BUDGET_BYTES = 409_600  # AD-10: peak RAM within 400 KiB
SRAM_BYTES = 532_480  # NFR-1: the RP2350's 520 KiB
# Two MG_IO_SIZE steps. Mongoose keeps a reused connection's buffers at the
# size of its largest reply so far, so the lowest heap in use at one
# connection shape can step up once, by any amount, and stay there; a leak
# keeps rising. So the heap grows only when it rises by more than this from
# the second quarter to the third, and again from the third to the last.
GROWTH_TOLERANCE_BYTES = 4_096
REBOOT_SLACK_MS = 30_000
PLAYBACK_DELAY_MS = 2_500  # core::Poller::kPollDelayMs
DEVICES_DELAY_MS = 10_000  # core::Poller::kDevicesDelayMs
MAX_DIAG_GAP_S = 600.0
# The longest a request kind may go without a success, above the firmware's
# cadence plus its retry backoff (at most 60 s). A renewal is due about every
# 3300 s, 300 s before each 3600 s token expires (core::TokenManager), and
# polls come every 2.5 s and 10 s while a reader reads.
CAPS_S = {"playback": 600.0, "devices": 600.0, "renewal": 3_900.0}
# Commands: three periods of --command-every, so two failed or skipped ones
# in a row still pass; without the tool's commands, 1800 s.
COMMAND_CAP_PERIODS = 3
NO_COMMANDS_CAP_S = 1_800.0
MAX_FAILED_READS_PERCENT = 1
# A run ended this many ms or fewer before the hours requested still ran to
# its end: its t is rounded to whole milliseconds.
STOPPED_EARLY_SLACK_MS = 1

# The A/B config store (AD-8), as `picotool save -r 0x103FD000 0x103FF000`
# saves it: slot A (flash 0x3FD000), then slot B (0x3FE000).
SLOTS_DUMP_BYTES = 8_192
SLOT_BYTES = 4_096
SLOT_NAMES = ("A", "B")
# core::ConfigRecord: magic u32, layout version u16, token length u16,
# sequence u32, generation (32 bytes), token (512 bytes), then the IEEE CRC-32
# of the 556 bytes before it, little-endian.
RECORD_MAGIC = 0x50434C43
RECORD_LAYOUT_VERSION = 1
RECORD_SIZE = 560
RECORD_HEAD = struct.Struct("<IHHI")
RECORD_CRC_OFFSET = 556
TOKEN_CAPACITY = 512

PASS = "PASS"
FAIL = "FAIL"
INCOMPLETE = "INCOMPLETE"

KINDS = ("playback", "devices", "renewal", "command")
KIND_LABELS = {
    "playback": "playback poll (GET /v1/me/player)",
    "devices": "device poll (GET /v1/me/player/devices)",
    "renewal": "renewal (POST /api/token)",
    "command": "command (PUT or POST /v1/…)",
}
MEMORY_FIELDS = ("static_bytes", "stack_high_water_bytes", "heap_high_water_bytes", "heap_in_use_bytes")

Diag = Dict[str, Any]
Sample = Tuple[float, Diag]
Record = Dict[str, Any]


class RequestError(Exception):
    """A request that got no usable reply."""


class UsageError(Exception):
    """Something to fix before the tool can run."""


# --- Analysis: pure functions over the samples --------------------------------


def is_int(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def outcome_problem(outcome: Any) -> Optional[str]:
    if not isinstance(outcome, dict):
        return "an upstream outcome is not an object"
    for field in ("at_ms", "duration_ms"):
        if not is_int(outcome.get(field)):
            return f"an upstream outcome has no integer {field}"
    for field in ("method", "path"):
        if not isinstance(outcome.get(field), str):
            return f"an upstream outcome has no {field}"
    if outcome.get("status") is not None and not is_int(outcome.get("status")):
        return "an upstream outcome's status is not an integer"
    if outcome.get("failure") is not None and not isinstance(outcome.get("failure"), str):
        return "an upstream outcome's failure is not text"
    return None


def diag_problem(diag: Any) -> Optional[str]:
    """Why a GET /api/diag reply cannot be analyzed, or None."""
    if not isinstance(diag, dict):
        return "the report is not an object"
    if not is_int(diag.get("uptime_ms")):
        return "the report has no integer uptime_ms"
    if not isinstance(diag.get("reset_reason"), str):
        return "the report has no reset_reason"
    memory = diag.get("memory")
    if not isinstance(memory, dict) or not all(is_int(memory.get(field)) for field in MEMORY_FIELDS):
        return "the report has no complete memory object"
    connections = diag.get("connections")
    if not isinstance(connections, dict) or not all(
        is_int(connections.get(field)) for field in ("inbound", "outbound")
    ):
        return "the report has no complete connections object"
    upstream = diag.get("upstream")
    if not isinstance(upstream, list):
        return "the report has no upstream list"
    for outcome in upstream:
        problem = outcome_problem(outcome)
        if problem is not None:
            return problem
    return None


def outcome_kind(outcome: Dict[str, Any]) -> Optional[str]:
    method, path = outcome["method"], outcome["path"]
    if method == "GET" and path == "/v1/me/player":
        return "playback"
    if method == "GET" and path == "/v1/me/player/devices":
        return "devices"
    if method == "POST" and path == "/api/token":
        return "renewal"
    if method in ("PUT", "POST") and path.startswith("/v1/"):
        return "command"
    return None


def succeeded(outcome: Dict[str, Any]) -> bool:
    status = outcome.get("status")
    return is_int(status) and 200 <= status < 300


def unsuccessful(outcome: Dict[str, Any]) -> bool:
    status = outcome.get("status")
    return outcome.get("failure") is not None or (is_int(status) and status >= 400)


def outcome_key(outcome: Dict[str, Any]) -> tuple:
    return (
        outcome["at_ms"],
        outcome["method"],
        outcome["path"],
        outcome.get("status"),
        outcome.get("failure"),
        outcome["duration_ms"],
    )


def window_overlaps(outcomes: List[Dict[str, Any]]) -> List[Dict[str, Any]]:
    """Outcomes sent before the one before them was recorded (AD-4)."""
    found = []
    for previous, outcome in zip(outcomes, outcomes[1:]):
        sent_ms = outcome["at_ms"] - outcome["duration_ms"]
        if sent_ms < previous["at_ms"]:
            found.append(
                {
                    "method": outcome["method"],
                    "path": outcome["path"],
                    "sent_ms": sent_ms,
                    "at_ms": outcome["at_ms"],
                    "previous_method": previous["method"],
                    "previous_path": previous["path"],
                    "previous_at_ms": previous["at_ms"],
                }
            )
    return found


def window_pace(outcomes: List[Dict[str, Any]]) -> List[Dict[str, Any]]:
    """The poll kinds of one window that came faster than their schedule
    (AD-3): k polls need (k - 1) delays, and each command or unsuccessful
    outcome may bring one forward."""
    if not outcomes:
        return []
    first = outcomes[0]
    span_ms = max(0, outcomes[-1]["at_ms"] - (first["at_ms"] - first["duration_ms"]))
    allowance = sum(1 for outcome in outcomes if outcome_kind(outcome) == "command") + sum(
        1 for outcome in outcomes if unsuccessful(outcome)
    )
    found = []
    for kind, delay_ms in (("playback", PLAYBACK_DELAY_MS), ("devices", DEVICES_DELAY_MS)):
        polls = sum(1 for outcome in outcomes if outcome_kind(outcome) == kind)
        allowed = span_ms // delay_ms + 1 + allowance
        if polls > allowed:
            found.append(
                {"kind": kind, "polls": polls, "allowed": allowed, "span_ms": span_ms, "allowance": allowance}
            )
    return found


def find_reboots(samples: List[Sample]) -> Tuple[List[int], List[Dict[str, Any]]]:
    """The boot of each sample, counting from 0, and the reboots. Taken in
    file order, a sample shows a reboot when its uptime is below the previous
    sample's, which never happens within a boot, however short the boot loop;
    when its reset_reason differs from the previous sample's, as the Pico
    reads it once per boot; or when its uptime advanced less than the wall
    clock, by more than 30 s, since then."""
    boots: List[int] = []
    reboots: List[Dict[str, Any]] = []
    boot = 0
    for index, (t, diag) in enumerate(samples):
        if index > 0:
            previous_t, previous = samples[index - 1]
            expected_ms = previous["uptime_ms"] + (t - previous_t) * 1000
            if (
                diag["uptime_ms"] < previous["uptime_ms"]
                or diag["reset_reason"] != previous["reset_reason"]
                or diag["uptime_ms"] + REBOOT_SLACK_MS < expected_ms
            ):
                boot += 1
                reboots.append(
                    {
                        "t": t,
                        "uptime_ms": diag["uptime_ms"],
                        "reset_reason": diag["reset_reason"],
                        "previous_t": previous_t,
                        "previous_uptime_ms": previous["uptime_ms"],
                    }
                )
        boots.append(boot)
    return boots, reboots


def peak_ram(samples: List[Sample]) -> Optional[Dict[str, Any]]:
    """The sample with the most static + stack high-water + heap high-water."""
    peak = None
    for t, diag in samples:
        memory = diag["memory"]
        total = memory["static_bytes"] + memory["stack_high_water_bytes"] + memory["heap_high_water_bytes"]
        if peak is None or total > peak["peak_bytes"]:
            peak = {
                "peak_bytes": total,
                "t": t,
                "static_bytes": memory["static_bytes"],
                "stack_high_water_bytes": memory["stack_high_water_bytes"],
                "heap_high_water_bytes": memory["heap_high_water_bytes"],
            }
    return peak


def heap_growth(samples: List[Sample]) -> Dict[str, Any]:
    """For each (inbound, outbound) connection shape present in the second,
    the third and the last quarter of the samples' time, its lowest heap in
    use in each and the two rises between them, and the heap high-water mark
    at mid-run and at the end. A shape grows when its lowest heap in use
    rises more than GROWTH_TOLERANCE_BYTES from the second quarter to the
    third, and again from the third to the last; a single rise is a buffer
    that grew once and stays."""
    growth: Dict[str, Any] = {
        "tolerance_bytes": GROWTH_TOLERANCE_BYTES,
        "shapes": [],
        "mid_run": None,
        "end": None,
    }
    if not samples:
        return growth
    first_t, last_t = samples[0][0], samples[-1][0]
    middle_t = first_t + (last_t - first_t) / 2
    middle = [sample for sample in samples if sample[0] <= middle_t][-1]
    for name, (t, diag) in (("mid_run", middle), ("end", samples[-1])):
        growth[name] = {"t": t, "heap_high_water_bytes": diag["memory"]["heap_high_water_bytes"]}
    if last_t <= first_t:
        return growth
    quarter = (last_t - first_t) / 4
    # The lowest heap in use at each shape in the second, third and last quarters.
    lowest: Tuple[Dict[tuple, int], ...] = ({}, {}, {})
    for t, diag in samples:
        index = min(3, int((t - first_t) / quarter))
        if index < 1:
            continue
        shape = (diag["connections"]["inbound"], diag["connections"]["outbound"])
        heap = diag["memory"]["heap_in_use_bytes"]
        quarter_lowest = lowest[index - 1]
        quarter_lowest[shape] = min(quarter_lowest.get(shape, heap), heap)
    second, third, last = lowest
    for shape in sorted(set(second) & set(third) & set(last)):
        rise_to_third = third[shape] - second[shape]
        rise_to_last = last[shape] - third[shape]
        growth["shapes"].append(
            {
                "inbound": shape[0],
                "outbound": shape[1],
                "second_quarter_lowest_bytes": second[shape],
                "third_quarter_lowest_bytes": third[shape],
                "last_quarter_lowest_bytes": last[shape],
                "rise_to_third_bytes": rise_to_third,
                "rise_to_last_bytes": rise_to_last,
                "growing": rise_to_third > GROWTH_TOLERANCE_BYTES and rise_to_last > GROWTH_TOLERANCE_BYTES,
            }
        )
    return growth


def coverage_gaps(samples: List[Sample], boots: List[int]) -> List[Dict[str, Any]]:
    """Windows that share none of the outcomes of the previous non-empty
    window of the same boot, full or not: twenty or more requests came
    between the two samples, so some may have gone unseen."""
    gaps = []
    previous: Optional[Tuple[int, float, set]] = None  # Boot, t and outcome keys.
    for (t, diag), boot in zip(samples, boots):
        keys = {outcome_key(outcome) for outcome in diag["upstream"]}
        if previous is not None and previous[0] == boot and not keys & previous[2]:
            gaps.append({"t": t, "previous_t": previous[1]})
        if keys:
            previous = (boot, t, keys)
    return gaps


def count_into(counts: Dict[str, int], name: str) -> None:
    counts[name] = counts.get(name, 0) + 1


def distinct_outcomes(samples: List[Sample], boots: List[int]) -> Iterator[Tuple[float, Diag, Dict[str, Any]]]:
    """Each outcome once, from the first sample that holds it, as (that
    sample's t, its report, the outcome). Within a boot, an outcome with
    every field the same is the same outcome."""
    seen = set()
    for (t, diag), boot in zip(samples, boots):
        for outcome in diag["upstream"]:
            key = (boot,) + outcome_key(outcome)
            if key not in seen:
                seen.add(key)
                yield t, diag, outcome


def request_totals(samples: List[Sample], boots: List[int]) -> Tuple[Dict[str, Any], Dict[str, Any]]:
    """Each request kind's distinct outcomes, counted as succeeded or
    unsuccessful, and the prototype observations they hold."""
    totals: Dict[str, Any] = {kind: {"succeeded": 0, "unsuccessful": 0} for kind in KINDS}
    totals["distinct_outcomes"] = 0
    hosts: Dict[str, Any] = {
        "accounts": {"answered": 0, "statuses": {}},
        "api": {"answered": 0, "statuses": {}},
    }
    player: Dict[str, Any] = {"ok_200": 0, "unsuccessful": {}}
    for _, _, outcome in distinct_outcomes(samples, boots):
        totals["distinct_outcomes"] += 1
        kind = outcome_kind(outcome)
        if kind is not None:
            if succeeded(outcome):
                totals[kind]["succeeded"] += 1
            elif unsuccessful(outcome):
                totals[kind]["unsuccessful"] += 1
        status = outcome.get("status")
        host = "accounts" if kind == "renewal" else "api" if outcome["path"].startswith("/v1/") else None
        if host is not None and status is not None:
            hosts[host]["answered"] += 1
            count_into(hosts[host]["statuses"], str(status))
        if kind == "playback":
            if status == 200:
                player["ok_200"] += 1
            elif unsuccessful(outcome):
                count_into(player["unsuccessful"], outcome.get("failure") or f"http_{status}")
    return totals, {"accounts": hosts["accounts"], "api": hosts["api"], "player": player}


def success_times(samples: List[Sample], boots: List[int]) -> Dict[str, List[float]]:
    """Each request kind's distinct successful outcomes, on the run's clock:
    the t of the first sample that holds one, less how long before that
    sample's uptime it was recorded."""
    times: Dict[str, List[float]] = {kind: [] for kind in KINDS}
    for t, diag, outcome in distinct_outcomes(samples, boots):
        kind = outcome_kind(outcome)
        if kind is not None and succeeded(outcome):
            times[kind].append(t - (diag["uptime_ms"] - outcome["at_ms"]) / 1000)
    return times


def command_cap_s(command_every_s: float) -> float:
    return COMMAND_CAP_PERIODS * command_every_s if command_every_s > 0 else NO_COMMANDS_CAP_S


def longest_stretch(times: List[float], length_s: float) -> Dict[str, float]:
    """The longest stretch between consecutive points of the run's start,
    `times` clamped to the run, and its end; an earlier one on a tie."""
    end_s = max(length_s, 0.0)
    points = [0.0] + sorted(min(max(time, 0.0), end_s) for time in times) + [end_s]
    start, stop = max(zip(points, points[1:]), key=lambda pair: pair[1] - pair[0])
    return {"stretch_s": round(stop - start, 3), "from_t": round(start, 3), "to_t": round(stop, 3)}


def continuity(times: Dict[str, List[float]], length_s: float, command_every_s: float) -> Dict[str, Any]:
    """Each request kind's longest stretch without a success, against its cap."""
    result: Dict[str, Any] = {}
    for kind in KINDS:
        cap_s = command_cap_s(command_every_s) if kind == "command" else CAPS_S[kind]
        stretch = longest_stretch(times[kind], length_s)
        result[kind] = dict(stretch, cap_s=cap_s, over_cap=stretch["stretch_s"] > cap_s)
    return result


def spotify_statuses(samples: List[Sample]) -> Dict[str, int]:
    """How many samples showed each `spotify` status, in the order they first
    appeared."""
    counts: Dict[str, int] = {}
    for _, diag in samples:
        status = diag.get("spotify")
        count_into(counts, status if isinstance(status, str) else "(none)")
    return counts


def failed_reads_percent(reads_ok: Any, reads_failed: Any) -> Optional[float]:
    """The share of failed state reads, or None when it is unknown."""
    if not (is_int(reads_ok) and is_int(reads_failed)) or reads_ok + reads_failed <= 0:
        return None
    return round(100 * reads_failed / (reads_ok + reads_failed), 3)


def longest_gap(sample_times: List[float], length_s: float) -> float:
    """The longest time without a successful sample, from the run's start
    to its end."""
    points = [0.0] + sample_times + [max(length_s, sample_times[-1] if sample_times else 0.0)]
    return max(later - earlier for earlier, later in zip(points, points[1:]))


def own_commands(records: List[Record]) -> Dict[str, Any]:
    commands: Dict[str, Any] = {
        "sent": 0,
        "accepted": 0,
        "refused": 0,
        "unanswered": 0,
        "skipped": 0,
        "skipped_reasons": {},
    }
    for record in records:
        command = record.get("command")
        if not isinstance(command, dict):
            continue
        if "skipped" in command:
            commands["skipped"] += 1
            count_into(commands["skipped_reasons"], str(command["skipped"]))
            continue
        commands["sent"] += 1
        status = command.get("status")
        if status == 202:
            commands["accepted"] += 1
        elif status is None:
            commands["unanswered"] += 1
        else:
            commands["refused"] += 1
    return commands


def analyze(records: List[Record]) -> Dict[str, Any]:
    """The soak report for the records of one samples.jsonl."""
    run = next((record["run"] for record in records if isinstance(record.get("run"), dict)), None)
    if run is None:
        raise ValueError("no run line")
    end = next((record["end"] for record in reversed(records) if isinstance(record.get("end"), dict)), None)
    samples: List[Sample] = []
    diag_failed = 0
    last_t = 0.0
    for record in records:
        t = record.get("t")
        if not isinstance(t, (int, float)) or isinstance(t, bool):
            continue
        last_t = max(last_t, float(t))
        if "diag" in record and diag_problem(record["diag"]) is None:
            samples.append((float(t), record["diag"]))
        elif "diag" in record or "diag_error" in record:
            diag_failed += 1
    hours = float(run.get("hours") or 0)
    length_s = float(end["t"]) if end is not None and isinstance(end.get("t"), (int, float)) else last_t
    # t is rounded to whole milliseconds, so a run within one of the hours
    # requested ran to its end.
    short = round(hours * 3_600_000) - round(length_s * 1000) > STOPPED_EARLY_SLACK_MS
    stopped_early = end is None or bool(end.get("stopped_early")) or short
    reads_ok = end.get("reads_ok") if end is not None else None
    reads_failed = end.get("reads_failed") if end is not None else None
    reads_failed_percent = failed_reads_percent(reads_ok, reads_failed)

    failures: List[str] = []
    shortfalls: List[str] = []

    boots, reboots = find_reboots(samples)
    for reboot in reboots:
        failures.append(
            f"it rebooted before t={reboot['t']:.1f} s: uptime {reboot['uptime_ms']} ms, "
            f"reset_reason {reboot['reset_reason']}"
        )

    ram = peak_ram(samples)
    if ram is not None and ram["peak_bytes"] > RAM_BUDGET_BYTES:
        failures.append(
            f"peak RAM {ram['peak_bytes']} bytes at t={ram['t']:.1f} s is over the 400 KiB budget "
            f"of {RAM_BUDGET_BYTES} bytes"
        )

    growth = heap_growth(samples)
    for shape in growth["shapes"]:
        if shape["growing"]:
            failures.append(
                f"the heap keeps growing: at {shape['inbound']} inbound and {shape['outbound']} outbound "
                f"connections, the lowest heap in use rose {shape['rise_to_third_bytes']} bytes from the "
                f"second quarter to the third and {shape['rise_to_last_bytes']} bytes from the third to the "
                f"last, each over the {GROWTH_TOLERANCE_BYTES}-byte tolerance"
            )

    overlaps: List[Dict[str, Any]] = []
    seen_overlaps = set()
    pace: List[Dict[str, Any]] = []
    for (t, diag), boot in zip(samples, boots):
        for overlap in window_overlaps(diag["upstream"]):
            key = (boot, overlap["at_ms"], overlap["sent_ms"], overlap["previous_at_ms"])
            if key not in seen_overlaps:
                seen_overlaps.add(key)
                overlaps.append(dict(overlap, t=t))
        for violation in window_pace(diag["upstream"]):
            pace.append(dict(violation, t=t))
    if overlaps:
        first = overlaps[0]
        failures.append(
            f"overlapping upstream requests: {len(overlaps)}, the first in the sample at "
            f"t={first['t']:.1f} s, where {first['method']} {first['path']} was sent at "
            f"{first['sent_ms']} ms, before {first['previous_method']} {first['previous_path']} "
            f"ended at {first['previous_at_ms']} ms"
        )
    if pace:
        first = pace[0]
        failures.append(
            f"polls faster than the schedule in {len({violation['t'] for violation in pace})} sample(s), "
            f"the first at t={first['t']:.1f} s: "
            f"{first['polls']} {first['kind']} polls in {first['span_ms']} ms, where at most "
            f"{first['allowed']} fit, {first['allowance']} of them brought forward"
        )
    gaps = coverage_gaps(samples, boots)
    totals, prototype = request_totals(samples, boots)
    prototype["mdns"] = run.get("mdns")
    stretches = continuity(success_times(samples, boots), length_s, float(run.get("command_every") or 0))

    if stopped_early:
        shortfalls.append(f"it stopped after {length_s / 3600:.2f} h of the {hours:g} h requested")
    for kind in ("command", "playback", "devices"):
        if totals[kind]["succeeded"] == 0:
            shortfalls.append(f"no successful {KIND_LABELS[kind]}")
    for kind in KINDS:
        stretch = stretches[kind]
        if stretch["over_cap"]:
            shortfalls.append(
                f"{stretch['stretch_s']:.1f} s without a successful {KIND_LABELS[kind]}, from "
                f"t={stretch['from_t']:.1f} s to t={stretch['to_t']:.1f} s, over its cap of "
                f"{stretch['cap_s']:g} s"
            )
    # Judged in whole reads; without an end line the share is unknown.
    if reads_failed_percent is not None and reads_failed * 100 > MAX_FAILED_READS_PERCENT * (reads_ok + reads_failed):
        shortfalls.append(
            f"{reads_failed} of {reads_ok + reads_failed} state reads failed ({reads_failed_percent:g}%), "
            f"over {MAX_FAILED_READS_PERCENT}%"
        )
    if not samples:
        shortfalls.append("no successful diag sample")
    gap_s = longest_gap([t for t, _ in samples], length_s)
    if gap_s > MAX_DIAG_GAP_S:
        shortfalls.append(f"{gap_s:.1f} s without a successful diag sample, over {MAX_DIAG_GAP_S:g} s")
    if not growth["shapes"]:
        shortfalls.append(
            "no connection shape in all three of the second, third and last quarters, so growth is unmeasured"
        )

    verdict = FAIL if failures else INCOMPLETE if shortfalls else PASS
    first_sample = None
    if samples:
        first_sample = {
            "t": samples[0][0],
            "uptime_ms": samples[0][1]["uptime_ms"],
            "reset_reason": samples[0][1]["reset_reason"],
        }
    return {
        "verdict": verdict,
        "failures": failures,
        "shortfalls": shortfalls,
        "run": {
            "host": run.get("host"),
            "start": run.get("start"),
            "hours_requested": hours,
            "length_s": round(length_s, 3),
            "ended": end is not None,
            "stopped_early": stopped_early,
            "read_every_s": run.get("read_every"),
            "diag_every_s": run.get("diag_every"),
            "command_every_s": run.get("command_every"),
        },
        "samples": {
            "diag_ok": len(samples),
            "diag_failed": diag_failed,
            "reads_ok": reads_ok,
            "reads_failed": reads_failed,
            "reads_failed_percent": reads_failed_percent,
            "longest_gap_s": round(gap_s, 3),
            "first": first_sample,
        },
        "spotify_statuses": spotify_statuses(samples),
        "own_commands": own_commands(records),
        "reboots": reboots,
        "ram": {
            "peak": ram,
            "budget_bytes": RAM_BUDGET_BYTES,
            "sram_bytes": SRAM_BYTES,
        },
        "growth": growth,
        "requests": totals,
        "continuity": stretches,
        "overlaps": overlaps,
        "pace_violations": pace,
        "coverage_gaps": gaps,
        "prototype": prototype,
    }


def bullet_list(items: List[str], limit: int = 20) -> List[str]:
    if not items:
        return ["None."]
    lines = [f"- {item}" for item in items[:limit]]
    if len(items) > limit:
        lines.append(f"- … and {len(items) - limit} more, in report.json.")
    return lines


def render_markdown(report: Dict[str, Any]) -> str:
    """report.md: what report.json holds, for reading."""
    run, samples, ram, growth = report["run"], report["samples"], report["ram"], report["growth"]
    out = ["# PicoLoco soak report", "", f"**Verdict: {report['verdict']}**", ""]
    out += ["## Failures", ""] + bullet_list(report["failures"]) + [""]
    out += ["## Shortfalls", ""] + bullet_list(report["shortfalls"]) + [""]

    ending = "stopped early" if run["stopped_early"] else "ran to the end"
    if not run["ended"]:
        ending = "stopped early: samples.jsonl has no end line, so it ends at its last sample"
    commands = "no volume commands" if not run["command_every_s"] else f"a volume command every {run['command_every_s']:g} s"
    out += [
        "## Run",
        "",
        f"- Host: `{run['host']}`",
        f"- Started: {run['start']} (UTC)",
        f"- Length: {run['length_s'] / 3600:.2f} h ({run['length_s']:.1f} s) of the "
        f"{run['hours_requested']:g} h requested; it {ending}.",
        f"- Settings: state every {run['read_every_s']:g} s, diagnostics every "
        f"{run['diag_every_s']:g} s, {commands}.",
        "",
    ]

    def known(value: Any) -> str:
        return "unknown" if value is None else str(value)

    own = report["own_commands"]
    reads_share = samples["reads_failed_percent"]
    reads_share_text = "unknown" if reads_share is None else f"{reads_share:g}%"
    skipped_reasons = ", ".join(f"{reason} ×{count}" for reason, count in own["skipped_reasons"].items())
    out += [
        "## Samples",
        "",
        "| | Successful | Failed |",
        "| --- | ---: | ---: |",
        f"| Diagnostics samples (`GET /api/diag`) | {samples['diag_ok']} | {samples['diag_failed']} |",
        f"| State reads (`GET /api/state`) | {known(samples['reads_ok'])} | {known(samples['reads_failed'])} |",
        "",
        f"Share of failed state reads: {reads_share_text} (at most {MAX_FAILED_READS_PERCENT}%).",
        "",
        f"Longest time without a successful diagnostics sample: {samples['longest_gap_s']:.1f} s "
        f"(at most {MAX_DIAG_GAP_S:g} s).",
        "",
        f"The tool's volume commands, each after a fresh state read: {own['sent']} sent, "
        f"{own['accepted']} accepted with `202`, {own['refused']} refused, {own['unanswered']} "
        f"unanswered, and {own['skipped']} skipped" + (f" ({skipped_reasons})." if skipped_reasons else "."),
        "",
    ]
    if samples["first"] is not None:
        first = samples["first"]
        out += [
            f"The first sample, at t={first['t']:.1f} s, showed an uptime of {first['uptime_ms']} ms "
            f"and `reset_reason` `{first['reset_reason']}`.",
            "",
        ]

    out += ["## Spotify status", "", "How many diagnostics samples showed each `spotify` status:", ""]
    if report["spotify_statuses"]:
        out += ["| Status | Samples |", "| --- | ---: |"]
        out += [f"| `{status}` | {count} |" for status, count in report["spotify_statuses"].items()]
    else:
        out += ["No sample."]
    out += [""]

    out += ["## Reboots", ""]
    if report["reboots"]:
        out += ["| t (s) | Uptime (ms) | reset_reason |", "| ---: | ---: | --- |"]
        out += [
            f"| {reboot['t']:.1f} | {reboot['uptime_ms']} | `{reboot['reset_reason']}` |"
            for reboot in report["reboots"]
        ]
    else:
        out += ["None."]
    out += [""]

    out += ["## RAM", ""]
    peak = ram["peak"]
    if peak is None:
        out += ["No sample.", ""]
    else:
        out += [
            "| Peak | Static | Stack high-water | Heap high-water | Budget | SRAM |",
            "| ---: | ---: | ---: | ---: | ---: | ---: |",
            f"| {peak['peak_bytes']} | {peak['static_bytes']} | {peak['stack_high_water_bytes']} | "
            f"{peak['heap_high_water_bytes']} | {ram['budget_bytes']} | {ram['sram_bytes']} |",
            "",
            f"In bytes. The peak, at t={peak['t']:.1f} s, is "
            f"{100 * peak['peak_bytes'] / ram['budget_bytes']:.1f}% of the 400 KiB budget and "
            f"{100 * peak['peak_bytes'] / ram['sram_bytes']:.1f}% of the 520 KiB SRAM.",
            "",
        ]

    out += [
        "## Heap growth",
        "",
        "The lowest heap in use at each connection shape present in the second, third and last "
        "quarters, and the rises between them, in bytes. The heap keeps growing when both rises are "
        f"over {growth['tolerance_bytes']} bytes: a single rise is a connection's buffer that grew "
        "once, for a larger reply, and stays.",
        "",
    ]
    if growth["shapes"]:
        out += [
            "| Inbound | Outbound | Second quarter | Third quarter | Last quarter | Rise to third | Rise to last |",
            "| ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
        ]
        out += [
            f"| {shape['inbound']} | {shape['outbound']} | {shape['second_quarter_lowest_bytes']} | "
            f"{shape['third_quarter_lowest_bytes']} | {shape['last_quarter_lowest_bytes']} | "
            f"{shape['rise_to_third_bytes']} | {shape['rise_to_last_bytes']} |"
            for shape in growth["shapes"]
        ]
    else:
        out += ["No shape in all three quarters, so growth is unmeasured."]
    out += [""]
    if growth["mid_run"] is not None:
        out += [
            f"Heap high-water mark: {growth['mid_run']['heap_high_water_bytes']} bytes at mid-run "
            f"(t={growth['mid_run']['t']:.1f} s), {growth['end']['heap_high_water_bytes']} bytes at "
            f"the end (t={growth['end']['t']:.1f} s).",
            "",
        ]

    requests, stretches = report["requests"], report["continuity"]
    out += [
        "## Upstream requests",
        "",
        f"Distinct outcomes seen: {requests['distinct_outcomes']}.",
        "",
        "| Kind | Succeeded | Unsuccessful | Longest without a success | Cap |",
        "| --- | ---: | ---: | --- | ---: |",
    ]
    for kind in KINDS:
        stretch = stretches[kind]
        over = ", over the cap" if stretch["over_cap"] else ""
        out.append(
            f"| {KIND_LABELS[kind]} | {requests[kind]['succeeded']} | {requests[kind]['unsuccessful']} | "
            f"{stretch['stretch_s']:.1f} s, from t={stretch['from_t']:.1f} s to t={stretch['to_t']:.1f} s"
            f"{over} | {stretch['cap_s']:g} s |"
        )
    out += [
        "",
        "Each stretch runs between the run's start, the successes and the run's end; a success from "
        "before the run counts at its start.",
        "",
    ]

    out += ["## Polling discipline", "", "Overlapping upstream requests:", ""]
    out += bullet_list(
        [
            f"t={overlap['t']:.1f} s: {overlap['method']} {overlap['path']} sent at {overlap['sent_ms']} ms, "
            f"before {overlap['previous_method']} {overlap['previous_path']} ended at "
            f"{overlap['previous_at_ms']} ms"
            for overlap in report["overlaps"]
        ]
    )
    out += ["", "Polls faster than the schedule:", ""]
    out += bullet_list(
        [
            f"t={violation['t']:.1f} s: {violation['polls']} {violation['kind']} polls in "
            f"{violation['span_ms']} ms, at most {violation['allowed']} "
            f"({violation['allowance']} brought forward)"
            for violation in report["pace_violations"]
        ]
    )
    out += [
        "",
        "Coverage gaps (a window that shares none of the outcomes of the previous non-empty window of "
        "the same boot: twenty or more requests between two samples, so some may have gone unseen):",
        "",
    ]
    out += bullet_list(
        [f"between t={gap['previous_t']:.1f} s and t={gap['t']:.1f} s" for gap in report["coverage_gaps"]]
    )
    out += [""]

    prototype = report["prototype"]

    def statuses(host: Dict[str, Any]) -> str:
        return ", ".join(f"{status} ×{count}" for status, count in sorted(host["statuses"].items()))

    out += ["## Prototype observations", ""]
    for name, host, what in (
        ("accounts.spotify.com", prototype["accounts"], "renewals"),
        ("api.spotify.com", prototype["api"], "requests to /v1/…"),
    ):
        if host["answered"]:
            out.append(
                f"- `{name}` answered {host['answered']} {what} with an HTTP status ({statuses(host)}). "
                "AES-128-GCM is the only cipher the firmware offers, so each is a completed "
                "AES-128-GCM TLS exchange."
            )
        else:
            out.append(f"- `{name}`: no answer with an HTTP status was seen.")
    player = prototype["player"]
    unsuccessful_text = ", ".join(f"{name} ×{count}" for name, count in sorted(player["unsuccessful"].items()))
    out.append(
        f"- `GET /v1/me/player`: {player['ok_200']} × `200`, each a whole reply within "
        f"`MG_MAX_RECV_SIZE` (20480 bytes); unsuccessful: {unsuccessful_text or 'none'}."
    )
    mdns = prototype.get("mdns")
    if isinstance(mdns, dict) and mdns.get("addresses"):
        out.append(f"- mDNS: `{mdns.get('name')}` resolved to {', '.join(mdns['addresses'])}.")
    elif isinstance(mdns, dict):
        out.append(f"- mDNS: `{mdns.get('name')}` did not resolve: {mdns.get('error')}.")
    else:
        out.append("- mDNS: no lookup was recorded.")
    out.append("")
    return "\n".join(out)


def rebooted(uptime_ms: Any, since_accepted_ms: float) -> bool:
    """Before a reboot the uptime always exceeds the time since the 202;
    after the watchdog reset it is below it."""
    return is_int(uptime_ms) and uptime_ms < since_accepted_ms


def settable_volume(state: Any) -> Optional[int]:
    """The level a state shows, when the Pico can set it."""
    volume = state.get("volume") if isinstance(state, dict) else None
    if not isinstance(volume, dict) or volume.get("supported") is not True:
        return None
    percent = volume.get("percent")
    return percent if is_int(percent) and 0 <= percent <= 100 else None


def next_due(due: float, period: float, now: float) -> float:
    """The next slot after `due` that is still ahead of `now`; missed ones
    are skipped, not caught up."""
    missed = max(0, math.floor((now - due) / period))
    return due + period * (missed + 1)


def slot_state(record: bytes) -> Tuple[str, Optional[int]]:
    """The state of one slot from its first 560 bytes, read as
    core::ConfigRecord's layout, and its sequence when the record is valid.
    The state never holds the token, its length or the generation."""
    if record == b"\xff" * RECORD_SIZE:
        return "erased", None
    magic, layout_version, token_length, sequence = RECORD_HEAD.unpack_from(record)
    (crc,) = struct.unpack_from("<I", record, RECORD_CRC_OFFSET)
    for broken, check in (
        (magic != RECORD_MAGIC, "magic"),
        (layout_version != RECORD_LAYOUT_VERSION, "layout version"),
        (token_length > TOKEN_CAPACITY, "token length"),
        (crc != zlib.crc32(record[:RECORD_CRC_OFFSET]), "CRC"),
    ):
        if broken:
            return f"invalid ({check})", None
    return f"valid, sequence {sequence}", sequence


def decode_slots(dump: bytes) -> List[str]:
    """Each slot's state, then the newest valid record, as the firmware
    picks it: the highest sequence, and slot A on a tie."""
    lines = []
    newest: Optional[Tuple[str, int]] = None
    for index, name in enumerate(SLOT_NAMES):
        start = index * SLOT_BYTES
        state, sequence = slot_state(dump[start : start + RECORD_SIZE])
        lines.append(f"slot {name}: {state}")
        if sequence is not None and (newest is None or sequence > newest[1]):
            newest = (name, sequence)
    lines.append("no valid record" if newest is None else f"newest valid record: slot {newest[0]}, sequence {newest[1]}")
    return lines


# --- I/O -------------------------------------------------------------------------


def describe(error: BaseException) -> str:
    text = str(error)
    return f"{type(error).__name__}: {text}" if text else type(error).__name__


def http_request(host: str, method: str, path: str, timeout: float) -> Tuple[int, bytes]:
    """The status and body of one request, on its own connection."""
    connection = None
    try:
        connection = http.client.HTTPConnection(host, timeout=timeout)
        headers = (
            {"X-PicoLoco-Request": "1"}
            if method == "POST" and path.startswith("/api/")
            else {}
        )
        connection.request(
            method, path, body=b"" if method == "POST" else None, headers=headers
        )
        response = connection.getresponse()
        return response.status, response.read()
    except (OSError, http.client.HTTPException) as error:
        raise RequestError(describe(error)) from error
    finally:
        if connection is not None:
            connection.close()


def get_json(host: str, path: str, timeout: float) -> Dict[str, Any]:
    status, body = http_request(host, "GET", path, timeout)
    if status != 200:
        raise RequestError(f"HTTP {status}")
    try:
        value = json.loads(body)
    except ValueError as error:
        raise RequestError("the reply is not JSON") from error
    if not isinstance(value, dict) or value.get("v") != 1:
        raise RequestError("the reply is not a version 1 report")
    return value


def error_code(status: int, body: bytes) -> str:
    try:
        code = json.loads(body)["error"]["code"]
    except (ValueError, KeyError, TypeError):
        code = None
    return code if isinstance(code, str) else f"HTTP {status}"


def lookup_ipv4(name: str) -> Dict[str, Any]:
    try:
        found = socket.getaddrinfo(name, None, socket.AF_INET, socket.SOCK_STREAM)
    except OSError as error:
        return {"name": name, "error": describe(error)}
    return {"name": name, "addresses": sorted({str(entry[4][0]) for entry in found})}


def utc_now() -> datetime.datetime:
    return datetime.datetime.now(datetime.timezone.utc)


def output_dir(out: Optional[Path], kind: str, filename: str) -> Path:
    directory = out
    if directory is None:
        stamp = utc_now().strftime("%Y%m%dT%H%M%SZ")
        directory = REPO_ROOT / "build" / "verify_pico" / f"{kind}-{stamp}"
    if (directory / filename).exists():
        raise UsageError(f"{directory / filename} already exists; choose another --out")
    directory.mkdir(parents=True, exist_ok=True)
    return directory


def load_records(path: Path) -> List[Record]:
    records = []
    for line in path.read_text(encoding="utf-8").splitlines():
        try:
            record = json.loads(line)
        except ValueError:
            continue  # A line cut short when the run was killed mid-write.
        if isinstance(record, dict):
            records.append(record)
    return records


def write_reports(directory: Path, records: List[Record]) -> int:
    try:
        report = analyze(records)
    except ValueError as error:
        raise UsageError(f"{directory / 'samples.jsonl'} is not a soak's samples: {error}") from error
    (directory / "report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    markdown = render_markdown(report)
    (directory / "report.md").write_text(markdown, encoding="utf-8")
    print(markdown, end="")
    return 0 if report["verdict"] == PASS else 1


def soak_loop(args: argparse.Namespace, clock: Callable[[], float], write: Callable[[Record], None]) -> Record:
    duration_s = args.hours * 3600
    periods = {"read": args.read_every, "diag": args.diag_every, "command": args.command_every}
    due = {"read": 0.0, "diag": 0.0}
    if args.command_every > 0:
        due["command"] = args.command_every
    order = {"read": 0, "diag": 1, "command": 2}
    reads = {"ok": 0, "failed": 0}
    # The last state read, or None once a read has failed.
    state: Optional[Dict[str, Any]] = None
    diag_ok = diag_failed = 0
    peak = 0
    next_progress = PROGRESS_EVERY_S
    stopped_early = False

    def read_state() -> Optional[Dict[str, Any]]:
        try:
            fresh = get_json(args.host, "/api/state", REQUEST_TIMEOUT_S)
        except RequestError:
            reads["failed"] += 1
            return None
        reads["ok"] += 1
        return fresh

    try:
        while True:
            now = clock()
            if now >= duration_s:
                break
            task = min(due, key=lambda name: (due[name], order[name]))
            if due[task] > now:
                time.sleep(min(due[task], duration_s) - now)
                continue
            if task == "read":
                state = read_state()
            elif task == "diag":
                try:
                    diag = get_json(args.host, "/api/diag", REQUEST_TIMEOUT_S)
                    t = round(clock(), 3)
                    problem = diag_problem(diag)
                    if problem is not None:
                        raise RequestError(problem)
                    write({"t": t, "diag": diag})
                    diag_ok += 1
                    memory = diag["memory"]
                    peak = max(
                        peak,
                        memory["static_bytes"] + memory["stack_high_water_bytes"] + memory["heap_high_water_bytes"],
                    )
                except RequestError as error:
                    t = round(clock(), 3)
                    write({"t": t, "diag_error": str(error)})
                    diag_failed += 1
                    print(f"soak: t={t:.1f} s: GET /api/diag failed: {error}")
            else:
                # A fresh read, so that the command sets the level the output
                # has now, and never one from an older or a failed read.
                state = read_state()
                level = settable_volume(state)
                if state is None:
                    write({"t": round(clock(), 3), "command": {"skipped": "state read failed"}})
                elif level is None:
                    write({"t": round(clock(), 3), "command": {"skipped": "volume unavailable"}})
                else:
                    status: Optional[int] = None
                    error_text: Optional[str] = None
                    try:
                        status, body = http_request(
                            args.host, "POST", f"/api/volume?percent={level}", REQUEST_TIMEOUT_S
                        )
                        if status != 202:
                            error_text = error_code(status, body)
                    except RequestError as error:
                        error_text = str(error)
                    t = round(clock(), 3)
                    write({"t": t, "command": {"percent": level, "status": status, "error": error_text}})
                    answer = "no answer" if status is None else str(status)
                    detail = f" ({error_text})" if error_text else ""
                    print(f"soak: t={t:.1f} s: POST /api/volume?percent={level}: {answer}{detail}")
            due[task] = next_due(due[task], periods[task], clock())
            if clock() >= next_progress:
                next_progress = next_due(next_progress, PROGRESS_EVERY_S, clock())
                print(
                    f"soak: t={clock():.0f} s: {diag_ok} diagnostics samples ({diag_failed} failed), "
                    f"{reads['ok']} state reads ({reads['failed']} failed), peak RAM {peak} bytes"
                )
    except KeyboardInterrupt:
        stopped_early = True
    return {
        "t": round(clock(), 3),
        "reads_ok": reads["ok"],
        "reads_failed": reads["failed"],
        "stopped_early": stopped_early,
    }


def run_soak(args: argparse.Namespace) -> int:
    directory = output_dir(args.out, "soak", "samples.jsonl")
    path = directory / "samples.jsonl"
    mdns = lookup_ipv4(MDNS_NAME)
    started = utc_now()
    wall_start = time.time()
    run = {
        "host": args.host,
        "hours": args.hours,
        "read_every": args.read_every,
        "diag_every": args.diag_every,
        "command_every": args.command_every,
        "start": started.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "mdns": mdns,
    }
    print(f"soak: {args.host} for {args.hours:g} h, writing {path}; Ctrl-C ends it early")
    with path.open("x", encoding="utf-8") as samples:

        def write(record: Record) -> None:
            samples.write(json.dumps(record, separators=(",", ":")) + "\n")
            samples.flush()

        write({"run": run})
        end = soak_loop(args, lambda: time.time() - wall_start, write)
        write({"end": end})
    print(f"soak: {'stopped early' if end['stopped_early'] else 'done'} at t={end['t']:.1f} s")
    return write_reports(directory, load_records(path))


def observe_hang(host: str, timeout_s: float, result: Dict[str, Any]) -> Tuple[str, str]:
    """Fills `result` in and returns the verdict and its reason."""
    try:
        before = get_json(host, "/api/diag", REQUEST_TIMEOUT_S)
    except RequestError as error:
        return FAIL, f"the first GET /api/diag got no report: {error}"
    result["before"] = {"uptime_ms": before.get("uptime_ms"), "reset_reason": before.get("reset_reason")}
    try:
        status, _ = http_request(host, "POST", "/api/debug/hang", REQUEST_TIMEOUT_S)
    except RequestError as error:
        return FAIL, f"POST /api/debug/hang got no answer: {error}"
    accepted = time.monotonic()
    result["hang_status"] = status
    if status == 404:
        return FAIL, (
            "POST /api/debug/hang got 404, so this is not a Debug build: flash the pico2_w_debug "
            "build, build/pico2_w_debug/picoloco.uf2, and run hang again"
        )
    if status != 202:
        return FAIL, f"POST /api/debug/hang got {status}, not 202"
    answering = None
    while True:
        poll_s = time.monotonic() - accepted
        if poll_s > timeout_s:
            break
        try:
            diag = get_json(host, "/api/diag", REBOOT_POLL_TIMEOUT_S)
        except RequestError:
            answering = False
            if result["stopped_answering_s"] is None:
                result["stopped_answering_s"] = round(poll_s, 1)
        else:
            answering = True
            since_ms = (time.monotonic() - accepted) * 1000
            if rebooted(diag.get("uptime_ms"), since_ms):
                result["answered_again_s"] = round(since_ms / 1000, 1)
                result["after"] = {"uptime_ms": diag.get("uptime_ms"), "reset_reason": diag.get("reset_reason")}
                if diag.get("reset_reason") == "watchdog":
                    return PASS, (
                        f"the Pico reset and answered again {result['answered_again_s']:g} s after the 202, "
                        "with reset_reason watchdog"
                    )
                return FAIL, f"the Pico came back with reset_reason {diag.get('reset_reason')}, not watchdog"
        time.sleep(max(0.0, poll_s + HANG_POLL_INTERVAL_S - (time.monotonic() - accepted)))
    if answering:
        return FAIL, f"the Pico kept answering without rebooting for {timeout_s:g} s after the 202"
    return FAIL, f"no reply came before the timeout of {timeout_s:g} s after the 202"


def run_hang(args: argparse.Namespace) -> int:
    directory = output_dir(args.out, "hang", "hang.json")
    result: Dict[str, Any] = {
        "host": args.host,
        "start": utc_now().strftime("%Y-%m-%dT%H:%M:%SZ"),
        "timeout_s": args.timeout,
        "before": None,
        "hang_status": None,
        "stopped_answering_s": None,
        "answered_again_s": None,
        "after": None,
    }
    verdict, reason = observe_hang(args.host, args.timeout, result)
    result["verdict"] = verdict
    result["reason"] = reason
    (directory / "hang.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")

    def state(name: str) -> str:
        value = result[name]
        if value is None:
            return "none"
        return f"uptime {value['uptime_ms']} ms, reset_reason {value['reset_reason']}"

    def seconds(name: str) -> str:
        return "never" if result[name] is None else f"{result[name]:g} s after the 202"

    print(f"hang: {verdict}: {reason}")
    print(f"hang: before: {state('before')}")
    print(f"hang: stopped answering: {seconds('stopped_answering_s')}")
    print(f"hang: answered again: {seconds('answered_again_s')}")
    print(f"hang: after: {state('after')}")
    print(f"hang: wrote {directory / 'hang.json'}")
    return 0 if verdict == PASS else 1


def run_report(args: argparse.Namespace) -> int:
    path = args.dir / "samples.jsonl"
    if not path.is_file():
        raise UsageError(f"{path} is missing")
    return write_reports(args.dir, load_records(path))


def run_slots(args: argparse.Namespace) -> int:
    save = f"save both slots with: picotool save -r 0x103FD000 0x103FF000 {args.dump}"
    try:
        dump = args.dump.read_bytes()
    except OSError as error:
        raise UsageError(f"cannot read {args.dump}: {error.strerror or error}; {save}") from error
    if len(dump) != SLOTS_DUMP_BYTES:
        raise UsageError(f"{args.dump} is {len(dump)} bytes, not the {SLOTS_DUMP_BYTES} of both slots; {save}")
    for line in decode_slots(dump):
        print(line)
    print(
        f"reminder: {args.dump} holds the refresh token in plain text: keep it private, and delete it "
        "once you are done"
    )
    return 0


def positive(text: str) -> float:
    value = float(text)
    if not value > 0 or math.isinf(value):
        raise argparse.ArgumentTypeError(f"{text} is not a positive number")
    return value


def not_negative(text: str) -> float:
    value = float(text)
    if not value >= 0 or math.isinf(value):
        raise argparse.ArgumentTypeError(f"{text} is not 0 or a positive number")
    return value


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="verify_pico.py", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    commands = parser.add_subparsers(dest="command", metavar="{soak,hang,report,slots}")
    commands.required = True

    def add_target(command: argparse.ArgumentParser, kind: str) -> None:
        command.add_argument(
            "--host", default=DEFAULT_HOST, help="the Pico's host name or IP address (default: %(default)s)"
        )
        command.add_argument(
            "--out",
            type=Path,
            metavar="DIR",
            help=f"where to write the files (default: build/verify_pico/{kind}-<UTC YYYYmmddTHHMMSSZ>)",
        )

    soak = commands.add_parser(
        "soak",
        help="the endurance run, with its RAM, growth, polling and continuity verdict",
        description=(
            "The endurance run, on the Release firmware. It reads GET /api/state every --read-every "
            "seconds, which keeps the Pico polling Spotify, samples GET /api/diag every --diag-every "
            "seconds, and every --command-every seconds reads GET /api/state once more and, when that "
            "read shows a volume the Pico can set, posts POST /api/volume?percent=<that level>, which "
            "sounds the same; a command whose read fails, or whose volume can't be set, is skipped. "
            "It appends to DIR/samples.jsonl as it goes; Ctrl-C ends it early. Then it writes "
            "DIR/report.json and DIR/report.md, prints report.md, and exits 0 only for PASS. FAIL: a "
            "reboot (any drop in uptime, a changed reset_reason, or uptime more than 30 s behind the "
            "wall clock); peak RAM over 400 KiB; heap growth (at one connection shape, the lowest heap "
            "in use rising more than 4096 bytes from the second quarter to the third, and again from "
            "the third to the last); or overlapping or too-fast polls. INCOMPLETE: it stopped early "
            "(Ctrl-C, no end line, or more than 1 ms short of --hours); no successful command, "
            "playback poll or device poll; a request kind without a success for longer than its cap "
            "(renewals 3900 s, playback and device polls 600 s, commands 3 x --command-every, or "
            "1800 s with 0); over 1% of the state reads failed; no successful diagnostics sample, or "
            "more than 600 s without one; or no connection shape in all three of the second, third "
            "and last quarters, so growth is unmeasured. For a valid run, start it right after "
            "flashing, so that it covers the new firmware from its first boot (on a Pico that was "
            "already running, check the first sample's uptime and reset_reason in the report); keep "
            "the host awake (e.g. caffeinate -i on macOS) and run it where closing a window won't "
            "stop it (tmux, screen or nohup); keep music playing on repeat on one output whose volume "
            "Spotify can set; and don't press ↻ Sync in a console: a Sync's polls leave no trace the "
            "pace check could allow for."
        ),
    )
    add_target(soak, "soak")
    soak.add_argument("--hours", type=positive, default=48.0, help="how long to run (default: %(default)g)")
    soak.add_argument(
        "--read-every", type=positive, default=2.5, metavar="S", help="seconds between state reads (default: %(default)g)"
    )
    soak.add_argument(
        "--diag-every",
        type=positive,
        default=15.0,
        metavar="S",
        help="seconds between diagnostics samples (default: %(default)g)",
    )
    soak.add_argument(
        "--command-every",
        type=not_negative,
        default=600.0,
        metavar="S",
        help="seconds between volume commands, 0 for none (default: %(default)g)",
    )
    soak.set_defaults(run=run_soak)

    hang = commands.add_parser(
        "hang",
        help="the watchdog check, on a Debug build",
        description=(
            "The watchdog check, on a Debug build (the pico2_w_debug preset). It reads GET /api/diag, "
            "posts POST /api/debug/hang, then polls GET /api/diag every second, each with a 2 s "
            "timeout, until a reply's uptime is below the time since the 202. PASS when the Pico "
            "comes back with reset_reason watchdog; FAIL on a 404 (not a Debug build), another reset "
            "reason, no reboot or no reply before --timeout, or no first report. It writes "
            "DIR/hang.json, prints a summary, and exits 0 only for PASS."
        ),
    )
    add_target(hang, "hang")
    hang.add_argument(
        "--timeout",
        type=positive,
        default=120.0,
        metavar="S",
        help="seconds after the 202 to wait for the reboot (default: %(default)g)",
    )
    hang.set_defaults(run=run_hang)

    report = commands.add_parser(
        "report",
        help="rebuild a soak's reports from its samples",
        description=(
            "Rebuilds DIR/report.json and DIR/report.md from DIR/samples.jsonl, prints report.md, and "
            "exits 0 only for PASS. A run with no end line stopped early, at its last sample."
        ),
    )
    report.add_argument("dir", type=Path, metavar="DIR", help="a soak's output directory")
    report.set_defaults(run=run_report)

    slots = commands.add_parser(
        "slots",
        help="decode the two config sectors of a dump, for the power-cut check",
        description=(
            "Decodes the A/B config store (AD-8) in DUMP, the 8192 bytes that "
            "picotool save -r 0x103FD000 0x103FF000 DUMP saves from a Pico in BOOTSEL mode: slot A "
            "(flash 0x3FD000) first, slot B (0x3FE000) at offset 4096. It reads the first 560 bytes "
            "of each slot as core::ConfigRecord's layout and prints the slot's state (erased; "
            "invalid, with the first failing check of magic, layout version, token length and CRC; "
            "or valid, with its sequence), then the newest valid record, the highest sequence, or "
            "that there is none. It never prints the refresh token, its length or the generation, "
            "and writes no file. DUMP holds the refresh token in plain text: keep it private, and "
            "delete it after use. It exits 0 once it has decoded, and 2 when DUMP is missing, "
            "unreadable or not 8192 bytes."
        ),
    )
    slots.add_argument(
        "dump",
        type=Path,
        metavar="DUMP",
        help="the 8192-byte dump of both slots, from picotool save -r 0x103FD000 0x103FF000 DUMP",
    )
    slots.set_defaults(run=run_slots)
    return parser


def main(argv: Optional[List[str]] = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        return args.run(args)
    except UsageError as error:
        print(f"verify_pico: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
