#!/usr/bin/env bash
# Publish both installers and an optional signed COS appcast for one release.
set -euo pipefail

if (( $# < 3 || $# > 4 )); then
  echo "usage: $0 <tag> <macOS.dmg> <Windows.exe> [lumen-appcast.xml]" >&2
  exit 2
fi

if [[ -n "${LUMEN_COSCLI_CONFIG:-}" ]]; then
  : "${LUMEN_COSCLI_ALIAS:?LUMEN_COSCLI_ALIAS is required}"
  command -v coscli >/dev/null
else
  : "${COS_SECRET_ID:?COS_SECRET_ID is required}"
  : "${COS_SECRET_KEY:?COS_SECRET_KEY is required}"
fi
python3 -c 'import qcloud_cos, crcmod' || { echo "cos-python-sdk-v5 is required" >&2; exit 1; }

: "${COS_BUCKET:?COS_BUCKET is required}"
: "${COS_REGION:?COS_REGION is required}"
export COS_BUCKET COS_REGION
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
import base64
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from xml.etree import ElementTree as ET

work, base, tag, notes, mac, windows, appcast = sys.argv[1:]
work = Path(work)
if not re.fullmatch(r"v\d+\.\d+\.\d+(?:[.-][0-9A-Za-z.-]+)?", tag):
    sys.exit(f"Invalid release tag: {tag}")

def sign_ed25519(payload_bytes: bytes) -> str:
    private_key = os.environ.get("MVPVIEW_SPARKLE_PRIVATE_KEY", "").strip()
    if not private_key:
        return ""
    raw = base64.b64decode(private_key, validate=True)
    seed = raw[:32]
    try:
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
        sig = Ed25519PrivateKey.from_private_bytes(seed).sign(payload_bytes)
        return base64.b64encode(sig).decode("ascii")
    except ImportError:
        pass
    if sys.platform == "darwin":
        result = subprocess.run(
            ["/usr/bin/swift", "-e", """
import CryptoKit
import Foundation
let seed = Data(base64Encoded: readLine()!)!
let payload = Data(base64Encoded: readLine()!)!
let key = try Curve25519.Signing.PrivateKey(rawRepresentation: seed)
let sig = try key.signature(for: payload)
print(sig.base64EncodedString())
"""],
            input=f"{base64.b64encode(seed).decode('ascii')}\n{base64.b64encode(payload_bytes).decode('ascii')}\n",
            capture_output=True,
            text=True,
        )
        if result.returncode == 0 and result.stdout.strip():
            return result.stdout.strip()
    sys.exit("MVPVIEW_SPARKLE_PRIVATE_KEY is set, but Ed25519 signing requires Python cryptography or macOS Swift CryptoKit.")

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
    size = source.stat().st_size
    sha256_hex = digest.hexdigest()
    entry = {"name": name, "size": size,
             "digest": f"sha256:{sha256_hex}",
             "browser_download_url": f"{base}/releases/{tag}/{name}"}
    if name.endswith("-windows-x64-setup.exe"):
        payload = f"Lumen-Update-v1\n{tag}\n{name}\n{size}\n{sha256_hex}\n".encode("utf-8")
        signature = sign_ed25519(payload)
        if signature:
            entry["ed25519_signature"] = signature
    assets.append(entry)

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
    "html_url": os.environ.get("DOWNLOAD_PAGE_URL", "https://lumen-image-viewer.pages.dev/#download"),
    "body": Path(notes).read_text(encoding="utf-8"),
    "draft": False,
    "prerelease": not bool(re.fullmatch(r"v\d+\.\d+\.\d+", tag)),
    "assets": assets,
}
(work / "release.json").write_text(json.dumps(release, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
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
  local source="$1" key="$2" content_type="${3:-}"
  echo "Transferring ${source##*/} to cos://${COS_BUCKET}/${key}"
  python3 - "$source" "$key" "$content_type" "$work" <<'PY'
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from urllib.request import Request, urlopen

import crcmod
from qcloud_cos import CosConfig, CosS3Client
from qcloud_cos.cos_exception import CosClientError, CosServiceError

source, key, content_type, work = sys.argv[1:]
bucket = os.environ["COS_BUCKET"]
region = os.environ["COS_REGION"]


def has_matching_object(path, size):
    url = f"https://{bucket}.cos.{region}.myqcloud.com/{key}"
    request = Request(url, method="HEAD", headers={"Cache-Control": "no-cache"})
    try:
        with urlopen(request, timeout=15) as response:
            headers = response.headers
    except OSError:
        return False
    crc_header = headers.get("x-cos-hash-crc64ecma")
    if not crc_header or headers.get("Content-Length") != str(size):
        return False
    crc = crcmod.Crc(0x142F0E1EBA9EA3693, initCrc=0, xorOut=0xFFFFFFFFFFFFFFFF, rev=True)
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            crc.update(chunk)
    return str(crc.crcValue) == crc_header


def upload_multipart(path, size, headers):
    # Use a new upload so credentials scoped to release objects do not need bucket-wide listing.
    part_size = max(1024 * 1024, (size + 9999) // 10000)
    print(f"Initiating multipart upload for {key}", flush=True)
    upload_id = client.create_multipart_upload(Bucket=bucket, Key=key, **headers)["UploadId"]

    def upload_part(number):
        with path.open("rb") as stream:
            stream.seek((number - 1) * part_size)
            data = stream.read(part_size)
        result = client.upload_part(Bucket=bucket, Key=key, UploadId=upload_id,
                                    PartNumber=number, Body=data, EnableMD5=True)
        return {"PartNumber": number, "ETag": result["ETag"]}

    try:
        count = (size + part_size - 1) // part_size
        print(f"Uploading {count} parts for {key}", flush=True)
        with ThreadPoolExecutor(max_workers=4) as executor:
            parts = []
            for part in executor.map(upload_part, range(1, count + 1)):
                parts.append(part)
                if len(parts) % 4 == 0 or len(parts) == count:
                    print(f"Uploaded {len(parts)}/{count} parts for {key}", flush=True)
        print(f"Completing multipart upload for {key}", flush=True)
        client.complete_multipart_upload(Bucket=bucket, Key=key, UploadId=upload_id,
                                         MultipartUpload={"Part": parts})
    except Exception:
        try:
            client.abort_multipart_upload(Bucket=bucket, Key=key, UploadId=upload_id)
        except (CosClientError, CosServiceError):
            print(f"Could not abort the incomplete multipart upload for {key}", file=sys.stderr)
        raise


if content_type:
    path = Path(source).resolve()
    size = path.stat().st_size
    if has_matching_object(path, size):
        print(f"Reusing {key} after matching size and CRC64", flush=True)
        sys.exit(0)

if coscli_config := os.environ.get("LUMEN_COSCLI_CONFIG"):
    target = f"cos://{os.environ['LUMEN_COSCLI_ALIAS']}"
    command = ["coscli", "cp", "--config-path", coscli_config, "--init-skip",
               "--disable-log", "--check-point=false", "--fail-output=false", "--process-log=false",
               "--err-retry-num", "2"]
    if content_type:
        command += [str(path), f"{target}/{key}", "--part-size", "1", "--thread-num", "4",
                    "--meta", f"Content-Type:{content_type}#Cache-Control:no-cache"]
    else:
        command += [f"{target}/{source}", f"{target}/{key}", "--part-size", "64"]
    sys.exit(subprocess.call(command, cwd=work))

config = CosConfig(
    Region=region, Scheme="https", Timeout=60, AutoSwitchDomainOnRetry=True,
    SecretId=os.environ["COS_SECRET_ID"].strip(),
    SecretKey=os.environ["COS_SECRET_KEY"].strip(),
    Token=os.environ.get("COS_SESSION_TOKEN", "").strip() or None,
)
client = CosS3Client(config, retry=2)
try:
    if content_type:
        headers = {"ContentType": content_type, "CacheControl": "no-cache"}
        if size > 1024 * 1024:
            upload_multipart(path, size, headers)
        else:
            client.put_object(Bucket=bucket, Key=key, Body=path.read_bytes(), EnableMD5=True, **headers)
    else:
        client.copy_object(Bucket=bucket, Key=key,
                           CopySource={"Bucket": bucket, "Region": region, "Key": source})
except CosServiceError as error:
    sys.exit(f"COS HTTP {error.get_status_code()}: {error.get_error_code()} ({error.get_request_id()})")
except CosClientError:
    sys.exit(f"COS client failed while transferring {key} after retrying the request")
PY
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
  transfer "$source" "$key" "$content_type"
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
  transfer "releases/$tag/${mac_installer##*/}" latest/Lumen-latest-arm64.dmg
  verify_public_size latest/Lumen-latest-arm64.dmg "$mac_size"
  transfer "releases/$tag/${windows_installer##*/}" latest/Lumen-Setup-latest.exe
  verify_public_size latest/Lumen-Setup-latest.exe "$windows_size"
  upload "$work/release.json" latest/release.json 'application/json; charset=utf-8'
  echo "Published $tag as the latest stable COS release."
else
  echo "Published $tag under releases/ without changing the latest stable release."
fi
