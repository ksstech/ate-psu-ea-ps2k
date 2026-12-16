#!/usr/bin/env python3
"""Read-only GitHub outreach auditor for EA-PS 2000B driver repositories (P3.2.2).

Queries GitHub via `gh api` to check whether target repositories are archived or active,
and identifies relevant issues/discussions mentioning SCPI, 10-bit resolution, or calibration.
Never posts any comments automatically.
"""

from __future__ import annotations

import argparse
import json
import pathlib
import subprocess
import sys

TARGET_REPOS = [
    "ksstech/eez-psu-ps2k",
    "KozhinovAlexander/eaps2000",
    "ssproessig/Python-PS2000B",
    "wittrup/EA-PS2000B",
    "yeold/eaps2000panel",
]

KEYWORDS = (
    "scpi",
    "10-bit",
    "10 bit",
    "resolution",
    "step",
    "46",
    "calibrat",
    "firmware",
    "protocol",
    "binary",
    "2342",
    "2384",
    "triple",
)

POLITE_REPLY = (
    "For anyone still using an EA-PS 2000B Triple (PS 2342-06B / 10B / 2384-05B) "
    "and running into the proprietary binary protocol or 10-bit (46.5 mV) voltage step limit: "
    "we recently released an open-source bare-metal firmware "
    "(https://github.com/ksstech/ate-psu-ea-ps2k) that adds native SCPI-99 directly over USB CDC, "
    "13-bit PWM (~4 mV calibrated accuracy across 0.5-42 V), programmable slew/power-foldback, "
    "and a hands-free updater — while leaving the factory bootloader and calibration EEPROM "
    "untouched so it is 100% reversible to stock."
)


def gh_api(endpoint: str) -> dict | list | None:
    proc = subprocess.run(["gh", "api", endpoint], capture_output=True, text=True)
    if proc.returncode != 0:
        return None
    return json.loads(proc.stdout)


def audit_repo(slug: str) -> dict:
    meta = gh_api(f"repos/{slug}")
    if not isinstance(meta, dict):
        return {"repo": slug, "error": "Not found or inaccessible via gh api"}

    issues = gh_api(f"repos/{slug}/issues?state=all&per_page=50") or []
    matches = []
    for item in issues:
        if "pull_request" in item:
            continue
        blob = f"{item.get('title', '')}\n{item.get('body') or ''}".lower()
        hits = [kw for kw in KEYWORDS if kw in blob]
        if hits:
            matches.append(
                {
                    "number": item["number"],
                    "state": item["state"],
                    "title": item["title"],
                    "url": item["html_url"],
                    "updated_at": item["updated_at"][:10],
                    "hits": hits,
                }
            )

    return {
        "repo": slug,
        "url": meta.get("html_url"),
        "archived": meta.get("archived", False),
        "stars": meta.get("stargazers_count", 0),
        "pushed_at": (meta.get("pushed_at") or "")[:10],
        "has_discussions": meta.get("has_discussions", False),
        "matches": matches,
    }


def render_markdown(results: list[dict]) -> str:
    lines = [
        "# GitHub Cross-Link Target Audit (`P3.2.2`)",
        "",
        "Read-only scan of EA-PS 2000B repositories to avoid posting on archived or irrelevant threads.",
        "",
        "| Repository | Status | Stars | Last Push | Relevant Issues | Action |",
        "|---|---|---:|---|---:|---|",
    ]
    for r in results:
        if "error" in r:
            lines.append(f"| `{r['repo']}` | Error | — | — | — | {r['error']} |")
            continue
        status = "ARCHIVED (skip)" if r["archived"] else "Active"
        if r["repo"].startswith("ksstech/"):
            action = "Update README & release notes (own repo)"
        elif r["archived"]:
            action = "Skip (archived)"
        elif r["matches"]:
            action = f"Review {len(r['matches'])} candidate issue(s)"
        else:
            action = "No matching SCPI/resolution issues found"
        lines.append(
            f"| [{r['repo']}]({r['url']}) | {status} | {r['stars']} | {r['pushed_at']} | {len(r['matches'])} | {action} |"
        )

    lines.append("")
    lines.append("## Candidate Issues (Human-Gated — Review Before Commenting)")
    any_candidate = False
    for r in results:
        if r.get("archived") or r.get("error") or r["repo"].startswith("ksstech/"):
            continue
        if not r["matches"]:
            continue
        any_candidate = True
        lines.append(f"\n### `{r['repo']}`")
        for m in r["matches"]:
            lines.append(
                f"- **#{m['number']}** (`{m['state']}`, updated `{m['updated_at']}`, matched: `{', '.join(m['hits'])}`): "
                f"[{m['title']}]({m['url']})"
            )
            lines.append("  ```bash")
            lines.append(f"  gh issue comment {m['number']} --repo {r['repo']} --body {json.dumps(POLITE_REPLY)}")
            lines.append("  ```")

    if not any_candidate:
        lines.append("\nNo non-archived third-party candidate issues matched the keyword filter.")

    return "\n".join(lines) + "\n"


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", type=pathlib.Path, help="Optional Markdown file path to save the audit report")
    args = ap.parse_args()

    results = [audit_repo(slug) for slug in TARGET_REPOS]
    report = render_markdown(results)
    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(report, encoding="utf-8")
        print(f"Wrote audit report to {args.out}")
    else:
        sys.stdout.write(report)


if __name__ == "__main__":
    main()
