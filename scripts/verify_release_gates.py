#!/usr/bin/env python3
"""Release quality gates for Lumen (OPT-083):
1. Packaged artifact and unpacked bundle size budgets.
2. Forbidden runtime component blacklist (fat x86_64 slices on arm64, QtWidgets,
   QtShaderTools, ICU DLLs on MSVC builds, qmltooling/qmldbg, *.qmltypes, *.spdx).
3. Optional startup waterfall regression threshold.
"""

from __future__ import annotations

import argparse
import json
import math
import os
import subprocess
import sys
from pathlib import Path

FORBIDDEN_SUBSTRINGS = (
    "QtWidgets",
    "QtTest",
    "Qt6Test",
    "libqmacstyle",
    "QtShaderTools",
    "Qt6ShaderTools",
    "qmltooling",
    "qmldbg_",
    "Qt6QuickControls2Windows",
)

FORBIDDEN_WINDOWS_ICU = (
    "libicudt",
    "libicuin",
    "libicuuc",
)

FORBIDDEN_SUFFIXES = (
    ".qmltypes",
    ".spdx",
)


def dir_size_bytes(root: Path) -> int:
    if root.is_file():
        return root.stat().st_size
    total = 0
    for dirpath, _, filenames in os.walk(root):
        for name in filenames:
            p = Path(dirpath) / name
            if not p.is_symlink():
                total += p.stat().st_size
    return total


def check_blacklist(root: Path, forbid_icu: bool) -> list[str]:
    violations: list[str] = []
    if not root.exists():
        return [f"Bundle path does not exist: {root}"]
    if root.is_file():
        return violations
    for dirpath, dirnames, filenames in os.walk(root):
        rel_dir = str(Path(dirpath).relative_to(root))
        for d in dirnames:
            rel = f"{rel_dir}/{d}" if rel_dir != "." else d
            for token in FORBIDDEN_SUBSTRINGS:
                if token in rel:
                    violations.append(f"Forbidden directory/framework: {rel}")
        for name in filenames:
            rel = f"{rel_dir}/{name}" if rel_dir != "." else name
            lower = name.lower()
            for suffix in FORBIDDEN_SUFFIXES:
                if lower.endswith(suffix):
                    violations.append(f"Forbidden file suffix ({suffix}): {rel}")
            for token in FORBIDDEN_SUBSTRINGS:
                if token in rel:
                    violations.append(f"Forbidden runtime file ({token}): {rel}")
            if forbid_icu:
                for token in FORBIDDEN_WINDOWS_ICU:
                    if token in lower:
                        violations.append(f"Forbidden ICU runtime DLL: {rel}")
    return violations


def check_macos_thin_arm64(app_bundle: Path) -> list[str]:
    violations: list[str] = []
    if sys.platform != "darwin":
        return violations
    for subdir in ("Contents/MacOS", "Contents/Frameworks", "Contents/PlugIns"):
        base = app_bundle / subdir
        if not base.exists():
            continue
        for dirpath, _, filenames in os.walk(base):
            for name in filenames:
                p = Path(dirpath) / name
                if p.is_symlink():
                    continue
                if not (name.endswith(".dylib") or name.endswith(".so") or os.access(p, os.X_OK)):
                    continue
                proc = subprocess.run(
                    ["lipo", "-info", str(p)],
                    capture_output=True,
                    text=True,
                    check=False,
                )
                if proc.returncode == 0 and "x86_64" in proc.stdout:
                    rel = p.relative_to(app_bundle)
                    violations.append(f"Fat/x86_64 Mach-O slice found in arm64 bundle: {rel}")
    main_bin = app_bundle / "Contents/MacOS/Lumen"
    if main_bin.exists():
        otool = subprocess.run(["otool", "-L", str(main_bin)], capture_output=True, text=True, check=False)
        if otool.returncode == 0:
            for forbidden in ("QtTest", "QtWidgets", "QtShaderTools"):
                if forbidden in otool.stdout:
                    violations.append(f"Production binary links forbidden framework: {forbidden}")
    return violations


