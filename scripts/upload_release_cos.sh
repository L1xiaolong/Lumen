#!/usr/bin/env bash
# Publish both installers and an optional signed COS appcast for one release.
set -euo pipefail

if (( $# < 3 || $# > 4 )); then
  echo "usage: $0 <tag> <macOS.dmg> <Windows.exe> [lumen-appcast.xml]" >&2
  exit 2
fi

: "${COS_SECRET_ID:?COS_SECRET_ID is required}"
: "${COS_SECRET_KEY:?COS_SECRET_KEY is required}"
command -v coscli >/dev/null || { echo "coscli is required" >&2; exit 1; }

export COS_BUCKET="${COS_BUCKET:-lumen-1328255054}"
export COS_REGION="${COS_REGION:-ap-guangzhou}"
base="https://${COS_BUCKET}.cos.${COS_REGION}.myqcloud.com"
tag="$1"
mac_installer="$2"
windows_installer="$3"
appcast="${4:-}"
notes="${RELEASE_NOTES_FILE:-RELEASE_NOTES.md}"

umask 077
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT

# Validate all local assets and compute their digests before uploading any of them.
python3 - "$work" "$base" "$tag" "$notes" "$mac_installer" "$windows_installer" "$appcast" <<'PY'
import hashlib
import json
import os
from pathlib import Path
import re
import sys
from xml.etree import ElementTree as ET

work, base, tag, notes, mac, windows, appcast = sys.argv[1:]
work = Path(work)
if not re.fullmatch(r"v\d+\.\d+\.\d+(?:[.-][0-9A-Za-z.-]+)?", tag):
    sys.exit(f"Invalid release tag: {tag}")

files = [(Path(mac), f"Lumen-{tag}-macos-arm64.dmg"),
         (Path(windows), f"Lumen-{tag}-windows-x64-setup.exe")]
if appcast:
    files.append((Path(appcast), "lumen-appcast.xml"))
assets = []
for source, name in files:
    if source.name != name or not source.is_file() or source.stat().st_size == 0:
        sys.exit(f"Missing, empty, or unexpected release asset: {source} (expected {name})")
    digest = hashlib.sha256()
    with source.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    assets.append({"name": name, "size": source.stat().st_size,
                   "digest": f"sha256:{digest.hexdigest()}",
                   "browser_download_url": f"{base}/releases/{tag}/{name}"})

if appcast:
    sparkle = "http://www.andymatuschak.org/xml-namespaces/sparkle"
    item = ET.parse(appcast).find("channel/item")
    enclosure = item.find("enclosure") if item is not None else None
    version = re.match(r"v(\d+\.\d+\.\d+)", tag)[1]
    if (enclosure is None or item.findtext(f"{{{sparkle}}}version") != version
            or enclosure.get("url") != assets[0]["browser_download_url"]
            or enclosure.get("length") != str(assets[0]["size"])
            or not enclosure.get(f"{{{sparkle}}}edSignature")):
        sys.exit("Appcast must contain a signed enclosure for this release's COS DMG.")

release = {
    "tag_name": tag,
    "html_url": "https://lumen-image-viewer.pages.dev/#download",
    "body": Path(notes).read_text(encoding="utf-8"),
    "draft": False,
    "prerelease": not bool(re.fullmatch(r"v\d+\.\d+\.\d+", tag)),
    "assets": assets,
}
(work / "release.json").write_text(json.dumps(release, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
# COSCLI accepts JSON configuration as YAML. Keep credentials out of its arguments.
config = {"cos": {"base": {
    "protocol": "https",
    "secretid": os.environ["COS_SECRET_ID"].strip(),
    "secretkey": os.environ["COS_SECRET_KEY"].strip(),
    "sessiontoken": os.environ.get("COS_SESSION_TOKEN", "").strip(),
    "disableencryption": "true",
    "disableautofetchbuckettype": "true",
}, "buckets": [{"name": os.environ["COS_BUCKET"], "alias": "lumen", "region": os.environ["COS_REGION"],
                 "endpoint": f"cos.{os.environ['COS_REGION']}.myqcloud.com"}]}}
(work / "cos.yaml").write_text(json.dumps(config), encoding="utf-8")
PY

promote=false
if [[ "$tag" =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
  status="$(curl --silent --show-error --retry 3 --max-time 30 \
    --header 'Cache-Control: no-cache' --output "$work/current.json" \
    --write-out '%{http_code}' "$base/latest/release.json")"
  case "$status" in
    404) promote=true ;;
    200)
      promote="$(python3 - "$work" <<'PY'
import json
from pathlib import Path
import re
import sys

work = Path(sys.argv[1])
current, release = [json.loads((work / name).read_text(encoding="utf-8"))
                    for name in ("current.json", "release.json")]

def version(manifest):
    tag = manifest["tag_name"]
    if not re.fullmatch(r"v\d+\.\d+\.\d+", tag):
        sys.exit(f"Invalid stable release tag in COS manifest: {tag}")
    return tuple(map(int, tag[1:].split(".")))

if version(current) == version(release) and current["assets"] != release["assets"]:
    sys.exit("The current COS release has different assets. Retry with the original artifacts or use a new tag.")
print("true" if version(release) >= version(current) else "false")
PY
)"
      ;;
    *) echo "Cannot read COS release manifest (HTTP $status)" >&2; exit 1 ;;
  esac
fi

transfer() {
  local source="$1" key="$2"
  shift 2
  case "$source" in
    /*|cos://*) ;;
    *) source="$PWD/$source" ;;
  esac
  echo "Uploading ${source##*/} to cos://${COS_BUCKET}/${key}"
  if ! (
    cd "$work"
    coscli cp "$source" "cos://lumen/${key}" \
      "$@" --err-retry-num 2 --disable-log -c "$work/cos.yaml"
  ); then
    for report in "$work"/coscli_output/*/error.report; do
      if [[ -s "$report" ]]; then
        tail -n 8 "$report" |
          sed -E 's/(q-(ak|signature)=)[^&[:space:]]+/\1[redacted]/g' >&2
      fi
    done
    return 1
  fi
}

verify_public_size() {
  local key="$1" size="$2" length
  length="$(curl --silent --show-error --fail --retry 3 --max-time 30 --head \
    --header 'Cache-Control: no-cache' "$base/$key" | tr -d '\r' |
    awk 'tolower($1) == "content-length:" { bytes = $2 } END { print bytes }')" || return 1
  if [[ "$length" != "$size" ]]; then
    echo "Unexpected public object size for $key: ${length:-missing}, expected $size" >&2
    return 1
  fi
}

upload() {
  local source="$1" key="$2" content_type="$3"
  # Use a single upload for current installers and reserve multipart for larger files.
  transfer "$source" "$key" --part-size 64 --thread-num 6 \
    --meta "Content-Type:${content_type}#Cache-Control:no-cache"
  verify_public_size "$key" "$(wc -c < "$source" | tr -d '[:space:]')"
  if [[ "$key" == */release.json ]]; then
    curl --silent --show-error --fail --retry 3 --max-time 30 \
      --header 'Cache-Control: no-cache' --output "$work/public.json" "$base/$key"
    cmp "$work/public.json" "$source"
  fi
}

