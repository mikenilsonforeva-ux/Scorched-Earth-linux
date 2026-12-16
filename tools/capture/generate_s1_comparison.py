#!/usr/bin/env python3
"""Regenerate S1 comparison.md from comparison.json.

Fix: dos_date_pre_init/dos_time_pre_init must show observed DOS date/time
strings (details.dos_date_run*/dos_time_run*), not register dicts.
Also renders index/LCG values as sha256+LE for clarity.
No measurements are changed; this only reformats comparison.json.
"""
from __future__ import annotations

import json
import sys
from pathlib import Path


def render_row(key: str, cmp: dict) -> tuple[str, str]:
    d = cmp["details"]
    if key == "dos_date_pre_init":
        return ("; ".join(d.get("dos_date_run1", [])), "; ".join(d.get("dos_date_run2", [])))
    if key == "dos_time_pre_init":
        return ("; ".join(d.get("dos_time_run1", [])), "; ".join(d.get("dos_time_run2", [])))
    if key == "init_regs":
        return (str(d.get("init_regs_run1", "")), str(d.get("init_regs_run2", "")))
    if key == "post_regs":
        return (str(d.get("post_regs_run1", "")), str(d.get("post_regs_run2", "")))
    if key.endswith("_index") or key.endswith("_lcg_low") or key.endswith("_lcg_high"):
        return (
            f"sha256={d.get(key + '_sha256_run1', '')} le={d.get(key + '_run1_le', '')}",
            f"sha256={d.get(key + '_sha256_run2', '')} le={d.get(key + '_run2_le', '')}",
        )
    return (str(d.get(key + "_sha256_run1", "")), str(d.get(key + "_sha256_run2", "")))


def main(argv: list[str]) -> int:
    if len(argv) != 3:
        print("usage: generate_s1_comparison.py COMPARISON_JSON OUT_MD", file=sys.stderr)
        return 2
    cmp = json.loads(Path(argv[1]).read_text(encoding="utf-8"))
    d = cmp["details"]
    rows = [
        "dos_date_pre_init",
        "dos_time_pre_init",
        "pre_init_r250_state",
        "post_init_r250_state",
        "pre_init_r250_index",
        "post_init_r250_index",
        "pre_init_lcg_low",
        "post_init_lcg_low",
        "pre_init_lcg_high",
        "post_init_lcg_high",
        "init_regs",
        "post_regs",
    ]
    out = []
    out.append("# S1 Comparison")
    out.append("")
    out.append("| item | same? | run1 | run2 |")
    out.append("|---|---:|---|---|")
    for k in rows:
        if k in cmp.get("same", {}):
            r1v, r2v = render_row(k, cmp)
            out.append(f"| {k} | {cmp['same'][k]} | {r1v} | {r2v} |")
    out.append("")
    out.append("## Notes")
    out.append(f"- pre_init r250 word diff count: {d.get('pre_init_r250_state_word_diff_count')}")
    out.append(f"- post_init r250 word diff count: {d.get('post_init_r250_state_word_diff_count')}")
    out.append(f"- run1 r250 pre==post: {d.get('run1_r250_state_pre_eq_post')}")
    out.append(f"- run2 r250 pre==post: {d.get('run2_r250_state_pre_eq_post')}")
    Path(argv[2]).write_text("\n".join(out) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
