#!/usr/bin/env python3
"""Upload packaged tree-sitter plugins to Cloudflare R2 (S3-compatible).

Uses only the Python standard library (AWS Signature V4). Credentials come from
the environment:

    R2_ACCESS_KEY_ID
    R2_SECRET_ACCESS_KEY
    R2_ENDPOINT   (also accepts the historical misspelling R2_EENPOINT)

Usage (from the repository root):
    python scripts/upload_syntax_plugins.py
    python scripts/upload_syntax_plugins.py --dry-run
    # Delete every object under a prefix except a keep-prefix (e.g. the old flat
    # tree-sitter/*.zip while keeping tree-sitter/v15/*):
    python scripts/upload_syntax_plugins.py --delete-prefix tree-sitter/ --keep-prefix tree-sitter/v15/

Packages live in a grammar-ABI-keyed channel (default prefix tree-sitter/v15/).
"""

from __future__ import annotations

import argparse
import hashlib
import hmac
import json
import os
import pathlib
import socket
import sys
import urllib.error
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET
from datetime import datetime, timezone

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))

import syntax_plugins as reg  # noqa: E402

REGION = "auto"
SERVICE = "s3"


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


def request(method: str, endpoint: str, bucket: str, key: str, payload: bytes,
            access_key: str, secret_key: str, timeout: int = 120,
            query: dict | None = None, content_type: str | None = None,
            cache_control: str | None = None) -> tuple[int, str]:
    host = endpoint
    path = f"/{bucket}/{key}" if key else f"/{bucket}"
    amz_date, payload_hash, authorization, headers, canonical_query = _sign(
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
    # Packages are immutable (a content change bumps the version suffix); the
    # manifest must stay fresh so new plugin versions are picked up.
    if name.endswith(".json"):
        return "no-cache"
    return "public, max-age=31536000, immutable"


def list_objects(endpoint: str, bucket: str, prefix: str, access_key: str,
                 secret_key: str) -> list[str]:
    keys: list[str] = []
    token = None
    while True:
        query = {"list-type": "2", "prefix": prefix}
        if token:
            query["continuation-token"] = token
        status, body = request("GET", endpoint, bucket, "", b"", access_key, secret_key,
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


def delete_prefix(endpoint: str, bucket: str, prefix: str, keep_prefix: str,
                  access_key: str, secret_key: str) -> None:
    keys = [k for k in list_objects(endpoint, bucket, prefix, access_key, secret_key)
            if not (keep_prefix and k.startswith(keep_prefix))]
    if not keys:
        print("nothing to delete")
        return
    for key in sorted(keys):
        status, body = request("DELETE", endpoint, bucket, key, b"", access_key, secret_key)
        if status not in (200, 204):
            raise SystemExit(f"[X] delete failed for {key}: HTTP {status}\n{body[:200]}")
        print(f"  deleted {key}")


def prune_referenced(endpoint: str, bucket: str, prefix: str, manifest_path: pathlib.Path,
                     access_key: str, secret_key: str, dry_run: bool) -> None:
    """Delete objects under `prefix` that the just-uploaded manifest no longer references."""
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    keep = {prefix + "manifest.json"}
    for entry in manifest.get("plugins", {}).values():
        keep.add(prefix + entry["file"])

    existing = list_objects(endpoint, bucket, prefix, access_key, secret_key)
    stale = [key for key in existing if key not in keep and not key.endswith("/")]
    if not stale:
        print("no stale packages to prune")
        return
    for key in sorted(stale):
        if dry_run:
            print(f"  [dry-run] PRUNE {key}")
            continue
        status, body = request("DELETE", endpoint, bucket, key, b"", access_key, secret_key)
        if status in (200, 204):
            print(f"  pruned {key}")
        else:
            print(f"  [!] prune failed for {key}: HTTP {status}")


def upload_dir(endpoint: str, bucket: str, prefix: str, src: pathlib.Path,
               access_key: str, secret_key: str, dry_run: bool) -> None:
    files = sorted(p for p in src.iterdir() if p.is_file())
    if not [p for p in files if p.name == "manifest.json"]:
        raise SystemExit(f"[X] {src} has no manifest.json; run build_syntax_plugins.py first")

    for path in files:
        key = prefix + path.name
        payload = path.read_bytes()
        if dry_run:
            print(f"  [dry-run] PUT {key} ({len(payload):,d} B)")
            continue
        try:
            status, body = request(
                "PUT", endpoint, bucket, key, payload, access_key, secret_key,
                content_type=_content_type(path.name),
                cache_control=_cache_control(path.name),
            )
        except (urllib.error.URLError, socket.timeout) as exc:
            raise SystemExit(f"[X] upload failed for {key}: {exc}")
        if status not in (200, 201):
            raise SystemExit(f"[X] upload failed for {key}: HTTP {status}\n{body[:400]}")
        print(f"  uploaded {key}  ({len(payload):,d} B)")

    manifest_key = prefix + "manifest.json"
    status, _ = request("HEAD", endpoint, bucket, manifest_key, b"", access_key, secret_key)
    print()
    if status == 200:
        print(f"[OK] verified {manifest_key}")
        print(f"     public: {reg.BASE_URL}manifest.json")
    else:
        print(f"[!] verification HEAD returned HTTP {status}")


def main() -> None:
    parser = argparse.ArgumentParser(description="Upload tree-sitter plugins to R2.")
    parser.add_argument("--dir", default="release/syntax-plugins")
    parser.add_argument("--bucket", default="prettytext-plugin")
    parser.add_argument("--prefix", default=f"tree-sitter/v{reg.ABI}/",
                        help="object key prefix (default: grammar ABI channel)")
    parser.add_argument("--endpoint", default=None,
                        help="override the R2 endpoint (default: env R2_ENDPOINT)")
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--no-prune", action="store_true",
                        help="keep packages from previous runs (default: prune them)")
    parser.add_argument("--delete-prefix", default=None,
                        help="delete every object under this prefix, then exit")
    parser.add_argument("--keep-prefix", default=None,
                        help="with --delete-prefix, keep objects under this prefix")
    args = parser.parse_args()

    access_key = os.environ.get("R2_ACCESS_KEY_ID", "")
    secret_key = os.environ.get("R2_SECRET_ACCESS_KEY", "")
    endpoint = args.endpoint or os.environ.get("R2_ENDPOINT") or os.environ.get("R2_EENPOINT", "")
    endpoint = endpoint.replace("https://", "").replace("http://", "").rstrip("/")

    if not access_key or not secret_key or not endpoint:
        raise SystemExit(
            "[X] missing credentials; set R2_ACCESS_KEY_ID, R2_SECRET_ACCESS_KEY, R2_ENDPOINT"
        )

    if args.delete_prefix:
        print(f"endpoint : {endpoint}")
        print(f"bucket   : {args.bucket}")
        print(f"deleting : {args.delete_prefix}  (keep {args.keep_prefix or '-'})")
        if args.dry_run:
            keys = [k for k in list_objects(endpoint, args.bucket, args.delete_prefix,
                                            access_key, secret_key)
                    if not (args.keep_prefix and k.startswith(args.keep_prefix))]
            for key in sorted(keys):
                print(f"  [dry-run] DELETE {key}")
            return
        delete_prefix(endpoint, args.bucket, args.delete_prefix, args.keep_prefix or "",
                      access_key, secret_key)
        return

    prefix = args.prefix if args.prefix.endswith("/") else args.prefix + "/"
    src = (ROOT / args.dir).resolve()
    if not src.is_dir():
        raise SystemExit(f"[X] input directory not found: {src}")

    print(f"endpoint : {endpoint}")
    print(f"bucket   : {args.bucket}")
    print(f"prefix   : {prefix}")
    print(f"source   : {src}")
    print()
    upload_dir(endpoint, args.bucket, prefix, src, access_key, secret_key, args.dry_run)

    if not args.no_prune:
        print()
        print("pruning packages not referenced by the new manifest ...")
        prune_referenced(endpoint, args.bucket, prefix, src / "manifest.json",
                         access_key, secret_key, args.dry_run)


if __name__ == "__main__":
    main()
