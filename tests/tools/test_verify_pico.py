"""Tests for tools/verify_pico.py (run by ctest as `verify_pico`).

The analysis runs as pure functions over synthetic samples. The commands run
end to end, with sub-second settings, against a threaded HTTP server that
stands in for a Pico, and slots decodes dumps built from core::ConfigRecord's
documented layout; no Pico or Spotify is involved.
"""

from __future__ import annotations

import _thread
import argparse
import contextlib
import http.server
import io
import json
import os
import re
import shutil
import socket
import struct
import sys
import tempfile
import threading
import time
import types
import unittest
import urllib.parse
import zlib
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple
from unittest import mock

REPO_ROOT = Path(__file__).resolve().parents[2]
WORK_ROOT = Path(os.environ.get("PICOLOCO_TEST_WORK_DIR", REPO_ROOT / "build" / "verify_pico_test"))

sys.path.insert(0, str(REPO_ROOT / "tools"))
import verify_pico  # noqa: E402
from verify_pico import FAIL, INCOMPLETE, PASS  # noqa: E402


def declared(header: str, name: str) -> int:
    """The value that src/<header> gives `name`, as `name = <value>;`."""
    text = (REPO_ROOT / "src" / header).read_text(encoding="utf-8")
    match = re.search(rf"\b{name} = (0x[0-9A-Fa-f]+|[0-9]+);", text)
    if match is None:
        raise AssertionError(f"{name} not found in src/{header}")
    return int(match.group(1), 0)


def outcome(at_ms: int, method: str = "GET", path: str = "/v1/me/player", status: Optional[int] = 200,
            failure: Optional[str] = None, duration_ms: int = 100) -> Dict[str, Any]:
    return {"at_ms": at_ms, "method": method, "path": path, "status": status, "failure": failure,
            "duration_ms": duration_ms}


def poll(at_ms: int, **fields: Any) -> Dict[str, Any]:
    return outcome(at_ms, **fields)


def devices(at_ms: int, **fields: Any) -> Dict[str, Any]:
    return outcome(at_ms, path="/v1/me/player/devices", **fields)


def command(at_ms: int, **fields: Any) -> Dict[str, Any]:
    fields.setdefault("status", 204)
    return outcome(at_ms, method="PUT", path="/v1/me/player/volume", **fields)


def renewal(at_ms: int, **fields: Any) -> Dict[str, Any]:
    return outcome(at_ms, method="POST", path="/api/token", **fields)


# A window as the Pico keeps it: one request at a time, polls on schedule,
# and the command bringing one device poll forward.
HEALTHY = [
    devices(1100),
    poll(1300, duration_ms=150),
    command(4000, duration_ms=120),
    devices(4200),
    poll(4400, duration_ms=120),
    poll(7000),
]


def diag(uptime_ms: float, upstream: Optional[List[Dict[str, Any]]] = None, heap_in_use: int = 40_000,
         inbound: int = 1, outbound: int = 1, static: int = 47_088, stack: int = 2_304, heap_high_water: int = 61_440,
         reset_reason: str = "power_on", spotify: str = "playing") -> Dict[str, Any]:
    return {
        "v": 1,
        "uptime_ms": int(uptime_ms),
        "reset_reason": reset_reason,
        "wifi": "online",
        "sntp": "synced",
        "spotify": spotify,
        "memory": {
            "static_bytes": static,
            "stack_high_water_bytes": stack,
            "heap_high_water_bytes": heap_high_water,
            "heap_in_use_bytes": heap_in_use,
        },
        "connections": {"inbound": inbound, "outbound": outbound},
        "upstream": list(HEALTHY if upstream is None else upstream),
        "log": [],
    }


def sample(t: float, uptime_ms: Optional[float] = None, **fields: Any) -> Dict[str, Any]:
    return {"t": t, "diag": diag(600_000 + t * 1000 if uptime_ms is None else uptime_ms, **fields)}


def steady(every: float = 15.0, length: float = 60.0, **fields: Any) -> List[Dict[str, Any]]:
    """Samples from t=0 to `length`, the uptime keeping pace with the clock."""
    count = int(length / every) + 1
    return [sample(index * every, **fields) for index in range(count)]


def at(run_s: float) -> int:
    """The at_ms of an outcome recorded at `run_s` on the run's clock, by the
    uptime that sample() gives."""
    return round(600_000 + run_s * 1000)


BUILDERS = {
    "playback": poll,
    "devices": devices,
    "renewal": renewal,
    "command": command,
    "refused renewal": lambda at_ms: renewal(at_ms, status=400),
}


def activity(stop: float, every: float = 300.0) -> List[Tuple[float, str]]:
    """A reader's polls and the tool's commands, coarsened: from t=10 s, every
    `every` s until `stop`, a playback poll, a device poll a second later and
    a command a second after that, each a success."""
    events: List[Tuple[float, str]] = []
    start = 10.0
    while start < stop:
        events += [(start, "playback"), (start + 1, "devices"), (start + 2, "command")]
        start += every
    return events


def renewals(stop: float) -> List[Tuple[float, str]]:
    """A successful renewal at boot, 595 s before the run, then every 3300 s
    until `stop`."""
    return [(float(start), "renewal") for start in range(-595, int(stop), 3_300)]


def timeline(length: float, events: List[Tuple[float, str]], every: float = 600.0,
             spotify: Any = lambda t: "playing") -> List[Dict[str, Any]]:
    """Samples every `every` s from t=0 to `length`, each holding, as the Pico
    keeps them, the newest 20 `events` (run time, kind) recorded by then."""
    ordered = sorted(events)
    samples = []
    for index in range(int(length / every) + 1):
        t = index * every
        window = [BUILDERS[kind](at(time)) for time, kind in ordered if time <= t][-20:]
        samples.append(sample(t, upstream=window, spotify=spotify(t)))
    return samples


def soak(samples: List[Dict[str, Any]], hours: float = 1 / 60, end_t: Optional[float] = None,
         stopped_early: bool = False, ended: bool = True, command_every: float = 600.0, reads_ok: int = 24,
         reads_failed: int = 0) -> List[Dict[str, Any]]:
    run = {
        "host": "picoloco.local",
        "hours": hours,
        "read_every": 2.5,
        "diag_every": 15.0,
        "command_every": command_every,
        "start": "2026-12-07T00:00:00Z",
        "mdns": {"name": "picoloco.local", "addresses": ["192.0.2.7"]},
    }
    records: List[Dict[str, Any]] = [{"run": run}] + samples
    if ended:
        t = hours * 3600 if end_t is None else end_t
        records.append(
            {"end": {"t": t, "reads_ok": reads_ok, "reads_failed": reads_failed, "stopped_early": stopped_early}}
        )
    return records


