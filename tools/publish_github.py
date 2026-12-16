#!/usr/bin/env python3
"""Automated GitHub public launch metadata, release check, and post-launch telemetry CLI.

Defaults to --dry-run (zero mutations). Requires GitHub CLI (`gh`) authenticated for ksstech.
"""

from __future__ import annotations

import argparse
import json
import shlex
import subprocess
import sys

REPO = "ksstech/ate-psu-ea-ps2k"

ABOUT_DESCRIPTION = (
    "Native SCPI-99 open-source firmware for EA Elektro-Automatik PS 2000 B Triple "
    "power supplies (PS 2342-06B / 2342-10B / 2384-05B) — 13-bit PWM, 4 mV DMM "
    "accuracy, quadratic calibration, hands-free USB updater, 100% reversible."
)

# 17 core topics from docs/public-launch-kit.md + 3 broad discovery tags (GitHub max = 20)
TOPICS = [
    "ea-ps2000b",
    "elektro-automatik",
    "ps2342-06b",
    "ps2342",
    "ps2000b",
    "scpi",
    "scpi-99",
    "power-supply",
    "lab-power-supply",
    "open-firmware",
    "lpc1752",
    "lpc1315",
    "bare-metal",
    "ate",
    "eez-studio",
    "calibration",
    "reverse-engineering",
    "arm-cortex-m3",
    "test-equipment",
    "embedded",
]


def run_cmd(cmd: list[str], apply: bool) -> subprocess.CompletedProcess | None:
    printable = " ".join(shlex.quote(c) for c in cmd)
    if not apply:
        print(f"[DRY-RUN] {printable}")
        return None
    print(f"[RUN] {printable}")
    return subprocess.run(cmd, check=True, text=True)


def gh_json(endpoint: str) -> dict | list:
    out = subprocess.check_output(["gh", "api", endpoint], text=True)
    return json.loads(out)


def apply_metadata(repo: str, apply: bool, make_public: bool, enable_discussions: bool) -> None:
    assert len(TOPICS) <= 20, f"GitHub allows at most 20 topics (got {len(TOPICS)})"
    if make_public:
        run_cmd(
            [
                "gh",
                "repo",
                "edit",
                repo,
                "--visibility",
                "public",
                "--accept-visibility-change-consequences",
            ],
            apply=apply,
        )

    cmd = ["gh", "repo", "edit", repo, "--description", ABOUT_DESCRIPTION]
    for topic in TOPICS:
        cmd.extend(["--add-topic", topic])
    if enable_discussions:
        cmd.append("--enable-discussions")
    run_cmd(cmd, apply=apply)

    if not apply:
        print("\nNote: Upload docs/figures/social_preview.png (1280x640) in GitHub -> Settings -> General -> Social preview.")


def check_release(repo: str, tag: str) -> None:
    print(f"Checking GitHub Release {tag} on {repo}...")
    rel = gh_json(f"repos/{repo}/releases/tags/{tag}")
    assets = {a["name"]: (a["size"], a["download_count"]) for a in rel.get("assets", [])}
    required = [
        "ps2342_open.bin",
        "riser_open_flash.bin",
        "updater_installer.bin",
        "dumper.bin",
        "SHA256SUMS.txt",
    ]
    missing = [name for name in required if name not in assets]
    print(f"Release URL: {rel.get('html_url')}")
    for name, (sz, dl) in sorted(assets.items()):
        print(f"  - {name:24s} {sz:8,d} B  ({dl} downloads)")
    if missing:
        print(f"ERROR: Missing release assets: {', '.join(missing)}", file=sys.stderr)
        sys.exit(1)
    print("OK: All required release assets are present.")


def print_metrics(repo: str) -> None:
    info = gh_json(f"repos/{repo}")
    views = gh_json(f"repos/{repo}/traffic/views")
    clones = gh_json(f"repos/{repo}/traffic/clones")
    refs = gh_json(f"repos/{repo}/traffic/popular/referrers")
    releases = gh_json(f"repos/{repo}/releases")

    print(f"# Telemetry Snapshot — {repo}")
    print(f"- Visibility: `{info.get('visibility')}`")
    print(f"- Stars: **{info.get('stargazers_count', 0)}** | Forks: **{info.get('forks_count', 0)}** | Open Issues: **{info.get('open_issues_count', 0)}**")
    print(f"- 14-day Views: **{views.get('count', 0)}** ({views.get('uniques', 0)} unique)")
    print(f"- 14-day Clones: **{clones.get('count', 0)}** ({clones.get('uniques', 0)} unique)")

    if refs:
        print("\n## Top Referrers (14d)")
        for r in refs[:10]:
            print(f"- `{r['referrer']}`: {r['count']} views ({r['uniques']} unique)")

    if releases:
        print("\n## Release Asset Downloads")
        for rel in releases[:3]:
            total = sum(a.get("download_count", 0) for a in rel.get("assets", []))
            print(f"- `{rel['tag_name']}`: {total} total downloads")
            for a in rel.get("assets", []):
                print(f"  - `{a['name']}`: {a['download_count']}")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo", default=REPO, help=f"GitHub owner/repo (default: {REPO})")
    ap.add_argument("--apply", action="store_true", help="Execute gh mutations (default is dry-run)")
    ap.add_argument("--make-public", action="store_true", help="Also flip repository visibility to public")
    ap.add_argument("--no-discussions", action="store_true", help="Do not enable GitHub Discussions")
    ap.add_argument("--check-release", metavar="TAG", help="Verify published release assets for TAG (e.g. v0.5.6)")
    ap.add_argument("--metrics", action="store_true", help="Print GitHub traffic, stars, referrers, and downloads")
    args = ap.parse_args()

    if args.check_release:
        check_release(args.repo, args.check_release)
        return
    if args.metrics:
        print_metrics(args.repo)
        return

    apply_metadata(
        repo=args.repo,
        apply=args.apply,
        make_public=args.make_public,
        enable_discussions=not args.no_discussions,
    )


if __name__ == "__main__":
    main()