def check_startup_log(log_path: Path, max_first_frame_ms: float, mode: str = "auto") -> list[str]:
    if not log_path.is_file():
        return [f"Startup log not found: {log_path}"]
    viewer = False
    timings: dict[str, float] = {}
    for line in log_path.read_text(encoding="utf-8", errors="replace").splitlines():
        try:
            record = json.loads(line)
        except json.JSONDecodeError:
            continue
        if not isinstance(record, dict):
            continue
        event = record.get("event") or record.get("name")
        if not isinstance(event, str):
            continue
        viewer |= event in {"viewer.open", "viewer.image_requested", "viewer.preview_ready",
                            "viewer.first_image_drawn", "viewer.first_image_submitted"}
        ms = record.get("elapsedMs")
        if ms is None and isinstance(record.get("context"), dict):
            ms = record["context"].get("elapsedMs")
        if type(ms) in (float, int) and 0 <= ms < math.inf:
            timings.setdefault(event, float(ms))

    if mode == "viewer" or (mode == "auto" and viewer):
        expected = "viewer.first_image_submitted"
    else:
        expected = "window.first_frame" if "window.first_frame" in timings else "startup.first_frame"
    if expected not in timings:
        return [f"Missing {expected} in {log_path} (enable LUMEN_STARTUP_TRACE=1)"]
    elapsed = timings[expected]
    print(f"[gate] {expected}: {elapsed:.1f} ms")
    if elapsed > max_first_frame_ms:
        return [f"Startup regression: {expected} {elapsed:.1f} ms > budget {max_first_frame_ms:.1f} ms"]
    return []


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify Lumen release quality gates.")
    parser.add_argument("--bundle", type=Path, help="Unpacked .app or Windows dist directory")
    parser.add_argument("--installer", type=Path, help="Packaged .dmg or setup .exe")
    parser.add_argument("--max-bundle-mib", type=float, default=0.0, help="Max unpacked size (MiB)")
    parser.add_argument("--max-installer-mib", type=float, default=0.0, help="Max installer size (MiB)")
    parser.add_argument("--forbid-icu", action="store_true", help="Fail if ICU DLLs are present")
    parser.add_argument("--require-thin-arm64", action="store_true", help="Fail if x86_64 Mach-O slices exist")
    parser.add_argument("--startup-mode", choices=["viewer", "workspace", "auto"], default="auto")
    parser.add_argument("--startup-log", type=Path, help="Optional JSONL startup log")
    parser.add_argument("--max-first-frame-ms", type=float, default=500.0, help="Startup budget (ms)")
    args = parser.parse_args()

    failures: list[str] = []
    if args.bundle:
        size_mib = dir_size_bytes(args.bundle) / (1024.0 * 1024.0)
        print(f"[gate] Unpacked bundle size: {size_mib:.2f} MiB ({args.bundle})")
        if args.max_bundle_mib > 0 and size_mib > args.max_bundle_mib:
            failures.append(
                f"Unpacked bundle {size_mib:.2f} MiB exceeds budget {args.max_bundle_mib:.2f} MiB"
            )
        failures.extend(check_blacklist(args.bundle, args.forbid_icu))
        if args.require_thin_arm64:
            failures.extend(check_macos_thin_arm64(args.bundle))

    if args.installer:
        if not args.installer.exists():
            failures.append(f"Installer not found: {args.installer}")
        else:
            size_mib = args.installer.stat().st_size / (1024.0 * 1024.0)
            print(f"[gate] Installer size: {size_mib:.2f} MiB ({args.installer})")
            if args.max_installer_mib > 0 and size_mib > args.max_installer_mib:
                failures.append(
                    f"Installer {size_mib:.2f} MiB exceeds budget {args.max_installer_mib:.2f} MiB"
                )

    if args.startup_log:
        failures.extend(check_startup_log(args.startup_log, args.max_first_frame_ms, args.startup_mode))

    if failures:
        print("[gate] FAILED with violations:", file=sys.stderr)
        for item in failures:
            print(f"  - {item}", file=sys.stderr)
        return 1

    print("[gate] ALL RELEASE GATES PASSED")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