class AnalysisTest(unittest.TestCase):
    def assert_only(self, report: Dict[str, Any], verdict: str, *parts: str) -> None:
        reasons = report["failures"] if verdict == FAIL else report["shortfalls"]
        self.assertEqual(report["verdict"], verdict, report["failures"] + report["shortfalls"])
        for part in parts:
            self.assertTrue(any(part in reason for reason in reasons), f"{part!r} not in {reasons}")

    def test_a_steady_paced_run_passes(self) -> None:
        report = verify_pico.analyze(soak(steady()))
        self.assertEqual(report["verdict"], PASS, report["failures"] + report["shortfalls"])
        self.assertEqual(report["failures"], [])
        self.assertEqual(report["shortfalls"], [])
        self.assertEqual(report["samples"]["diag_ok"], 5)
        self.assertEqual(report["ram"]["peak"]["peak_bytes"], 47_088 + 2_304 + 61_440)
        self.assertEqual(
            report["growth"]["shapes"],
            [
                {
                    "inbound": 1,
                    "outbound": 1,
                    "second_quarter_lowest_bytes": 40_000,
                    "third_quarter_lowest_bytes": 40_000,
                    "last_quarter_lowest_bytes": 40_000,
                    "rise_to_third_bytes": 0,
                    "rise_to_last_bytes": 0,
                    "growing": False,
                }
            ],
        )
        self.assertEqual(report["requests"]["playback"], {"succeeded": 3, "unsuccessful": 0})
        self.assertEqual(report["requests"]["devices"], {"succeeded": 2, "unsuccessful": 0})
        self.assertEqual(report["requests"]["command"], {"succeeded": 1, "unsuccessful": 0})
        self.assertEqual(report["requests"]["distinct_outcomes"], 6, "repeated windows count once")

    # --- Reboot ------------------------------------------------------------------

    def test_a_reboot_fails_with_the_new_reset_reason(self) -> None:
        samples = steady()
        samples[2] = sample(30.0, uptime_ms=4_000, reset_reason="watchdog")
        samples[3] = sample(45.0, uptime_ms=19_000, reset_reason="watchdog")
        samples[4] = sample(60.0, uptime_ms=34_000, reset_reason="watchdog")
        report = verify_pico.analyze(soak(samples))
        self.assert_only(report, FAIL, "it rebooted before t=30.0 s: uptime 4000 ms, reset_reason watchdog")
        self.assertEqual(len(report["reboots"]), 1)

    def test_a_reboot_that_comes_back_with_a_higher_uptime_still_counts(self) -> None:
        # The same reset reason and no drop: only the uptime, 3500 s behind
        # the wall clock, shows it.
        samples = [sample(0.0, uptime_ms=100_000), sample(3_600.0, uptime_ms=200_000)]
        report = verify_pico.analyze(soak(samples, hours=1.0))
        self.assert_only(report, FAIL, "it rebooted before t=3600.0 s: uptime 200000 ms, reset_reason power_on")

    def test_a_sleeping_laptop_or_30_s_of_slack_is_no_reboot(self) -> None:
        # The uptime rises 15 s while the wall clock moves 45 s: 30 s behind,
        # but no drop.
        samples = [sample(0.0), sample(3_600.0), sample(3_645.0, uptime_ms=600_000 + 3_645_000 - 30_000)]
        report = verify_pico.analyze(soak(samples, hours=1.0))
        self.assertEqual(report["reboots"], [])

    def test_a_boot_loop_faster_than_30_s_fails(self) -> None:
        # A Pico that reboots every 25 s, from 5 s before the run, sampled
        # every 15 s: its uptime only ever drops by less than 30 s - 15 s.
        samples = [sample(t, uptime_ms=(t + 5) % 25 * 1000, reset_reason="watchdog") for t in (0.0, 15.0, 30.0, 45.0, 60.0)]
        report = verify_pico.analyze(soak(samples))
        self.assert_only(report, FAIL, "it rebooted before t=30.0 s: uptime 10000 ms, reset_reason watchdog",
                         "it rebooted before t=45.0 s: uptime 0 ms")
        self.assertEqual(len(report["reboots"]), 2)

    def test_a_changed_reset_reason_is_a_reboot_without_a_drop_or_a_lag(self) -> None:
        # A reset early in a young boot: from 10 s of uptime to 20 s, 30 s
        # later, is neither a drop nor 30 s behind the clock, but the Pico
        # reads its reset reason once per boot.
        samples = [sample(0.0, uptime_ms=10_000, reset_reason="reboot")]
        samples += [sample(float(t), uptime_ms=(t - 10) * 1000, reset_reason="watchdog") for t in range(30, 121, 15)]
        report = verify_pico.analyze(soak(samples, hours=120 / 3600))
        self.assert_only(report, FAIL, "it rebooted before t=30.0 s: uptime 20000 ms, reset_reason watchdog")
        self.assertEqual(len(report["failures"]), 1, report["failures"])
        self.assertEqual(
            report["reboots"],
            [{"t": 30.0, "uptime_ms": 20_000, "reset_reason": "watchdog", "previous_t": 0.0, "previous_uptime_ms": 10_000}],
        )

    def test_a_backward_step_of_the_host_clock_is_no_reboot(self) -> None:
        # After t=30 s the host's clock steps back 20 s, while the uptime keeps
        # rising; the samples keep their order in samples.jsonl.
        uptimes = (600_000, 615_000, 630_000, 645_000, 660_000)
        samples = [sample(t, uptime_ms=uptime) for t, uptime in zip((0.0, 15.0, 30.0, 25.0, 40.0), uptimes)]
        report = verify_pico.analyze(soak(samples))
        self.assertEqual(report["reboots"], [])
        self.assertEqual(report["verdict"], PASS, report["failures"] + report["shortfalls"])

    # --- RAM ---------------------------------------------------------------------

    def test_peak_ram_over_400_kib_fails_with_the_peak(self) -> None:
        samples = steady()
        samples[3] = sample(45.0, heap_high_water=409_601 - 47_088 - 2_304)
        report = verify_pico.analyze(soak(samples))
        self.assert_only(report, FAIL, "peak RAM 409601 bytes at t=45.0 s is over the 400 KiB budget")
        self.assertEqual(report["ram"]["peak"]["peak_bytes"], 409_601)

    def test_peak_ram_at_400_kib_passes(self) -> None:
        report = verify_pico.analyze(soak(steady(heap_high_water=409_600 - 47_088 - 2_304)))
        self.assertEqual(report["verdict"], PASS, report["failures"])

    # --- Growth ------------------------------------------------------------------

    def test_a_heap_that_keeps_growing_at_one_shape_fails(self) -> None:
        # Quarters of 0..60 s: t=15 is the second, t=30 the third, t=45 and
        # t=60 the last.
        samples = steady()
        samples[2] = sample(30.0, heap_in_use=44_097)
        samples[3] = sample(45.0, heap_in_use=48_300)
        samples[4] = sample(60.0, heap_in_use=48_194)
        report = verify_pico.analyze(soak(samples))
        self.assert_only(
            report,
            FAIL,
            "the heap keeps growing: at 1 inbound and 1 outbound connections, the lowest heap in use rose "
            "4097 bytes from the second quarter to the third and 4097 bytes from the third to the last, "
            "each over the 4096-byte tolerance",
        )
        self.assertEqual(len(report["failures"]), 1, report["failures"])
        shape = report["growth"]["shapes"][0]
        self.assertEqual(
            (shape["second_quarter_lowest_bytes"], shape["third_quarter_lowest_bytes"],
             shape["last_quarter_lowest_bytes"], shape["growing"]),
            (40_000, 44_097, 48_194, True),
        )
        self.assertIn("| 1 | 1 | 40000 | 44097 | 48194 | 4097 | 4097 |", verify_pico.render_markdown(report))

    def test_rises_within_the_tolerance_pass(self) -> None:
        samples = steady()
        samples[2] = sample(30.0, heap_in_use=44_096)
        samples[3] = sample(45.0, heap_in_use=48_192)
        samples[4] = sample(60.0, heap_in_use=50_000)
        report = verify_pico.analyze(soak(samples))
        self.assertEqual(report["verdict"], PASS, report["failures"])
        shape = report["growth"]["shapes"][0]
        self.assertEqual((shape["rise_to_third_bytes"], shape["rise_to_last_bytes"], shape["growing"]),
                         (4_096, 4_096, False))

    def test_a_single_rise_of_any_size_is_not_growth(self) -> None:
        # A reused connection keeps its buffers at its largest reply's size,
        # so its heap steps up once and stays: into the third quarter, or
        # into the last.
        for third, last in ((90_000, 90_000), (40_000, 90_000)):
            with self.subTest(third=third, last=last):
                samples = steady()
                samples[2] = sample(30.0, heap_in_use=third)
                samples[3] = sample(45.0, heap_in_use=last)
                samples[4] = sample(60.0, heap_in_use=last)
                report = verify_pico.analyze(soak(samples))
                self.assertEqual(report["verdict"], PASS, report["failures"])
                self.assertFalse(report["growth"]["shapes"][0]["growing"])

    def test_a_difference_only_between_shapes_is_not_growth(self) -> None:
        # Each quarter adds a shape with more connections, and more heap,
        # than the one before; only (1, 1) is in all three, and steady.
        samples = steady()
        samples.insert(4, sample(50.0, heap_in_use=90_000, inbound=3, outbound=2))
        samples.insert(3, sample(35.0, heap_in_use=60_000, inbound=2, outbound=1))
        samples.insert(2, sample(20.0, heap_in_use=20_000, inbound=0, outbound=0))
        report = verify_pico.analyze(soak(samples))
        self.assertEqual(report["verdict"], PASS, report["failures"])
        self.assertEqual([(shape["inbound"], shape["outbound"]) for shape in report["growth"]["shapes"]], [(1, 1)])

    def test_a_shape_missing_from_the_third_quarter_leaves_growth_unmeasured(self) -> None:
        samples = steady()
        samples[2] = sample(30.0, inbound=2)
        report = verify_pico.analyze(soak(samples))
        self.assert_only(
            report,
            INCOMPLETE,
            "no connection shape in all three of the second, third and last quarters, so growth is unmeasured",
        )
        self.assertEqual(len(report["shortfalls"]), 1, report["shortfalls"])
        self.assertIn("No shape in all three quarters, so growth is unmeasured.", verify_pico.render_markdown(report))

    def test_the_high_water_mark_is_reported_at_mid_run_and_at_the_end(self) -> None:
        samples = steady()
        samples[2] = sample(30.0, heap_high_water=70_000)
        samples[4] = sample(60.0, heap_high_water=80_000)
        growth = verify_pico.analyze(soak(samples))["growth"]
        self.assertEqual(growth["mid_run"], {"t": 30.0, "heap_high_water_bytes": 70_000})
        self.assertEqual(growth["end"], {"t": 60.0, "heap_high_water_bytes": 80_000})

    # --- Overlap and pace --------------------------------------------------------------

    def test_overlapping_requests_fail(self) -> None:
        window = HEALTHY[:3] + [devices(4200, duration_ms=250)] + HEALTHY[4:]  # Sent at 3950, before 4000.
        samples = steady()
        samples[2] = sample(30.0, upstream=window)
        report = verify_pico.analyze(soak(samples))
        self.assert_only(report, FAIL, "overlapping upstream requests: 1, the first in the sample at t=30.0 s")
        self.assertEqual(report["overlaps"][0]["sent_ms"], 3950)
        # Sent the moment the one before ended is no overlap.
        self.assertEqual(verify_pico.window_overlaps([poll(1000), poll(1600, duration_ms=600)]), [])

    def test_playback_polls_faster_than_the_schedule_fail_with_the_samples_t(self) -> None:
        # 3 polls in 1700 ms, where 1 fits and the command brings 1 forward.
        samples = steady()
        samples[1] = sample(15.0, upstream=[poll(1000), poll(1600), poll(2200), devices(2400), command(2600)])
        report = verify_pico.analyze(soak(samples))
        self.assert_only(report, FAIL, "polls faster than the schedule in 1 sample(s), the first at t=15.0 s")
        self.assertEqual(
            report["pace_violations"],
            [{"kind": "playback", "polls": 3, "allowed": 2, "span_ms": 1700, "allowance": 1, "t": 15.0}],
        )
        # Both kinds too fast in one sample still make one sample.
        samples[1]["diag"]["upstream"] += [devices(2800), devices(3000)]
        report = verify_pico.analyze(soak(samples))
        self.assertEqual([violation["kind"] for violation in report["pace_violations"]], ["playback", "devices"])
        self.assert_only(report, FAIL, "polls faster than the schedule in 1 sample(s)")

    def test_commands_and_unsuccessful_outcomes_each_allow_one_earlier_poll(self) -> None:
        # Span 1300 ms: one poll fits, and E is 2 for the command and the 503.
        window = [poll(1000), command(1300), poll(1600, status=503), poll(2200)]
        self.assertEqual(verify_pico.window_pace(window), [])
        # Without the command, E is 1 and a poll too many remains.
        window[1] = renewal(1300)
        self.assertEqual(
            verify_pico.window_pace(window),
            [{"kind": "playback", "polls": 3, "allowed": 2, "span_ms": 1300, "allowance": 1}],
        )
        # Next and Previous are POSTs, and are commands as much as a volume PUT.
        window[1] = outcome(1300, method="POST", path="/v1/me/player/next", status=204)
        self.assertEqual(verify_pico.outcome_kind(window[1]), "command")
        self.assertEqual(verify_pico.window_pace(window), [])
        # Device polls keep their own 10 s schedule, and a failure counts as
        # unsuccessful too.
        window = [devices(1000), command(3000), devices(3200), devices(13_300)]
        self.assertEqual(verify_pico.window_pace(window), [])
        window = [devices(1000), devices(3200, failure="timeout", status=None), devices(13_300)]
        self.assertEqual(verify_pico.window_pace(window), [])
        window[1] = devices(3200)
        self.assertEqual(
            verify_pico.window_pace(window),
            [{"kind": "devices", "polls": 3, "allowed": 2, "span_ms": 12_400, "allowance": 0}],
        )

    def test_the_pace_rule_uses_the_pollers_own_delays(self) -> None:
        self.assertEqual(declared("core/poller.hpp", "kPollDelayMs"), verify_pico.PLAYBACK_DELAY_MS)
        self.assertEqual(declared("core/poller.hpp", "kDevicesDelayMs"), verify_pico.DEVICES_DELAY_MS)

    # --- Shortfalls ----------------------------------------------------------------------

    def test_stopping_early_is_a_shortfall(self) -> None:
        report = verify_pico.analyze(soak(steady(length=30.0), end_t=31.0, stopped_early=True))
        self.assert_only(report, INCOMPLETE, "it stopped after 0.01 h of the 0.0166667 h requested")

    def test_runs_of_fractional_hours_that_reach_their_end_did_not_stop_early(self) -> None:
        # The tool writes end.t rounded to the millisecond: 360.0 and 3960.0,
        # where 0.1 h and 1.1 h are 360.00000000000006 s and 3960.0000000000005 s.
        for hours in (0.1, 1.1):
            with self.subTest(hours=hours):
                length = round(hours * 3600, 3)
                samples = timeline(length, activity(length) + renewals(length), every=120.0)
                report = verify_pico.analyze(soak(samples, hours=hours, end_t=length))
                self.assertFalse(report["run"]["stopped_early"])
                self.assertEqual(report["verdict"], PASS, report["failures"] + report["shortfalls"])
        # 1 ms short still ran to its end; more than that stopped early.
        samples = timeline(360.0, activity(360.0), every=120.0)
        self.assertFalse(verify_pico.analyze(soak(samples, hours=0.1, end_t=359.999))["run"]["stopped_early"])
        report = verify_pico.analyze(soak(samples, hours=0.1, end_t=359.998))
        self.assert_only(report, INCOMPLETE, "it stopped after 0.10 h of the 0.1 h requested")
        self.assertTrue(report["run"]["stopped_early"])

    def test_a_run_without_an_end_line_stopped_at_its_last_sample(self) -> None:
        report = verify_pico.analyze(soak(steady(), ended=False))
        self.assert_only(report, INCOMPLETE, "it stopped after 0.02 h")
        self.assertEqual(report["run"]["length_s"], 60.0)
        self.assertIsNone(report["samples"]["reads_ok"])

    def test_no_successful_command_or_poll_is_a_shortfall(self) -> None:
        for kind, window in (
            ("command", [devices(1100), poll(1300), command(4000, status=404), poll(4400), devices(11_200)]),
            ("playback poll", [devices(1100), command(4000), poll(4400, failure="timeout", status=None)]),
            ("device poll", [poll(1300), command(4000), devices(4200, status=429)]),
        ):
            with self.subTest(kind=kind):
                report = verify_pico.analyze(soak(steady(upstream=window)))
                self.assert_only(report, INCOMPLETE, f"no successful {kind}")

    # --- Continuity -----------------------------------------------------------------------

    def test_authorization_expiring_at_hour_2_leaves_every_kind_over_its_cap(self) -> None:
        # Spotify refuses the renewal due at 7200 s; then the Pico, auth_expired,
        # neither polls nor renews, and refuses the tool's commands.
        events = activity(7_200) + renewals(7_200) + [(7_200.0, "refused renewal")]
        status = lambda t: "playing" if t < 7_200 else "auth_expired"  # noqa: E731
        report = verify_pico.analyze(soak(timeline(10_800, events, spotify=status), hours=3.0))
        self.assert_only(
            report,
            INCOMPLETE,
            "3890.0 s without a successful playback poll (GET /v1/me/player), from t=6910.0 s to "
            "t=10800.0 s, over its cap of 600 s",
            "3889.0 s without a successful device poll (GET /v1/me/player/devices), from t=6911.0 s to "
            "t=10800.0 s, over its cap of 600 s",
            "4795.0 s without a successful renewal (POST /api/token), from t=6005.0 s to t=10800.0 s, "
            "over its cap of 3900 s",
            "3888.0 s without a successful command (PUT or POST /v1/…), from t=6912.0 s to t=10800.0 s, "
            "over its cap of 1800 s",
        )
        self.assertEqual(len(report["shortfalls"]), 4, report["shortfalls"])
        self.assertEqual(report["requests"]["renewal"], {"succeeded": 3, "unsuccessful": 1})

        # The report gives the statuses, and each kind's longest stretch
        # against its cap, in report.json and in report.md.
        stored = json.loads(json.dumps(report))
        self.assertEqual(stored["spotify_statuses"], {"playing": 12, "auth_expired": 7})
        self.assertEqual(
            stored["continuity"]["playback"],
            {"stretch_s": 3890.0, "from_t": 6910.0, "to_t": 10800.0, "cap_s": 600.0, "over_cap": True},
        )
        self.assertEqual(stored["continuity"]["command"]["cap_s"], 1800.0)
        markdown = verify_pico.render_markdown(report)
        self.assertIn("| `playing` | 12 |\n| `auth_expired` | 7 |", markdown)
        self.assertIn(
            "| playback poll (GET /v1/me/player) | 24 | 0 | 3890.0 s, from t=6910.0 s to t=10800.0 s, "
            "over the cap | 600 s |",
            markdown,
        )
        self.assertIn(
            "| renewal (POST /api/token) | 3 | 1 | 4795.0 s, from t=6005.0 s to t=10800.0 s, over the cap | 3900 s |",
            markdown,
        )

    def test_an_output_going_inactive_leaves_only_the_skipped_commands_over_their_cap(self) -> None:
        # From 3000 s the output is inactive: the Pico keeps polling, but the
        # tool skips every command.
        events = [event for event in activity(7_200) if event[1] != "command" or event[0] < 3_000]
        status = lambda t: "playing" if t < 3_000 else "no_active_device"  # noqa: E731
        samples = timeline(7_200, events + renewals(7_200), spotify=status)
        samples += [{"t": t, "command": {"skipped": "volume unavailable"}} for t in (3_600.0, 4_200.0, 4_800.0)]
        report = verify_pico.analyze(soak(samples, hours=2.0))
        self.assert_only(
            report,
            INCOMPLETE,
            "4488.0 s without a successful command (PUT or POST /v1/…), from t=2712.0 s to t=7200.0 s, "
            "over its cap of 1800 s",
        )
        self.assertEqual(len(report["shortfalls"]), 1, report["shortfalls"])
        self.assertEqual(report["own_commands"]["skipped"], 3)
        self.assertEqual(report["spotify_statuses"], {"playing": 5, "no_active_device": 8})

    def test_a_run_within_every_cap_passes(self) -> None:
        report = verify_pico.analyze(soak(timeline(10_800, activity(10_800) + renewals(10_800)), hours=3.0))
        self.assertEqual(report["verdict"], PASS, report["failures"] + report["shortfalls"])
        continuity = report["continuity"]
        self.assertEqual(
            continuity["renewal"],
            {"stretch_s": 3300.0, "from_t": 2705.0, "to_t": 6005.0, "cap_s": 3900.0, "over_cap": False},
        )
        self.assertEqual(
            continuity["playback"],
            {"stretch_s": 300.0, "from_t": 10.0, "to_t": 310.0, "cap_s": 600.0, "over_cap": False},
        )
        self.assertEqual(continuity["command"]["stretch_s"], 300.0)

    def test_a_run_shorter_than_a_cap_needs_nothing_more_of_that_kind_than_presence(self) -> None:
        # No renewal at all: within the 3900 s cap, and presence asks for none.
        report = verify_pico.analyze(soak(timeline(3_800, activity(3_800)), hours=3_800 / 3600))
        self.assertEqual(report["verdict"], PASS, report["failures"] + report["shortfalls"])
        self.assertEqual(report["requests"]["renewal"]["succeeded"], 0)
        self.assertEqual(
            report["continuity"]["renewal"],
            {"stretch_s": 3800.0, "from_t": 0.0, "to_t": 3800.0, "cap_s": 3900.0, "over_cap": False},
        )
        # A second past the cap is not.
        report = verify_pico.analyze(soak(timeline(3_901, activity(3_901)), hours=3_901 / 3600))
        self.assert_only(
            report,
            INCOMPLETE,
            "3901.0 s without a successful renewal (POST /api/token), from t=0.0 s to t=3901.0 s, "
            "over its cap of 3900 s",
        )
        self.assertEqual(len(report["shortfalls"]), 1, report["shortfalls"])

    def test_without_the_tools_commands_the_command_cap_is_1800_s(self) -> None:
        # Commands from a console only, with --command-every 0.
        polls = [event for event in activity(2_000) if event[1] != "command"]
        for commands, shortfall in (
            ((100.0, 1_900.0), None),
            ((100.0, 1_950.0), "1850.0 s without a successful command (PUT or POST /v1/…), from t=100.0 s "
                               "to t=1950.0 s, over its cap of 1800 s"),
        ):
            with self.subTest(commands=commands):
                events = polls + [(time, "command") for time in commands]
                records = soak(timeline(2_000, events, every=500.0), hours=2_000 / 3600, command_every=0.0)
                report = verify_pico.analyze(records)
                self.assertEqual(report["continuity"]["command"]["cap_s"], 1_800.0)
                if shortfall is None:
                    self.assertEqual(report["verdict"], PASS, report["failures"] + report["shortfalls"])
                else:
                    self.assert_only(report, INCOMPLETE, shortfall)

    def test_successes_from_before_the_run_count_at_its_start(self) -> None:
        # The boot's renewal, 500 s before the run, is its only one: it counts
        # as a renewal, and its stretch starts at t=0, not t=-500.
        events = activity(4_000) + [(-500.0, "renewal")]
        report = verify_pico.analyze(soak(timeline(4_000, events, every=500.0), hours=4_000 / 3600))
        self.assert_only(
            report,
            INCOMPLETE,
            "4000.0 s without a successful renewal (POST /api/token), from t=0.0 s to t=4000.0 s, "
            "over its cap of 3900 s",
        )
        self.assertEqual(report["requests"]["renewal"]["succeeded"], 1)
        # A run whose only polls and command came before it meets the
        # presence rule, and its stretches start at t=0.
        report = verify_pico.analyze(soak(steady()))
        self.assertEqual(report["verdict"], PASS, report["failures"] + report["shortfalls"])
        self.assertEqual((report["continuity"]["playback"]["from_t"], report["continuity"]["playback"]["to_t"]),
                         (0.0, 60.0))

    # --- State reads -----------------------------------------------------------------------

    def test_more_than_1_percent_of_failed_state_reads_is_a_shortfall(self) -> None:
        report = verify_pico.analyze(soak(steady(), reads_ok=989, reads_failed=11))
        self.assert_only(report, INCOMPLETE, "11 of 1000 state reads failed (1.1%), over 1%")
        self.assertEqual(report["samples"]["reads_failed_percent"], 1.1)
        self.assertIn("Share of failed state reads: 1.1% (at most 1%).", verify_pico.render_markdown(report))
        report = verify_pico.analyze(soak(steady(), reads_ok=990, reads_failed=10))
        self.assertEqual(report["verdict"], PASS, report["shortfalls"])
        self.assertEqual(report["samples"]["reads_failed_percent"], 1.0)
        # Without an end line the share is unknown, and judged by nothing.
        report = verify_pico.analyze(soak(steady(), ended=False))
        self.assertIsNone(report["samples"]["reads_failed_percent"])
        self.assertFalse(any("state reads" in reason for reason in report["shortfalls"]), report["shortfalls"])
        self.assertIn("Share of failed state reads: unknown (at most 1%).", verify_pico.render_markdown(report))

    def test_no_successful_diag_sample_is_a_shortfall(self) -> None:
        errors = [{"t": 0.0, "diag_error": "TimeoutError: timed out"}, {"t": 15.0, "diag": {"v": 1}}]
        report = verify_pico.analyze(soak(errors))
        self.assert_only(report, INCOMPLETE, "no successful diag sample")
        self.assertEqual(report["samples"]["diag_failed"], 2)

    def test_more_than_600_s_without_a_sample_is_a_shortfall(self) -> None:
        for times in ((0.0, 601.0, 1_200.0), (601.0, 1_200.0), (0.0, 599.0)):
            with self.subTest(times=times):
                report = verify_pico.analyze(soak([sample(t) for t in times], hours=1_200 / 3600))
                self.assert_only(report, INCOMPLETE, "without a successful diag sample, over 600 s")
        report = verify_pico.analyze(soak([sample(t) for t in (0.0, 600.0, 1_200.0)], hours=1_200 / 3600))
        self.assertEqual(report["samples"]["longest_gap_s"], 600.0)
        self.assertFalse(any("diag sample" in reason for reason in report["shortfalls"]), report["shortfalls"])

    # --- Counts and observations ----------------------------------------------------------

    def test_outcomes_count_once_per_boot_and_coverage_gaps_are_reported(self) -> None:
        full = [poll(1000 + 2600 * index) for index in range(19)] + [command(60_000)]
        later = [poll(100_000 + 2600 * index) for index in range(19)] + [devices(160_000)]
        samples = [sample(0.0, upstream=full), sample(15.0, upstream=full), sample(200.0, upstream=later)]
        report = verify_pico.analyze(soak(samples, hours=200 / 3600))
        self.assertEqual(report["requests"]["playback"]["succeeded"], 38)
        self.assertEqual(report["coverage_gaps"], [{"t": 200.0, "previous_t": 15.0}])
        # After a reboot the same outcomes are new ones, and a window that
        # shares none with the last boot's is no gap.
        samples.append(sample(215.0, uptime_ms=5_000, upstream=full, reset_reason="watchdog"))
        report = verify_pico.analyze(soak(samples, hours=215 / 3600))
        self.assertEqual(report["requests"]["playback"]["succeeded"], 57)
        self.assertEqual(len(report["coverage_gaps"]), 1)

    def test_a_window_sharing_none_of_the_last_non_empty_one_is_a_coverage_gap_full_or_not(self) -> None:
        # Nothing was recorded by t=0; then two requests, then two others
        # that leave the window sharing none of them.
        samples = [
            sample(0.0, upstream=[]),
            sample(15.0, upstream=[poll(601_000), devices(601_200)]),
            sample(30.0, upstream=[poll(601_000), devices(601_200), poll(603_800)]),
            sample(45.0, upstream=[poll(640_000), command(640_300)]),
        ]
        report = verify_pico.analyze(soak(samples))
        self.assertEqual(report["coverage_gaps"], [{"t": 45.0, "previous_t": 30.0}])
        self.assertIn("between t=30.0 s and t=45.0 s", verify_pico.render_markdown(report))

    def test_the_prototype_observations_are_reported_not_judged(self) -> None:
        window = [
            renewal(100, duration_ms=50),
            devices(1100),
            poll(1300, duration_ms=150),
            poll(3900, failure="connection", status=None),
            poll(6500, status=503),
            command(7000),
            poll(9600),
        ]
        report = verify_pico.analyze(soak(steady(upstream=window)))
        prototype = report["prototype"]
        self.assertEqual(prototype["accounts"], {"answered": 1, "statuses": {"200": 1}})
        self.assertEqual(prototype["api"], {"answered": 5, "statuses": {"200": 3, "204": 1, "503": 1}})
        self.assertEqual(prototype["player"], {"ok_200": 2, "unsuccessful": {"connection": 1, "http_503": 1}})
        self.assertEqual(prototype["mdns"], {"name": "picoloco.local", "addresses": ["192.0.2.7"]})
        markdown = verify_pico.render_markdown(report)
        self.assertIn("`accounts.spotify.com` answered 1 renewals with an HTTP status (200 ×1)", markdown)
        self.assertIn("mDNS: `picoloco.local` resolved to 192.0.2.7", markdown)

    def test_the_markdown_holds_the_verdict_and_every_section(self) -> None:
        markdown = verify_pico.render_markdown(verify_pico.analyze(soak(steady())))
        self.assertIn("**Verdict: PASS**", markdown)
        for heading in ("Failures", "Shortfalls", "Run", "Samples", "Spotify status", "Reboots", "RAM",
                        "Heap growth", "Upstream requests", "Polling discipline", "Prototype observations"):
            self.assertIn(f"## {heading}\n", markdown)
        self.assertIn("| 110832 | 47088 | 2304 | 61440 | 409600 | 532480 |", markdown)

    def test_volume_is_sent_only_when_the_state_says_it_can_be_set(self) -> None:
        self.assertEqual(verify_pico.settable_volume({"volume": {"supported": True, "percent": 0}}), 0)
        for state in (None, {}, {"volume": {"supported": False, "percent": 40}},
                      {"volume": {"supported": True, "percent": None}}, {"volume": {"supported": True, "percent": True}}):
            self.assertIsNone(verify_pico.settable_volume(state), state)


