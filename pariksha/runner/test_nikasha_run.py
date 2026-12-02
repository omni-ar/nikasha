"""Unit tests for the host runner's parser and verdict logic.

The verdict is what turns CI red, so each way a run can go wrong gets a
test proving it is caught.
"""

import os
import sys

sys.path.insert(0, os.path.dirname(__file__))

from nikasha_run import parse_lines, verdict  # noqa: E402

GOOD = [
    "PARIKSHA BEGIN platform=qemu tests=3",
    "PARIKSHA RESULT a PASS -",
    "PARIKSHA RESULT b SKIP missing CAP_DMA",
    "PARIKSHA RESULT c PASS -",
    "PARIKSHA SUMMARY pass=2 fail=0 skip=1",
]


def test_clean_run_passes():
    rep = parse_lines(GOOD)
    assert rep.platform == "qemu" and rep.declared == 3
    assert [r.status for r in rep.results] == ["PASS", "SKIP", "PASS"]
    assert rep.results[1].detail == "missing CAP_DMA"
    assert verdict(rep, 0, False) == []


def test_crlf_is_tolerated():
    rep = parse_lines([line + "\r" for line in GOOD])
    assert verdict(rep, 0, False) == []


def test_failure_is_caught():
    lines = GOOD[:1] + ["PARIKSHA RESULT a FAIL t.c:3 CHECK(x)"] + GOOD[2:4] + \
        ["PARIKSHA SUMMARY pass=1 fail=1 skip=1"]
    probs = verdict(parse_lines(lines), 1, False)
    assert any("failed: a" in p for p in probs)


def test_exit_zero_with_failure_is_inconsistent():
    lines = GOOD[:1] + ["PARIKSHA RESULT a FAIL t.c:3 CHECK(x)"] + GOOD[2:4] + \
        ["PARIKSHA SUMMARY pass=1 fail=1 skip=1"]
    probs = verdict(parse_lines(lines), 0, False)
    assert any("inconsistent" in p for p in probs)


def test_nonzero_exit_alone_fails():
    assert any("exit code 3" in p for p in verdict(parse_lines(GOOD), 3, False))


def test_crash_midway_is_incomplete():
    lines = GOOD[:2] + ["MULA FATAL unexpected exception cause=0x00000002"]
    probs = verdict(parse_lines(lines), 3, False)
    assert any("incomplete" in p for p in probs)
    assert any(p.startswith("fatal:") for p in probs)


def test_timeout_fails():
    assert "timed out" in verdict(parse_lines(GOOD[:2]), None, True)


def test_summary_mismatch_fails():
    lines = GOOD[:-1] + ["PARIKSHA SUMMARY pass=3 fail=0 skip=0"]
    assert any("disagrees" in p for p in verdict(parse_lines(lines), 0, False))


def test_duplicate_names_fail():
    lines = ["PARIKSHA BEGIN platform=qemu tests=2", "PARIKSHA RESULT a PASS -",
             "PARIKSHA RESULT a PASS -", "PARIKSHA SUMMARY pass=2 fail=0 skip=0"]
    assert any("duplicate" in p for p in verdict(parse_lines(lines), 0, False))


def test_no_output_fails():
    probs = verdict(parse_lines([]), 0, False)
    assert "no PARIKSHA BEGIN line" in probs


def test_negative_control_passes_only_on_its_own_failure():
    lines = ["PARIKSHA BEGIN platform=qemu tests=2", "PARIKSHA RESULT a PASS -",
             "PARIKSHA RESULT negative_control FAIL n.c:5 CHECK_EQ(1, 2) 0x1 != 0x2",
             "PARIKSHA SUMMARY pass=1 fail=1 skip=0"]
    assert verdict(parse_lines(lines), 1, False, expect_fail="negative_control") == []


def test_negative_control_rejects_extra_failures():
    lines = ["PARIKSHA BEGIN platform=qemu tests=2", "PARIKSHA RESULT a FAIL x.c:1 CHECK(0)",
             "PARIKSHA RESULT negative_control FAIL n.c:5 CHECK_EQ(1, 2) 0x1 != 0x2",
             "PARIKSHA SUMMARY pass=0 fail=2 skip=0"]
    assert verdict(parse_lines(lines), 1, False, expect_fail="negative_control") != []


def test_negative_control_rejects_a_pass():
    lines = ["PARIKSHA BEGIN platform=qemu tests=1", "PARIKSHA RESULT negative_control PASS -",
             "PARIKSHA SUMMARY pass=1 fail=0 skip=0"]
    assert verdict(parse_lines(lines), 0, False, expect_fail="negative_control") != []
