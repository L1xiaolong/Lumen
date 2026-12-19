#!/usr/bin/env python3
"""Synchronize a published Lumen release to COS and verify both update channels."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from email.parser import BytesParser
import fcntl
import hashlib
from html.parser import HTMLParser
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory, gettempdir
from xml.etree import ElementTree as ET


REPOSITORY = "L1xiaolong/Lumen"
DEFAULT_SITE = "https://lumen-image-viewer.pages.dev"
SPARKLE = "{http://www.andymatuschak.org/xml-namespaces/sparkle}"
APPCAST = "lumen-appcast.xml"
BLOCK_SIZE = 1024 * 1024


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def fetch(url, *, head=False, origin=None, byte_range=None):
    command = ["curl", "--fail", "--silent", "--show-error", "--location",
               "--proto", "=https", "--proto-redir", "=https", "--connect-timeout", "10",
               "--max-time", "60", "--retry", "2", "--header", "Cache-Control: no-cache"]
    if head:
        command.append("--head")
    if origin:
        command.extend(("--header", f"Origin: {origin}"))
    if byte_range:
        start, end, _ = byte_range
        command.extend(("--range", f"{start}-{end}", "--max-filesize", str(end - start + 1)))
    with TemporaryDirectory() as temporary:
        header_path = Path(temporary) / "headers"
        data = subprocess.check_output([*command, "--dump-header", str(header_path), url])
        response = header_path.read_bytes().strip().split(b"\r\n\r\n")[-1]
    status, _, fields = response.partition(b"\r\n")
    headers = BytesParser().parsebytes(fields)
    if byte_range:
        size = byte_range[2]
        require(status.split()[1] == b"206" and
                headers.get("Content-Range") == f"bytes {start}-{end}/{size}" and
                len(data) == end - start + 1, f"Unexpected response for bytes {start}-{end}")
    return headers, data


def github_release(tag, names):
    release = json.loads(subprocess.check_output(
        ["gh", "api", f"repos/{REPOSITORY}/releases/tags/{tag}"]))
    require(release["tag_name"] == tag and not release["draft"] and not release["prerelease"],
            f"GitHub does not have a published stable release for {tag}")
    assets = {asset["name"]: asset for asset in release["assets"]}
    for name in names:
        asset = assets.get(name, {})
        require(asset.get("state") == "uploaded" and asset.get("size", 0) > 0 and
                re.fullmatch(r"sha256:[0-9a-f]{64}", asset.get("digest") or "") and
                asset.get("browser_download_url") ==
                f"https://github.com/{REPOSITORY}/releases/download/{tag}/{name}",
                f"GitHub Release is missing verified metadata for {name}")
    return release, {name: assets[name] for name in names}


def download_asset(path, asset):
    url, size = asset["browser_download_url"], asset["size"]
    print(f"Downloading {path.name} from GitHub", flush=True)
    if size <= BLOCK_SIZE:
        path.write_bytes(fetch(url)[1])
        return

    def download_block(start):
        end = min(start + BLOCK_SIZE, size) - 1
        _, data = fetch(url, byte_range=(start, end, size))
        require(os.pwrite(output.fileno(), data, start) == len(data), f"Short write to {path.name}")

    with path.open("wb") as output, ThreadPoolExecutor(max_workers=12) as pool:
        output.truncate(size)
        for completed, _ in enumerate(pool.map(download_block, range(0, size, BLOCK_SIZE)), 1):
            if completed % 8 == 0:
                print(f"Downloaded {min(completed * BLOCK_SIZE, size) // BLOCK_SIZE} MiB of {path.name}",
                      flush=True)


def validate_local_asset(path, asset):
    import crcmod

    digest = hashlib.sha256()
    crc = crcmod.Crc(0x142F0E1EBA9EA3693, initCrc=0, xorOut=0xFFFFFFFFFFFFFFFF, rev=True)
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(BLOCK_SIZE), b""):
            digest.update(block)
            crc.update(block)
    require(path.stat().st_size == asset["size"] and f"sha256:{digest.hexdigest()}" == asset["digest"],
            f"Local file does not match GitHub Release: {path}")
    return str(crc.crcValue)


def local_environment(config_path, bucket, region, site):
    environment = dict(os.environ, COS_BUCKET=bucket, COS_REGION=region,
                       DOWNLOAD_PAGE_URL=f"{site}/#download",
                       PATH=f"{Path(sys.executable).parent}{os.pathsep}{os.environ['PATH']}")
    environment.pop("LUMEN_COSCLI_CONFIG", None)
    environment.pop("LUMEN_COSCLI_ALIAS", None)
    if any(environment.get(key, "").strip() for key in ("COS_SECRET_ID", "COS_SECRET_KEY")):
        require(all(environment.get(key, "").strip() for key in ("COS_SECRET_ID", "COS_SECRET_KEY")),
                "Set both COS_SECRET_ID and COS_SECRET_KEY in the local environment")
        return environment

    import yaml

    try:
        config = yaml.safe_load(config_path.read_text(encoding="utf-8"))["cos"]
        profiles = config["buckets"]
        profile = next(entry for entry in profiles if entry.get("name") == bucket)
    except (OSError, ValueError, yaml.YAMLError, KeyError, StopIteration, TypeError, AttributeError):
        raise RuntimeError(f"Configure {bucket} in {config_path}, or set local COS environment credentials") from None
    require(profile.get("region") in (None, region), f"The COSCLI bucket must be in {region}")
    alias = profile.get("alias") or bucket
    require(isinstance(alias, str) and re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", alias) and
            sum((entry.get("alias") or entry["name"]) == alias for entry in profiles) == 1,
            f"Configure a unique COSCLI alias for {bucket}")
    require(shutil.which("coscli"), "Install coscli to use a COSCLI profile, or set local COS environment credentials")
    environment.update(LUMEN_COSCLI_CONFIG=str(config_path.resolve()), LUMEN_COSCLI_ALIAS=alias)
    return environment


class DownloadLinks(HTMLParser):
    def __init__(self):
        super().__init__()
        self.links = {}

    def handle_starttag(self, tag, attrs):
        attributes = dict(attrs)
        if tag == "a" and attributes.get("data-platform") in ("macos", "windows"):
            self.links[attributes["data-platform"]] = attributes.get("href")


def verify_channels(tag, assets, cos_base, site, local_checksums=None):
    headers, data = fetch(f"{cos_base}/latest/release.json", origin=site)
    manifest = json.loads(data)
    require(manifest.get("tag_name") == tag and not manifest.get("draft") and not manifest.get("prerelease"),
            f"The public update manifest shows {manifest.get('tag_name')}, expected {tag}")
    require(headers.get("Access-Control-Allow-Origin") in (site, "*"),
            "COS does not allow the website to read the update manifest")
    require(json.loads(fetch(f"{cos_base}/releases/{tag}/release.json")[1]) == manifest,
            "The versioned and latest COS manifests differ")
    require(manifest.get("html_url") == f"{site}/#download", "The in-app download page URL is incorrect")

    links = DownloadLinks()
    links.feed(fetch(f"{site}/")[1].decode())
    javascript = fetch(f"{site}/app.js")[1].decode()
    require(cos_base in javascript and "/latest/release.json" in javascript,
            "The live website no longer reads the COS release manifest")
    mirrored = {asset["name"]: asset for asset in manifest["assets"]}
    for name, asset in assets.items():
        entry = mirrored.get(name, {})
        require(entry.get("size") == asset["size"] and entry.get("digest") == asset["digest"] and
                entry.get("browser_download_url") == f"{cos_base}/releases/{tag}/{name}",
                f"Incorrect update manifest entry for {name}")

    platforms = (("macos", f"Lumen-{tag}-macos-arm64.dmg", "Lumen-latest-arm64.dmg"),
                 ("windows", f"Lumen-{tag}-windows-x64-setup.exe", "Lumen-Setup-latest.exe"))
    for platform, name, alias in platforms:
        versioned_url = mirrored[name]["browser_download_url"]
        alias_url = f"{cos_base}/latest/{alias}"
        require(links.links.get(platform) in (alias_url, versioned_url),
                f"Website download link for {platform} points to an unexpected URL")
        versioned = fetch(versioned_url, head=True)[0]
        fixed = fetch(alias_url, head=True)[0]
        crc = versioned.get("x-cos-hash-crc64ecma")
        require(versioned.get("Content-Length") == fixed.get("Content-Length") == str(assets[name]["size"]) and
                crc and crc == fixed.get("x-cos-hash-crc64ecma"),
                f"Website download object and versioned installer differ for {platform}")
        if local_checksums is not None:
            require(crc == local_checksums[name], f"COS installer differs from the original file for {platform}")

    xml = fetch(mirrored[APPCAST]["browser_download_url"])[1]
    require(len(xml) == assets[APPCAST]["size"] and f"sha256:{hashlib.sha256(xml).hexdigest()}" ==
            assets[APPCAST]["digest"], "COS appcast differs from the signed GitHub release asset")
    item = ET.fromstring(xml).find("channel/item")
    enclosure = item.find("enclosure") if item is not None else None
    mac = mirrored[platforms[0][1]]
    require(enclosure is not None and item.findtext(f"{SPARKLE}version") == tag[1:] and
            enclosure.get("url") == mac["browser_download_url"] and
            enclosure.get("length") == str(mac["size"]) and enclosure.get(f"{SPARKLE}edSignature"),
            "The signed macOS update does not point to this version's COS installer")
    print(f"Verified website downloads and in-app updates for {tag} on macOS and Windows.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tag", help="Published stable GitHub tag, for example v2.0.3")
    parser.add_argument("--bucket", default=os.environ.get("COS_BUCKET", ""),
                        help="Tencent Cloud COS bucket name (or set COS_BUCKET)")
    parser.add_argument("--region", default=os.environ.get("COS_REGION", ""),
                        help="Tencent Cloud COS region (or set COS_REGION)")
    parser.add_argument("--site", default=os.environ.get("DOWNLOAD_PAGE_URL", DEFAULT_SITE).split("#", 1)[0].rstrip("/"),
                        help=f"Website origin serving download links (default: {DEFAULT_SITE})")
    parser.add_argument("--assets-dir", type=Path, help="Use existing local installers and signed appcast")
    parser.add_argument("--cos-config", type=Path, default=Path.home() / ".cos.yaml",
                        help="COSCLI configuration for local credentials (default: ~/.cos.yaml)")
    parser.add_argument("--verify-only", action="store_true", help="Check public channels without uploading")
    args = parser.parse_args()
    tag = args.tag
    bucket = args.bucket.strip()
    region = args.region.strip()
    site = args.site.strip().rstrip("/")
    require(bucket and region, "COS_BUCKET and COS_REGION (or --bucket and --region) are required")
    require(re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+", tag), "Expected a stable tag such as v2.0.3")
    cos_base = f"https://{bucket}.cos.{region}.myqcloud.com"
    names = (f"Lumen-{tag}-macos-arm64.dmg", f"Lumen-{tag}-windows-x64-setup.exe", APPCAST)
    release, assets = github_release(tag, names)
    if args.verify_only:
        checksums = None
        if args.assets_dir:
            directory = args.assets_dir.expanduser()
            checksums = {name: validate_local_asset(directory / name, assets[name]) for name in names}
        verify_channels(tag, assets, cos_base, site, checksums)
        return

    environment = local_environment(args.cos_config.expanduser(), bucket, region, site)
    subprocess.run([sys.executable, "-c", "import qcloud_cos, crcmod"], check=True)

    lock = Path(gettempdir()) / f"lumen-cos-sync-{os.getuid()}.lock"
    with lock.open("a") as lock_file, TemporaryDirectory(prefix="lumen-cos-sync-") as temporary:
        try:
            fcntl.flock(lock_file, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise RuntimeError("A local Lumen COS sync is already running") from None
        working = Path(temporary)
        directory = args.assets_dir.expanduser().resolve() if args.assets_dir else working
        checksums = {}
        for name in names:
            path = directory / name
            if not args.assets_dir:
                download_asset(path, assets[name])
            checksums[name] = validate_local_asset(path, assets[name])
        notes = working / "RELEASE_NOTES.md"
        notes.write_text(release.get("body") or "", encoding="utf-8")
        environment["RELEASE_NOTES_FILE"] = str(notes)
        uploader = Path(__file__).with_name("upload_release_cos.sh")
        subprocess.run(["bash", str(uploader), tag, *(str(directory / name) for name in names)],
                       env=environment, check=True)
        verify_channels(tag, assets, cos_base, site, checksums)


if __name__ == "__main__":
    try:
        main()
    except (ImportError, OSError, RuntimeError, ValueError, ET.ParseError, subprocess.CalledProcessError) as error:
        sys.exit(f"COS sync failed: {error}")