class SoakLoopTest(unittest.TestCase):
    """soak's schedule over a scripted Pico, on a clock that moves only while
    the loop sleeps: state reads at 0, 10 and 20 s, a diagnostics sample at
    0 s, and a command at 25 s, in a run of 28 s."""

    def run_loop(self, levels: List[Any]) -> Tuple[List[Dict[str, Any]], Dict[str, Any], List[str]]:
        """The records written, the end line and the paths posted, where
        `levels` answers each GET /api/state in turn: a volume level, None for
        a 503, or "unsupported" for a volume that can't be set."""
        now = [0.0]
        replies = list(levels)
        posted: List[str] = []
        written: List[Dict[str, Any]] = []

        def get_json(host: str, path: str, timeout: float) -> Dict[str, Any]:
            if path == "/api/diag":
                return diag(600_000 + now[0] * 1000)
            level = replies.pop(0)
            if level is None:
                raise verify_pico.RequestError("HTTP 503")
            if level == "unsupported":
                return {"v": 1, "volume": {"supported": False, "percent": None}}
            return {"v": 1, "volume": {"supported": True, "percent": level}}

        def http_request(host: str, method: str, path: str, timeout: float) -> Tuple[int, bytes]:
            posted.append(f"{method} {path}")
            return 202, b'{"v":1,"command_id":1}'

        def sleep(seconds: float) -> None:
            now[0] += seconds

        args = argparse.Namespace(host="pico", hours=28 / 3600, read_every=10.0, diag_every=1_000.0,
                                  command_every=25.0)
        with mock.patch.multiple(verify_pico, get_json=get_json, http_request=http_request,
                                 time=types.SimpleNamespace(sleep=sleep)), \
                contextlib.redirect_stdout(io.StringIO()):
            end = verify_pico.soak_loop(args, lambda: now[0], written.append)
        self.assertEqual(replies, [], "every scripted state read was made")
        return written, end, posted

    def test_each_command_sets_the_level_its_own_fresh_read_shows(self) -> None:
        for levels, posted, command in (
            # Its own read fails: skipped, though every read before it showed
            # a level it could set.
            ([40, 40, 40, None], [], {"skipped": "state read failed"}),
            # A read fails before it: it posts what its own read shows, and
            # never the older 40.
            ([40, 40, None, 55], ["POST /api/volume?percent=55"], {"percent": 55, "status": 202, "error": None}),
            # Its own read shows a volume that can't be set.
            ([40, 40, 40, "unsupported"], [], {"skipped": "volume unavailable"}),
        ):
            with self.subTest(levels=levels):
                written, end, sent = self.run_loop(levels)
                self.assertEqual(sent, posted)
                self.assertEqual([record for record in written if "command" in record],
                                 [{"t": 25.0, "command": command}])
                # The command's read counts like any other.
                failed = levels.count(None)
                self.assertEqual((end["reads_ok"], end["reads_failed"]), (4 - failed, failed))
                self.assertEqual(end["t"], 28.0)


