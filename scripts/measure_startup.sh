#!/usr/bin/env bash
# Launches Lumen a fixed number of times and prints the startup waterfall recorded by the
# diagnostics service, so launch optimizations can be verified against real numbers.
#
# Usage:
#   scripts/measure_startup.sh [app-bundle] [directory-or-image]
# Environment:
#   RUNS=N     Launch count (default 3)
#   DELAY=ms   Screenshot delay that ends each run (default 1800)
#   STARTUP_LOG_OUT=path   Copy the verified session log for a release gate
#
# Each run launches the app with --screenshot --screenshot-native so the process exits on its
# own after the delay, then parses that session's JSONL log. All timings are milliseconds from
# process start (diagnostics::startupElapsedMs).
set -euo pipefail

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
app="${1:-$script_dir/../build/macos-preset-release/src/qml/Lumen.app}"
target="${2:-$HOME/Pictures}"
runs="${RUNS:-3}"
delay="${DELAY:-1800}"
diagnostics_root="${LUMEN_DIAGNOSTICS_ROOT:-$HOME/Library/Application Support/MvpView/Lumen/diagnostics}"

if [[ ! -d "$app" ]]; then
    echo "App bundle not found: $app" >&2
    exit 1
fi
if [[ -f "$target" ]]; then
    launch=(--viewer "$target")
    description="image=${target##*/}"
    expected="viewer.first_image_submitted"
elif [[ -d "$target" ]]; then
    launch=(--workspace "$target")
    description="items=$(find "$target" -maxdepth 1 | wc -l | tr -d ' ')"
    expected="startup.first_frame"
else
    echo "Path to open not found: $target" >&2
    exit 1
fi

binary="$app/Contents/MacOS/Lumen"
for i in $(seq "$runs"); do
    mkdir -p /tmp/lumen-startup-measure
    screenshot="/tmp/lumen-startup-measure/run-$i.png"
    stderr_log="/tmp/lumen-startup-measure/run-$i.log"
    rm -f "$screenshot" "$stderr_log"
    if ! env -u QT_PLUGIN_PATH -u QML_IMPORT_PATH -u QML2_IMPORT_PATH \
        -u DYLD_LIBRARY_PATH -u DYLD_FRAMEWORK_PATH \
        LUMEN_STARTUP_TRACE=1 "$binary" --screenshot "$screenshot" --screenshot-native \
        --screenshot-delay "$delay" "${launch[@]}" >"$stderr_log" 2>&1; then
        status=$?
        echo "run $i: packaged app exited with status $status" >&2
        cat "$stderr_log" >&2
        exit "$status"
    fi

    session="$(ls -t "$diagnostics_root" 2>/dev/null | head -1)"
    if [[ -z "$session" ]]; then
        echo "run $i: no diagnostics session found under $diagnostics_root" >&2
        exit 1
    fi
    log="$(ls "$diagnostics_root/$session"/log-*.jsonl 2>/dev/null | sort | tail -1)"
    if [[ -z "$log" || ! -s "$log" ]]; then
        echo "run $i: session $session has no log file yet" >&2
        exit 1
    fi
    echo "== run $i  session $session  $description =="
    python3 - "$log" "$expected" <<'PY'
import json, sys

milestone_order = [
    "settings.migrated", "application.start", "qml.loading", "qml.loaded",
    "scenegraph.initialized", "window.shown", "startup.first_frame",
    "viewer.open", "viewer.image_requested", "viewer.qml_ready", "viewer.surface_created",
    "viewer.window_shown", "viewer.preview_ready", "viewer.first_image_submitted", "viewer.first_image_drawn",
    "directory.restore_start", "directory.restored", "directory.open",
    "directory.snapshot_applied", "directory.first_content", "thumbnail.first_ready",
    "directory.scan_complete",
]
rows = {}
with open(sys.argv[1], encoding="utf-8") as handle:
    for line in handle:
        try:
            record = json.loads(line)
        except json.JSONDecodeError:
            continue
        name = record.get("event", "")
        context = record.get("context", {})
        if isinstance(context, dict) and "elapsedMs" in context:
            rows.setdefault(name, int(context["elapsedMs"]))

order = {name: index for index, name in enumerate(milestone_order)}
previous = 0
width = max(map(len, rows), default=0)
for name, elapsed in sorted(rows.items(), key=lambda row: (row[1], order.get(row[0], len(order)))):
    print(f"  {name:<{width}}  {elapsed:>6} ms  (+{elapsed - previous:>4} ms)")
    previous = elapsed
if sys.argv[2] not in rows:
    raise SystemExit(f"Run did not reach {sys.argv[2]}.")
PY
    if [[ -n "${STARTUP_LOG_OUT:-}" ]]; then
        cp "$log" "$STARTUP_LOG_OUT"
    fi
    echo
done
