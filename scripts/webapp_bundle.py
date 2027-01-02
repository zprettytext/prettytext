#!/usr/bin/env python3
"""Package a built webapps.zip into a web app bundle, then optionally upload it.

The runtime counterpart is WebAppBundle.cpp: a client fetches

    https://plugin.prettytext.cc/webapp/api<hostApi>/manifest.json

where ``hostApi`` is the API the client implements (WebAppBundle::kHostApi).
Bundles are published per API channel, so a client can only ever reach bundles
built for its own API; an old client keeps reading its own channel and never
sees a newer one. When the manifest advertises a newer ``bundle.version``, the
client downloads the referenced zip, verifies size + sha256 and installs it
under %APPDATA%\\prettytext\\webapp\\<version>\\webapps.zip.

``--api`` selects the channel; ``--base-url``/``--prefix`` default to it.

Bump ``--version`` on every publish: the client downloads only when the
manifest version is newer than what is installed, so republishing the same
version is ignored.

Usage (from the repository root):
    # Local package only
    python scripts/webapp_bundle.py --version 2026.10.05.1

    # Package and upload to Cloudflare R2, then prune old bundles
    python scripts/webapp_bundle.py --version 2026.10.05.1 --upload

    # Inspect what an upload would do
    python scripts/webapp_bundle.py --version 2026.10.05.1 --upload --dry-run

Upload credentials come from the environment (same as upload_syntax_plugins.py):
    R2_ACCESS_KEY_ID / R2_SECRET_ACCESS_KEY / R2_ENDPOINT (also R2_EENPOINT)

Output layout (the package step; sync/upload target is ``webapp/api<api>/``):
    <out>/manifest.json
    <out>/webapps-<version>.zip
"""

from __future__ import annotations

import argparse
import hashlib
import hmac
import json
import os
import pathlib
import shutil
import socket
import sys
import urllib.error
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET
import zipfile
from datetime import datetime, timezone

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent

# Bump when the manifest schema changes; mirrored by WebAppBundle.cpp.
SCHEMA = 1
# Host bundle API the client implements. Mirrors WebAppBundle::kHostApi.
API = 5
# Host base for the per-API channels. WebAppBundle.cpp reads
# "<base>/api<kHostApi>/manifest.json", so a client physically cannot pull a
# bundle built for a newer API; old clients keep reading their own channel.
BUNDLE_HOST_BASE = "https://plugin.prettytext.cc/webapp/"
DEFAULT_INPUT = "projects/PrettyRes/zip/webapps.zip"
DEFAULT_OUT = "release/webapp-bundle"
# Written by webapp/src/scripts/post-build.js and embedded in PrettyRes.dll as
# IDR_JSON_WEBAPP_VERSION. Used as the default --version so the built-in
# baseline and the published bundle stay on the same version number.
VERSION_RESOURCE = "projects/PrettyRes/json/webapp_version.json"

# R2 upload (S3-compatible). The object prefix defaults to the base URL path so
# the public URL and the upload target stay in sync.
DEFAULT_BUCKET = "prettytext-plugin"
REGION = "auto"
SERVICE = "s3"


# ---------------------------------------------------------------------------
# Packaging
# ---------------------------------------------------------------------------

def _display(path: pathlib.Path) -> str:
    try:
        return str(path.relative_to(ROOT))
    except ValueError:
        return str(path)