class FakePico:
    """What the tool sees of a Pico, from loopback. While the tool reads the
    state it polls as a Pico does, and each volume command it accepts reaches
    Spotify, so its diagnostics hold fresh outcomes, the newest 20."""

    def __init__(self) -> None:
        self.lock = threading.Lock()
        self.started = time.monotonic()
        self.volume: Dict[str, Any] = {"supported": True, "percent": 37}
        self.hang_status = 202
        self.after_hang = "reboot"  # Or "answer", without rebooting, or "silent".
        self.down_s = 0.3
        self.reboot_reason = "watchdog"
        self.hang_at: Optional[float] = None
        self.volume_posts: List[int] = []
        # How to answer the next volume POSTs, each "refuse" or "drop"; once
        # they run out, each is accepted.
        self.volume_answers: List[str] = []
        self.state_reads = 0
        self.fail_every: Optional[int] = None  # Every Nth GET /api/state gets a 503.
        self.state_failures = 0
        self.interrupt_on_read: Optional[int] = None
        self.outcomes: List[Dict[str, Any]] = []
        self.last_poll_ms: Dict[str, int] = {}

    def uptime_ms(self) -> int:
        return int(600_000 + (time.monotonic() - self.started) * 1000)

    def record(self, method: str, path: str, status: int) -> None:
        """One request, sent once the one before ended, as the Pico sends them."""
        at_ms = self.uptime_ms() if not self.outcomes else max(self.uptime_ms(), self.outcomes[-1]["at_ms"] + 1)
        self.outcomes = (self.outcomes + [outcome(at_ms, method, path, status, duration_ms=1)])[-20:]

    def read_state(self) -> None:
        """A playback poll 2.5 s and a device poll 10 s after the last of each."""
        with self.lock:
            for path, delay_ms in (("/v1/me/player", 2_500), ("/v1/me/player/devices", 10_000)):
                last = self.last_poll_ms.get(path)
                if last is None or self.uptime_ms() - last >= delay_ms:
                    self.record("GET", path, 200)
                    self.last_poll_ms[path] = self.outcomes[-1]["at_ms"]

    def diag(self) -> Optional[Dict[str, Any]]:
        now = time.monotonic()
        if self.hang_at is not None and self.after_hang != "answer":
            back = self.hang_at + self.down_s
            if self.after_hang == "silent" or now < back:
                return None
            return diag((now - back) * 1000, upstream=[], reset_reason=self.reboot_reason)
        with self.lock:
            return diag(self.uptime_ms(), upstream=self.outcomes)


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self) -> None:
        pico: FakePico = self.server.pico  # type: ignore[attr-defined]
        path = urllib.parse.urlsplit(self.path).path
        if path == "/api/state":
            with pico.lock:
                pico.state_reads += 1
                reads = pico.state_reads
                failed = pico.fail_every is not None and reads % pico.fail_every == 0
                pico.state_failures += failed
            if pico.interrupt_on_read == reads:
                _thread.interrupt_main()  # As Ctrl-C would.
            if failed:
                self.reply(503, {"v": 1, "error": {"code": "STARTING", "message": "Not ready."}})
                return
            pico.read_state()
            self.reply(200, {"v": 1, "status": "playing", "volume": pico.volume})
        elif path == "/api/diag":
            report = pico.diag()
            if report is None:
                self.close_connection = True  # A Pico that does not answer.
                return
            self.reply(200, report)
        else:
            self.reply(404, None)

    def do_POST(self) -> None:
        pico: FakePico = self.server.pico  # type: ignore[attr-defined]
        target = urllib.parse.urlsplit(self.path)
        if target.path in {"/api/volume", "/api/debug/hang"} and self.headers.get(
            "X-PicoLoco-Request"
        ) != "1":
            self.reply(403, None)
            return
        self.rfile.read(int(self.headers.get("Content-Length") or 0))
        if target.path == "/api/volume":
            with pico.lock:
                pico.volume_posts.append(int(urllib.parse.parse_qs(target.query)["percent"][0]))
                count = len(pico.volume_posts)
                answer = pico.volume_answers.pop(0) if pico.volume_answers else "accept"
                if answer == "accept":
                    pico.record("PUT", "/v1/me/player/volume", 204)
            if answer == "refuse":
                self.reply(429, {"v": 1, "error": {"code": "RATE_LIMITED", "message": "Rate limited."}})
            elif answer == "drop":
                self.close_connection = True  # No answer at all.
            else:
                self.reply(202, {"v": 1, "command_id": count})
        elif target.path == "/api/debug/hang" and pico.hang_status == 202:
            pico.hang_at = time.monotonic()
            self.reply(202, {"v": 1})
        else:
            self.reply(pico.hang_status if target.path == "/api/debug/hang" else 404, None)

    def reply(self, status: int, body: Optional[Dict[str, Any]]) -> None:
        data = b"Not found" if body is None else json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json" if body is not None else "text/plain")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, format: str, *args: Any) -> None:  # noqa: A002
        pass


