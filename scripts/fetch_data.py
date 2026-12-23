#!/usr/bin/env python3
"""Fetch and verify the pinned raw language data snapshot.

The raw LanguageTool data lives in the companion repository
``liblanguage/liblanguage-data``; the library repository does not commit it.
By default this downloads the release tag ``data-2026.12.2-lt68`` from GitHub,
extracts only its ``data/`` tree into ``data/`` next to this repository's
scripts directory, and verifies every language manifest (size + SHA-256).

For offline development or CI, pass a local checkout of the data repository:

  python3 scripts/fetch_data.py --repo ../liblanguage-data

or a local/remote archive with ``--archive``.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import sys
import tarfile
import tempfile
import urllib.request
import zipfile
from pathlib import Path, PurePosixPath

DEFAULT_REPO = "liblanguage/liblanguage-data"
DEFAULT_VERSION = "data-2026.12.2-lt68"


class FetchError(RuntimeError):
    pass


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def verify_manifests(root: Path) -> tuple[list[str], int]:
    languages = sorted(
        p.name for p in root.iterdir() if p.is_dir() and (p / "manifest.json").is_file()
    )
    if not languages:
        raise FetchError(f"no language manifests found under {root}")
    total_errors = 0
    total_files = 0
    for lang in languages:
        lang_dir = root / lang
        manifest_path = lang_dir / "manifest.json"
        try:
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        except Exception as exc:
            raise FetchError(f"cannot parse {manifest_path}: {exc}") from exc
        files = manifest.get("files", {})
        errors = 0
        for rel, meta in sorted(files.items()):
            p = lang_dir / rel
            if not p.is_file():
                print(f"MISSING data/{lang}/{rel}", file=sys.stderr)
                errors += 1
                continue
            if p.stat().st_size != meta.get("size"):
                print(f"SIZE MISMATCH data/{lang}/{rel}", file=sys.stderr)
                errors += 1
                continue
            if sha256_file(p) != meta.get("sha256"):
                print(f"SHA256 MISMATCH data/{lang}/{rel}", file=sys.stderr)
                errors += 1
                continue
        total_files += len(files)
        total_errors += errors
        status = "verified" if errors == 0 else f"{errors} error(s)"
        print(f"data/{lang}: {len(files)} files {status}")
    if total_errors:
        raise FetchError(f"data verification failed with {total_errors} error(s)")
    return languages, total_files


def _archive_rel_parts(name: str) -> tuple[str, ...] | None:
    parts = PurePosixPath(name.replace("\\", "/")).parts
    try:
        idx = parts.index("data")
    except ValueError:
        return None
    rel = parts[idx:]
    if not rel or any(part in ("", ".", "..") for part in rel):
        return None
    return rel


def extract_archive(archive: Path, tmp_dest: Path) -> None:
    if tarfile.is_tarfile(archive):
        with tarfile.open(archive, "r:*") as tf:
            for member in tf.getmembers():
                if not member.isfile():
                    continue
                rel = _archive_rel_parts(member.name)
                if rel is None:
                    continue
                target = tmp_dest.joinpath(*rel)
                if not str(target.resolve()).startswith(str(tmp_dest.resolve()) + os.sep):
                    continue
                target.parent.mkdir(parents=True, exist_ok=True)
                src = tf.extractfile(member)
                if src is None:
                    continue
                with src, target.open("wb") as dst:
                    shutil.copyfileobj(src, dst)
        return
    if zipfile.is_zipfile(archive):
        with zipfile.ZipFile(archive) as zf:
            for info in zf.infolist():
                if info.is_dir():
                    continue
                rel = _archive_rel_parts(info.filename)
                if rel is None:
                    continue
                target = tmp_dest.joinpath(*rel)
                if not str(target.resolve()).startswith(str(tmp_dest.resolve()) + os.sep):
                    continue
                target.parent.mkdir(parents=True, exist_ok=True)
                with zf.open(info) as src, target.open("wb") as dst:
                    shutil.copyfileobj(src, dst)
        return
    raise FetchError(f"unsupported archive format: {archive}")


def download_archive(url: str, dst: Path) -> None:
    req = urllib.request.Request(url, headers={"User-Agent": "liblanguage-fetch-data"})
    try:
        with urllib.request.urlopen(req, timeout=120) as resp, dst.open("wb") as out:
            shutil.copyfileobj(resp, out)
    except Exception as exc:
        raise FetchError(f"failed to download {url}: {exc}") from exc


def github_archive_url(repo: str, version: str) -> str:
    repo = repo.rstrip("/")
    if repo.startswith(("http://", "https://")):
        base = repo[:-4] if repo.endswith(".git") else repo
    else:
        base = f"https://github.com/{repo}"
    if base.endswith((".tar.gz", ".tgz", ".zip")):
        return base
    return f"{base}/archive/refs/tags/{version}.tar.gz"


def fetch_data(repo: str, version: str, dest: Path, force: bool, archive: str | None) -> None:
    if dest.exists() and not force:
        raise FetchError(f"destination already exists: {dest} (use --force to replace it)")
    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp_dest = Path(tempfile.mkdtemp(prefix=".fetch-data-", dir=str(dest.parent)))
    tmp_archive: Path | None = None
    source_desc = ""
    replaced = False
    try:
        if archive:
            archive_arg = archive
            local_archive = Path(archive_arg)
            if archive_arg.startswith(("http://", "https://")):
                fd, tmp_name = tempfile.mkstemp(prefix="liblanguage-data-", suffix=".tar.gz")
                os.close(fd)
                tmp_archive = Path(tmp_name)
                download_archive(archive_arg, tmp_archive)
                archive_path = tmp_archive
            elif local_archive.is_file():
                archive_path = local_archive
            else:
                raise FetchError(f"archive not found: {archive_arg}")
            source_desc = archive_arg
            extract_archive(archive_path, tmp_dest)
        else:
            repo_path = Path(repo).expanduser()
            if repo_path.is_dir():
                src = repo_path
                if (src / "data").is_dir():
                    src = src / "data"
                elif not any(p.is_dir() and (p / "manifest.json").is_file() for p in src.iterdir()):
                    raise FetchError(f"no data/ directory or language manifests in {repo_path}")
                source_desc = str(repo_path)
                shutil.copytree(src, tmp_dest, dirs_exist_ok=True)
            elif repo_path.is_file():
                source_desc = str(repo_path)
                extract_archive(repo_path, tmp_dest)
            else:
                url = github_archive_url(repo, version)
                fd, tmp_name = tempfile.mkstemp(prefix="liblanguage-data-", suffix=".tar.gz")
                os.close(fd)
                tmp_archive = Path(tmp_name)
                download_archive(url, tmp_archive)
                source_desc = url
                extract_archive(tmp_archive, tmp_dest)
        if not (tmp_dest / "data").is_dir():
            # A checkout/archive whose top-level directory was itself data/
            candidates = [p for p in tmp_dest.iterdir() if p.is_dir() and (p / "manifest.json").is_file()]
            if candidates:
                # Move contents up one level? The data tree root itself was copied.
                data_root = tmp_dest
            else:
                raise FetchError("archive/checkout did not contain a data/ directory")
        else:
            data_root = tmp_dest / "data"
        languages, total_files = verify_manifests(data_root)
        if dest.exists():
            shutil.rmtree(dest)
        data_root.replace(dest)
        replaced = True
        print(
            f"data snapshot ready: {len(languages)} languages, {total_files} files "
            f"({', '.join(languages)}) from {source_desc} -> {dest}"
        )
    finally:
        if tmp_dest.exists():
            shutil.rmtree(tmp_dest, ignore_errors=True)
        if tmp_archive and tmp_archive.exists():
            tmp_archive.unlink()


def main() -> int:
    default_dest = Path(__file__).resolve().parent.parent / "data"
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo", default=DEFAULT_REPO,
                        help="data repo owner/name, GitHub URL, local checkout path or archive path")
    parser.add_argument("--version", default=DEFAULT_VERSION,
                        help=f"data tag to download (default: {DEFAULT_VERSION})")
    parser.add_argument("--dest", default=str(default_dest),
                        help="destination directory (default: data/ in the library checkout)")
    parser.add_argument("--archive", default=None,
                        help="local or remote archive (.tar.gz/.tgz/.zip) to use instead of --repo")
    parser.add_argument("--force", action="store_true",
                        help="replace an existing destination directory")
    args = parser.parse_args()
    try:
        fetch_data(args.repo, args.version, Path(args.dest).resolve(), args.force, args.archive)
    except FetchError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