mac_size="$(wc -c < "$mac_installer" | tr -d '[:space:]')"
windows_size="$(wc -c < "$windows_installer" | tr -d '[:space:]')"
if [[ "$promote" == true ]] && cmp -s "$work/current.json" "$work/release.json" &&
    verify_public_size "releases/$tag/${mac_installer##*/}" "$mac_size" &&
    verify_public_size "releases/$tag/${windows_installer##*/}" "$windows_size" &&
    verify_public_size latest/Lumen-latest-arm64.dmg "$mac_size" &&
    verify_public_size latest/Lumen-Setup-latest.exe "$windows_size" &&
    { [[ -z "$appcast" ]] || verify_public_size "releases/$tag/lumen-appcast.xml" \
        "$(wc -c < "$appcast" | tr -d '[:space:]')"; } &&
    curl --silent --show-error --fail --retry 3 --max-time 30 \
      --output "$work/public.json" "$base/releases/$tag/release.json" &&
    cmp -s "$work/public.json" "$work/release.json"; then
  echo "COS already serves the verified $tag release. Reusing its objects."
  exit 0
fi

upload "$mac_installer" "releases/$tag/${mac_installer##*/}" application/octet-stream
upload "$windows_installer" "releases/$tag/${windows_installer##*/}" application/octet-stream
if [[ -n "$appcast" ]]; then
  upload "$appcast" "releases/$tag/lumen-appcast.xml" application/xml
fi
upload "$work/release.json" "releases/$tag/release.json" 'application/json; charset=utf-8'

if [[ "$promote" == true ]]; then
  transfer "cos://lumen/releases/$tag/${mac_installer##*/}" latest/Lumen-latest-arm64.dmg --part-size 64
  verify_public_size latest/Lumen-latest-arm64.dmg "$mac_size"
  transfer "cos://lumen/releases/$tag/${windows_installer##*/}" latest/Lumen-Setup-latest.exe --part-size 64
  verify_public_size latest/Lumen-Setup-latest.exe "$windows_size"
  upload "$work/release.json" latest/release.json 'application/json; charset=utf-8'
  echo "Published $tag as the latest stable COS release."
else
  echo "Published $tag under releases/ without changing the latest stable release."
fi