class CommandTest(unittest.TestCase):
    def setUp(self) -> None:
        WORK_ROOT.mkdir(parents=True, exist_ok=True)
        self.work = Path(tempfile.mkdtemp(dir=WORK_ROOT))
        self.addCleanup(shutil.rmtree, self.work)
        self.pico = FakePico()
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        server.pico = self.pico  # type: ignore[attr-defined]
        thread = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.05}, daemon=True)
        thread.start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        self.host = f"127.0.0.1:{server.server_address[1]}"
        lookup = mock.patch.object(verify_pico, "lookup_ipv4", return_value={"name": "picoloco.local", "addresses": ["192.0.2.7"]})
        lookup.start()
        self.addCleanup(lookup.stop)
        poll_interval = mock.patch.object(verify_pico, "HANG_POLL_INTERVAL_S", 0.05)
        poll_interval.start()
        self.addCleanup(poll_interval.stop)

    def run_tool(self, *argv: str) -> tuple[int, str]:
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            code = verify_pico.main(list(argv))
        return code, printed.getvalue()

    def run_soak(self, out: Path, hours: str = "0.0005", *extra: str) -> tuple[int, str]:
        return self.run_tool(
            "soak", "--host", self.host, "--out", str(out), "--hours", hours, "--read-every", "0.05",
            "--diag-every", "0.1", "--command-every", "0.5", *extra,
        )

    @staticmethod
    def lines(out: Path) -> List[Dict[str, Any]]:
        return [json.loads(line) for line in (out / "samples.jsonl").read_text().splitlines()]

    # --- soak and report -----------------------------------------------------------------

    def test_a_soak_writes_its_samples_and_reports_and_passes(self) -> None:
        out = self.work / "soak"
        code, printed = self.run_soak(out)
        self.assertEqual(code, 0, printed)
        lines = self.lines(out)
        run = lines[0]["run"]
        self.assertEqual(run["host"], self.host)
        self.assertEqual((run["hours"], run["read_every"], run["diag_every"], run["command_every"]), (0.0005, 0.05, 0.1, 0.5))
        self.assertRegex(run["start"], r"^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ$")
        self.assertEqual(run["mdns"], {"name": "picoloco.local", "addresses": ["192.0.2.7"]})
        end = lines[-1]["end"]
        self.assertFalse(end["stopped_early"])
        self.assertGreaterEqual(end["t"], 1.8)
        self.assertGreater(end["reads_ok"], 5)
        self.assertEqual(end["reads_failed"], 0)
        self.assertEqual(end["reads_ok"], self.pico.state_reads, "each command's fresh read counts too")
        middle = lines[1:-1]
        diags = [line for line in middle if "diag" in line]
        self.assertGreater(len(diags), 5)
        self.assertEqual(diags[0]["diag"]["memory"]["static_bytes"], 47_088)
        # Every 0.5 s of the 1.8 s: at 0.5, 1 and 1.5 s, unless a slow host skipped one.
        commands = [line["command"] for line in middle if "command" in line]
        self.assertIn(len(commands), (1, 2, 3))
        self.assertEqual(commands, [{"percent": 37, "status": 202, "error": None}] * len(commands))
        self.assertEqual(self.pico.volume_posts, [37] * len(commands), "the level the state shows, so it sounds the same")
        self.assertEqual(sorted({key for line in middle for key in line}), ["command", "diag", "t"])

        report = json.loads((out / "report.json").read_text())
        self.assertEqual(report["verdict"], PASS, report["failures"] + report["shortfalls"])
        self.assertEqual(report["own_commands"]["accepted"], len(commands))
        # The stand-in's outcomes are fresh: each command reached it during the
        # run, and no kind went longer than its cap, 1.5 s for the commands.
        self.assertEqual(report["requests"]["command"]["succeeded"], len(commands))
        self.assertGreaterEqual(report["requests"]["playback"]["succeeded"], 1)
        self.assertEqual(report["continuity"]["command"]["cap_s"], 1.5)
        self.assertEqual([kind for kind, stretch in report["continuity"].items() if stretch["over_cap"]], [])
        self.assertEqual(report["spotify_statuses"], {"playing": len(diags)})
        self.assertEqual(report["samples"]["reads_failed_percent"], 0.0)
        markdown = (out / "report.md").read_text()
        self.assertIn("**Verdict: PASS**", markdown)
        self.assertIn(markdown, printed)

        # report rebuilds the same reports from the samples.
        (out / "report.json").unlink()
        code, reprinted = self.run_tool("report", str(out))
        self.assertEqual(code, 0)
        self.assertEqual(json.loads((out / "report.json").read_text()), report)
        self.assertEqual(reprinted, markdown)

    def test_no_command_goes_while_the_volume_is_unavailable(self) -> None:
        self.pico.volume = {"supported": False, "percent": None}
        out = self.work / "soak"
        self.run_soak(out)
        commands = [line["command"] for line in self.lines(out) if "command" in line]
        self.assertIn(len(commands), (1, 2, 3))
        self.assertEqual(commands, [{"skipped": "volume unavailable"}] * len(commands))
        self.assertEqual(self.pico.volume_posts, [])

    def test_refused_and_unanswered_commands_are_recorded_and_counted_apart(self) -> None:
        # The first volume command is refused, and the next two get no answer.
        self.pico.volume_answers = ["refuse", "drop", "drop"]
        out = self.work / "soak"
        self.run_tool(
            "soak", "--host", self.host, "--out", str(out), "--hours", "0.0005", "--read-every", "0.05",
            "--diag-every", "0.1", "--command-every", "0.2",
        )
        commands = [line["command"] for line in self.lines(out) if "command" in line]
        self.assertGreaterEqual(len(commands), 3)
        self.assertEqual(commands[0], {"percent": 37, "status": 429, "error": "RATE_LIMITED"})
        for unanswered in commands[1:3]:
            self.assertEqual((unanswered["percent"], unanswered["status"]), (37, None))
            self.assertTrue(unanswered["error"])
        own = json.loads((out / "report.json").read_text())["own_commands"]
        self.assertEqual((own["sent"], own["refused"], own["unanswered"]), (len(commands), 1, 2))
        self.assertEqual(own["accepted"], len(commands) - 3)

    def test_failed_state_reads_are_counted_and_over_1_percent_make_it_incomplete(self) -> None:
        # Every 4th GET /api/state gets a 503, a command's fresh read too.
        self.pico.fail_every = 4
        out = self.work / "soak"
        code, printed = self.run_soak(out)
        self.assertEqual(code, 1, printed)
        failed, total = self.pico.state_failures, self.pico.state_reads
        self.assertGreater(failed, 0)
        end = self.lines(out)[-1]["end"]
        self.assertEqual((end["reads_ok"], end["reads_failed"]), (total - failed, failed))
        report = json.loads((out / "report.json").read_text())
        self.assertEqual(report["samples"]["reads_failed_percent"], round(100 * failed / total, 3))
        self.assertEqual(report["verdict"], INCOMPLETE, report["failures"] + report["shortfalls"])
        self.assertIn(
            f"{failed} of {total} state reads failed ({round(100 * failed / total, 3):g}%), over 1%",
            report["shortfalls"],
        )

    def test_soak_help_gives_every_fail_rule_and_shortfall(self) -> None:
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed), self.assertRaises(SystemExit) as leaving:
            verify_pico.main(["soak", "--help"])
        self.assertEqual(leaving.exception.code, 0)
        text = " ".join(printed.getvalue().split())
        for part in (
            "a changed reset_reason",
            "rising more than 4096 bytes from the second quarter to the third, and again from the third to the last",
            "it stopped early",
            "no successful command, playback poll or device poll",
            "a request kind without a success for longer than its cap",
            "over 1% of the state reads failed",
            "no successful diagnostics sample, or more than 600 s without one",
            "no connection shape in all three of the second, third and last quarters, so growth is unmeasured",
            "reads GET /api/state once more",
        ):
            self.assertIn(part, text)

    def test_ctrl_c_ends_a_soak_early_and_it_is_incomplete(self) -> None:
        self.pico.interrupt_on_read = 3
        out = self.work / "soak"
        started = time.monotonic()
        code, printed = self.run_soak(out, "0.01")
        self.assertLess(time.monotonic() - started, 20)
        self.assertEqual(code, 1)
        end = self.lines(out)[-1]["end"]
        self.assertTrue(end["stopped_early"])
        self.assertLess(end["t"], 36)
        report = json.loads((out / "report.json").read_text())
        self.assertEqual(report["verdict"], INCOMPLETE)
        self.assertTrue(any(reason.startswith("it stopped after") for reason in report["shortfalls"]))
        self.assertIn("**Verdict: INCOMPLETE**", printed)

        code, _ = self.run_tool("report", str(out))
        self.assertEqual(code, 1)
        self.assertEqual(json.loads((out / "report.json").read_text())["verdict"], INCOMPLETE)

    def test_a_killed_soak_is_reported_as_stopped_at_its_last_sample(self) -> None:
        out = self.work / "soak"
        self.run_soak(out)
        kept = (out / "samples.jsonl").read_text().splitlines()[:-1]
        (out / "samples.jsonl").write_text("\n".join(kept) + '\n{"t":9.9,"di')
        code, printed = self.run_tool("report", str(out))
        self.assertEqual(code, 1)
        self.assertIn("samples.jsonl has no end line", printed)
        self.assertEqual(json.loads((out / "report.json").read_text())["verdict"], INCOMPLETE)

    def test_a_soak_never_overwrites_an_earlier_one(self) -> None:
        out = self.work / "soak"
        out.mkdir()
        (out / "samples.jsonl").write_text("earlier\n")
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr):
            code, _ = self.run_soak(out)
        self.assertEqual(code, 2)
        self.assertIn("already exists", stderr.getvalue())
        self.assertEqual((out / "samples.jsonl").read_text(), "earlier\n")

    # --- hang --------------------------------------------------------------------------------

    def run_hang(self, timeout: str = "3") -> tuple[int, str, Dict[str, Any]]:
        out = self.work / "hang"
        code, printed = self.run_tool("hang", "--host", self.host, "--out", str(out), "--timeout", timeout)
        return code, printed, json.loads((out / "hang.json").read_text())

    def test_a_watchdog_reset_passes(self) -> None:
        code, printed, result = self.run_hang()
        self.assertEqual(code, 0, printed)
        self.assertEqual(result["verdict"], PASS)
        self.assertEqual(result["hang_status"], 202)
        self.assertEqual(result["before"]["reset_reason"], "power_on")
        self.assertGreater(result["before"]["uptime_ms"], 600_000)
        self.assertEqual(result["after"]["reset_reason"], "watchdog")
        self.assertLess(result["after"]["uptime_ms"], 1_000 * result["answered_again_s"] + 100)
        self.assertIsNotNone(result["stopped_answering_s"])
        self.assertGreaterEqual(result["answered_again_s"], 0.3)
        self.assertIn("hang: PASS", printed)

    def test_a_404_fails_and_says_to_flash_the_debug_build(self) -> None:
        self.pico.hang_status = 404
        code, printed, result = self.run_hang()
        self.assertEqual(code, 1)
        self.assertEqual((result["verdict"], result["hang_status"]), (FAIL, 404))
        self.assertIn("pico2_w_debug", result["reason"])
        self.assertIn("pico2_w_debug", printed)

    def test_another_reset_reason_fails(self) -> None:
        self.pico.reboot_reason = "brown_out"
        code, _, result = self.run_hang()
        self.assertEqual(code, 1)
        self.assertEqual(result["verdict"], FAIL)
        self.assertEqual(result["after"]["reset_reason"], "brown_out")
        self.assertIn("came back with reset_reason brown_out, not watchdog", result["reason"])

    def test_a_pico_that_answers_without_rebooting_fails(self) -> None:
        self.pico.after_hang = "answer"
        code, _, result = self.run_hang("0.5")
        self.assertEqual(code, 1)
        self.assertEqual(result["verdict"], FAIL)
        self.assertIsNone(result["after"])
        self.assertIn("kept answering without rebooting", result["reason"])

    def test_no_reply_before_the_timeout_fails(self) -> None:
        self.pico.after_hang = "silent"
        code, _, result = self.run_hang("0.5")
        self.assertEqual(code, 1)
        self.assertEqual(result["verdict"], FAIL)
        self.assertIsNone(result["answered_again_s"])
        self.assertIsNotNone(result["stopped_answering_s"])
        self.assertIn("no reply came before the timeout of 0.5 s", result["reason"])

    def test_an_unreachable_first_report_fails(self) -> None:
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            self.host = f"127.0.0.1:{probe.getsockname()[1]}"
        code, _, result = self.run_hang()
        self.assertEqual(code, 1)
        self.assertEqual(result["verdict"], FAIL)
        self.assertIsNone(result["before"])
        self.assertIn("the first GET /api/diag got no report", result["reason"])