def _sha256(path: pathlib.Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _bundle_base_url(api: int) -> str:
    return f"{BUNDLE_HOST_BASE}api{api}/"


def _built_version() -> str:
    try:
        data = json.loads((ROOT / VERSION_RESOURCE).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return ""
    version = data.get("version", "") if isinstance(data, dict) else ""
    return version if isinstance(version, str) else ""


def _validate_version(version: str) -> None:
    # The version becomes a directory name on the client, so keep it portable.
    if not version or not all(c.isalnum() or c in "._-" for c in version):
        raise SystemExit(
            f"[X] invalid --version {version!r}: use letters, digits, '.', '_' or '-'."
        )


def _check_zip(path: pathlib.Path) -> None:
    if not path.is_file():
        raise SystemExit(f"[X] input bundle not found: {path}")
    try:
        with zipfile.ZipFile(path) as archive:
            if not archive.namelist():
                raise SystemExit(f"[X] input bundle is empty: {path}")
    except zipfile.BadZipFile:
        raise SystemExit(f"[X] input bundle is not a valid zip: {path}")


# ---------------------------------------------------------------------------
# R2 / S3 upload (AWS Signature V4, standard library only)
# ---------------------------------------------------------------------------

def _hmac(key: bytes, msg: str) -> bytes:
    return hmac.new(key, msg.encode("utf-8"), hashlib.sha256).digest()


def _encode(value: str) -> str:
    return urllib.parse.quote(value, safe="-_.~")


def _sign(method: str, host: str, path: str, payload: bytes, access_key: str,
          secret_key: str, query: dict | None = None, content_type: str | None = None,
          cache_control: str | None = None) -> tuple[str, str, str, dict, str]:
    now = datetime.now(timezone.utc)
    amz_date = now.strftime("%Y%m%dT%H%M%SZ")
    date_stamp = now.strftime("%Y%m%d")
    payload_hash = hashlib.sha256(payload).hexdigest()
    canonical_uri = urllib.parse.quote(path, safe="/~")

    canonical_query = "&".join(
        f"{_encode(k)}={_encode(v)}" for k, v in sorted((query or {}).items())
    )

    headers = {
        "host": host,
        "x-amz-content-sha256": payload_hash,
        "x-amz-date": amz_date,
    }
    if content_type:
        headers["content-type"] = content_type
    if cache_control:
        headers["cache-control"] = cache_control
    names = sorted(headers)
    canonical_headers = "".join(f"{name}:{headers[name]}\n" for name in names)
    signed_headers = ";".join(names)
    canonical_request = "\n".join(
        [method, canonical_uri, canonical_query, canonical_headers, signed_headers, payload_hash]
    )
    scope = f"{date_stamp}/{REGION}/{SERVICE}/aws4_request"
    string_to_sign = "\n".join(
        [
            "AWS4-HMAC-SHA256",
            amz_date,
            scope,
            hashlib.sha256(canonical_request.encode("utf-8")).hexdigest(),
        ]
    )
    k_date = _hmac(("AWS4" + secret_key).encode("utf-8"), date_stamp)
    k_region = _hmac(k_date, REGION)
    k_service = _hmac(k_region, SERVICE)
    k_signing = _hmac(k_service, "aws4_request")
    signature = hmac.new(k_signing, string_to_sign.encode("utf-8"), hashlib.sha256).hexdigest()
    authorization = (
        f"AWS4-HMAC-SHA256 Credential={access_key}/{scope}, "
        f"SignedHeaders={signed_headers}, Signature={signature}"
    )
    return amz_date, payload_hash, authorization, headers, canonical_query


def _request(method: str, endpoint: str, bucket: str, key: str, payload: bytes,
             access_key: str, secret_key: str, timeout: int = 120,
             query: dict | None = None, content_type: str | None = None,
             cache_control: str | None = None) -> tuple[int, str]:
    host = endpoint
    path = f"/{bucket}/{key}" if key else f"/{bucket}"
    _, _, authorization, headers, canonical_query = _sign(
        method, host, path, payload, access_key, secret_key, query, content_type, cache_control
    )
    url = f"https://{host}{urllib.parse.quote(path, safe='/~')}"
    if canonical_query:
        url += "?" + canonical_query
    req = urllib.request.Request(url, data=payload if method == "PUT" else None, method=method)
    for name, value in headers.items():
        req.add_header(name, value)
    req.add_header("Authorization", authorization)
    if method == "PUT":
        req.add_header("Content-Length", str(len(payload)))
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return resp.status, resp.read().decode("utf-8", "replace")
    except urllib.error.HTTPError as exc:
        return exc.code, exc.read().decode("utf-8", "replace")


def _content_type(name: str) -> str:
    if name.endswith(".json"):
        return "application/json"
    if name.endswith(".zip"):
        return "application/zip"
    return "application/octet-stream"


def _cache_control(name: str) -> str:
    # A content change bumps the version, so the zip is immutable; the manifest
    # must stay fresh so new versions are picked up.
    if name.endswith(".json"):
        return "no-cache"
    return "public, max-age=31536000, immutable"


def _list_objects(endpoint: str, bucket: str, prefix: str, access_key: str,
                  secret_key: str) -> list[str]:
    keys: list[str] = []
    token = None
    while True:
        query = {"list-type": "2", "prefix": prefix}
        if token:
            query["continuation-token"] = token
        status, body = _request("GET", endpoint, bucket, "", b"", access_key, secret_key,
                                timeout=60, query=query)
        if status != 200:
            raise SystemExit(f"[X] list failed: HTTP {status}\n{body[:400]}")
        root = ET.fromstring(body)
        for element in root.iter():
            if element.tag.split("}")[-1] == "Key" and element.text:
                keys.append(element.text)
        truncated = any(
            element.tag.split("}")[-1] == "IsTruncated" and (element.text or "").lower() == "true"
            for element in root.iter()
        )
        token = None
        if truncated:
            for element in root.iter():
                if element.tag.split("}")[-1] == "NextContinuationToken":
                    token = element.text
        if not truncated or not token:
            break
    return keys


def _put_object(endpoint: str, bucket: str, key: str, path: pathlib.Path,
                access_key: str, secret_key: str, dry_run: bool) -> None:
    payload = path.read_bytes()
    if dry_run:
        print(f"  [dry-run] PUT {key} ({len(payload):,d} B)")
        return
    try:
        status, body = _request(
            "PUT", endpoint, bucket, key, payload, access_key, secret_key,
            content_type=_content_type(path.name),
            cache_control=_cache_control(path.name),
        )
    except (urllib.error.URLError, socket.timeout) as exc:
        raise SystemExit(f"[X] upload failed for {key}: {exc}")
    if status not in (200, 201):
        raise SystemExit(f"[X] upload failed for {key}: HTTP {status}\n{body[:400]}")
    print(f"  uploaded {key}  ({len(payload):,d} B)")


def _prune_unreferenced(endpoint: str, bucket: str, prefix: str, keep: set[str],
                        access_key: str, secret_key: str, dry_run: bool) -> None:
    existing = _list_objects(endpoint, bucket, prefix, access_key, secret_key)
    stale = [key for key in existing if key not in keep and not key.endswith("/")]
    if not stale:
        print("no stale bundles to prune")
        return
    for key in sorted(stale):
        if dry_run:
            print(f"  [dry-run] DELETE {key}")
            continue
        status, body = _request("DELETE", endpoint, bucket, key, b"", access_key, secret_key)
        if status in (200, 204):
            print(f"  pruned {key}")
        else:
            print(f"  [!] prune failed for {key}: HTTP {status}")


def _upload(endpoint: str, bucket: str, prefix: str, out_dir: pathlib.Path,
            file_name: str, access_key: str, secret_key: str,
            dry_run: bool, prune: bool, base_url: str) -> None:
    manifest_key = prefix + "manifest.json"
    zip_key = prefix + file_name

    print(f"endpoint : {endpoint}")
    print(f"bucket   : {bucket}")
    print(f"prefix   : {prefix}")
    print()
    _put_object(endpoint, bucket, manifest_key, out_dir / "manifest.json",
                access_key, secret_key, dry_run)
    _put_object(endpoint, bucket, zip_key, out_dir / file_name,
                access_key, secret_key, dry_run)

    if prune:
        print()
        print("pruning bundles not referenced by the new manifest ...")
        _prune_unreferenced(endpoint, bucket, prefix,
                            {manifest_key, zip_key}, access_key, secret_key, dry_run)

    if dry_run:
        return
    status, _ = _request("HEAD", endpoint, bucket, manifest_key, b"", access_key, secret_key)
    print()
    if status == 200:
        print(f"[OK] verified {manifest_key}")
        print(f"     public: {base_url.rstrip('/')}/manifest.json")
    else:
        print(f"[!] verification HEAD returned HTTP {status}")


# ---------------------------------------------------------------------------
# Entry point
# ---------------------------------------------------------------------------

def main() -> None:
    parser = argparse.ArgumentParser(
        description="Package webapps.zip into a web app bundle; optionally upload it."
    )
    parser.add_argument("--version", default=None,
                        help="bundle version; defaults to " + VERSION_RESOURCE)
    parser.add_argument("--in", dest="input", default=DEFAULT_INPUT,
                        help=f"input webapps.zip (default: {DEFAULT_INPUT})")
    parser.add_argument("--out", default=DEFAULT_OUT,
                        help=f"output directory (default: {DEFAULT_OUT})")
    parser.add_argument("--file-name", default=None,
                        help="published zip name (default: webapps-<version>.zip)")
    parser.add_argument("--api", type=int, default=API,
                        help=f"host bundle API the bundle needs (default: {API})")
    parser.add_argument("--base-url", default=None,
                        help="base URL written into the manifest "
                             "(default: <host>/api<api>/)")
    parser.add_argument("--schema", type=int, default=SCHEMA,
                        help=f"manifest schema (default: {SCHEMA})")

    upload = parser.add_argument_group("upload")
    upload.add_argument("--upload", action="store_true",
                        help="upload the package to Cloudflare R2 after packaging")
    upload.add_argument("--bucket", default=DEFAULT_BUCKET,
                        help=f"R2 bucket (default: {DEFAULT_BUCKET})")
    upload.add_argument("--prefix", default=None,
                        help="object key prefix (default: path of --base-url)")
    upload.add_argument("--endpoint", default=None,
                        help="override the R2 endpoint (default: env R2_ENDPOINT)")
    upload.add_argument("--dry-run", action="store_true",
                        help="with --upload, print the transfers without performing them")
    upload.add_argument("--no-prune", action="store_true",
                        help="keep bundles from previous runs (default: prune them)")
    args = parser.parse_args()

    version = args.version or _built_version()
    if not version:
        raise SystemExit(f"[X] --version is required (or set it in {VERSION_RESOURCE}).")
    _validate_version(version)

    base_url = args.base_url or _bundle_base_url(args.api)
    if not base_url.endswith("/"):
        base_url += "/"

    input_path = (ROOT / args.input) if not pathlib.Path(args.input).is_absolute() \
        else pathlib.Path(args.input)
    out_dir = (ROOT / args.out) if not pathlib.Path(args.out).is_absolute() \
        else pathlib.Path(args.out)
    input_path = input_path.resolve()
    out_dir = out_dir.resolve()

    _check_zip(input_path)

    file_name = args.file_name or f"webapps-{version}.zip"
    if pathlib.Path(file_name).name != file_name or not file_name.lower().endswith(".zip"):
        raise SystemExit(f"[X] invalid --file-name {file_name!r}: use a bare *.zip name.")

    out_dir.mkdir(parents=True, exist_ok=True)
    package = out_dir / file_name
    shutil.copyfile(input_path, package)

    size = package.stat().st_size
    sha256 = _sha256(package)

    manifest = {
        "schema": args.schema,
        "api": args.api,
        "base_url": base_url,
        "bundle": {
            "version": version,
            "file": file_name,
            "size": size,
            "sha256": sha256,
        },
    }
    manifest_path = out_dir / "manifest.json"
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")

    print(f"[OK] {_display(package)}")
    print(f"     size   {size:,d} B")
    print(f"     sha256 {sha256}")
    print(f"[OK] {_display(manifest_path)}")

    if not args.upload:
        print(f"[*] local only; re-run with --upload to publish to {base_url}")
        return

    access_key = os.environ.get("R2_ACCESS_KEY_ID", "")
    secret_key = os.environ.get("R2_SECRET_ACCESS_KEY", "")
    endpoint = args.endpoint or os.environ.get("R2_ENDPOINT") or os.environ.get("R2_EENPOINT", "")
    endpoint = endpoint.replace("https://", "").replace("http://", "").rstrip("/")
    if not access_key or not secret_key or not endpoint:
        raise SystemExit(
            "[X] missing credentials; set R2_ACCESS_KEY_ID, R2_SECRET_ACCESS_KEY, R2_ENDPOINT"
        )

    prefix = args.prefix or urllib.parse.urlparse(base_url).path.lstrip("/")
    if not prefix.endswith("/"):
        prefix += "/"

    print()
    _upload(endpoint, args.bucket, prefix, out_dir, file_name,
            access_key, secret_key, args.dry_run, not args.no_prune, base_url)


if __name__ == "__main__":
    sys.exit(main())