# A 211-byte token, a length nothing else prints, and a 32-byte generation.
TOKEN = b"AQD-refresh-token-marker-" + b"x" * 186
GENERATION = bytes(range(0xA0, 0xC0))


def record(sequence: int, magic: int = 0x50434C43, layout_version: int = 1,
           token_length: Optional[int] = None) -> bytes:
    """A record in core::ConfigRecord's documented layout: little-endian
    magic, layout version, token length and sequence, the generation, the
    token zero-padded to 512 bytes, then zlib's CRC-32 of those 556 bytes."""
    length = len(TOKEN) if token_length is None else token_length
    head = struct.pack("<IHHI", magic, layout_version, length, sequence)
    body = head + GENERATION + TOKEN.ljust(512, b"\0")
    return body + struct.pack("<I", zlib.crc32(body))


def dump(slot_a: bytes = b"", slot_b: bytes = b"") -> bytes:
    """Both sectors as picotool saves them: past what was programmed, a slot
    holds 0xFF, as an erased one does throughout."""
    return slot_a.ljust(4096, b"\xff") + slot_b.ljust(4096, b"\xff")


class SlotsTest(unittest.TestCase):
    def setUp(self) -> None:
        WORK_ROOT.mkdir(parents=True, exist_ok=True)
        self.work = Path(tempfile.mkdtemp(dir=WORK_ROOT))
        self.addCleanup(shutil.rmtree, self.work)
        self.path = self.work / "slots.bin"

    def run_slots(self, data: Optional[bytes]) -> Tuple[int, str, str]:
        if data is not None:
            self.path.write_bytes(data)
        printed, errors = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(printed), contextlib.redirect_stderr(errors):
            code = verify_pico.main(["slots", str(self.path)])
        return code, printed.getvalue(), errors.getvalue()

    def assert_decoded(self, data: bytes, *lines: str) -> None:
        code, printed, errors = self.run_slots(data)
        self.assertEqual((code, errors), (0, ""))
        self.assertEqual(
            printed.splitlines(),
            list(lines) + [f"reminder: {self.path} holds the refresh token in plain text: keep it private, "
                           "and delete it once you are done"],
        )
        shown = printed.replace(str(self.path), "DUMP")
        for secret in (TOKEN.decode(), TOKEN[:12].decode(), str(len(TOKEN)), "513", GENERATION.hex(),
                       GENERATION.hex().upper(), GENERATION.decode("latin-1")):
            self.assertNotIn(secret, shown)

    def test_a_torn_write_leaves_the_last_valid_record_the_newest(self) -> None:
        # The write into slot B stopped 300 bytes in: the rest is still erased.
        self.assert_decoded(
            dump(record(7), record(8)[:300]),
            "slot A: valid, sequence 7",
            "slot B: invalid (CRC)",
            "newest valid record: slot A, sequence 7",
        )

    def test_each_state_and_the_newest_valid_record(self) -> None:
        for slot_a, slot_b, lines in (
            (b"", b"", ("slot A: erased", "slot B: erased", "no valid record")),
            (record(7, magic=0x50434C44), b"", ("slot A: invalid (magic)", "slot B: erased", "no valid record")),
            (record(7), record(8, layout_version=2),
             ("slot A: valid, sequence 7", "slot B: invalid (layout version)", "newest valid record: slot A, sequence 7")),
            (record(7, token_length=513), record(8),
             ("slot A: invalid (token length)", "slot B: valid, sequence 8", "newest valid record: slot B, sequence 8")),
            (record(7), record(8),
             ("slot A: valid, sequence 7", "slot B: valid, sequence 8", "newest valid record: slot B, sequence 8")),
            (record(8), record(7),
             ("slot A: valid, sequence 8", "slot B: valid, sequence 7", "newest valid record: slot A, sequence 8")),
            # As the firmware picks: slot A on a tie.
            (record(7), record(7),
             ("slot A: valid, sequence 7", "slot B: valid, sequence 7", "newest valid record: slot A, sequence 7")),
        ):
            with self.subTest(lines=lines):
                self.assert_decoded(dump(slot_a, slot_b), *lines)

    def test_a_missing_dump_or_one_of_another_size_is_a_usage_error(self) -> None:
        for data, message in (
            (None, "cannot read"),
            (dump()[:4096], "is 4096 bytes, not the 8192 of both slots"),
            (dump() + b"\xff", "is 8193 bytes, not the 8192 of both slots"),
        ):
            with self.subTest(message=message):
                code, printed, errors = self.run_slots(data)
                self.assertEqual((code, printed), (2, ""))
                self.assertTrue(errors.startswith("verify_pico: "), errors)
                self.assertIn(message, errors)
                self.assertIn(f"picotool save -r 0x103FD000 0x103FF000 {self.path}", errors)

    def test_the_tool_reads_the_layout_that_config_record_hpp_declares(self) -> None:
        for name, value in (
            ("kMagic", verify_pico.RECORD_MAGIC),
            ("kLayoutVersion", verify_pico.RECORD_LAYOUT_VERSION),
            ("kSize", verify_pico.RECORD_SIZE),
        ):
            self.assertEqual(declared("core/config_record.hpp", name), value, name)
        self.assertEqual(declared("core/provisioned_config.hpp", "kRefreshTokenCapacity"), verify_pico.TOKEN_CAPACITY)


if __name__ == "__main__":
    unittest.main()
