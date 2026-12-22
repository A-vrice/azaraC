"""Import only validated definition artifacts from the generation pipeline."""

import argparse
import gzip
import io
import os
import re
import shutil
import stat
import sys
import tarfile
import zlib
from pathlib import Path

from definition_json import (
    MAX_JSON_BYTES,
    canonical_json,
    decode_definition_json,
    validate_definition_data,
    validate_version,
)

HEADER = re.compile(r"src/definition/(?:_index|qzss_[a-z0-9_]+|ublox_qzss_[a-z0-9_]+)\.h")
VERSION = ".azarashi-version"
INDEX = "src/definition/_index.h"
JSON_DATA = "definitions.json"
MAX_ARTIFACT_MEMBERS = 512
MAX_JSON_ARTIFACT_BYTES = MAX_JSON_BYTES + 1024
MAX_RENDERED_ARTIFACT_BYTES = 8 * 1024 * 1024
MAX_STREAM_OVERHEAD_BYTES = 1024 * 1024
MAX_COMPRESSED_JSON_ARTIFACT_BYTES = MAX_JSON_ARTIFACT_BYTES + MAX_STREAM_OVERHEAD_BYTES
MAX_COMPRESSED_RENDERED_ARTIFACT_BYTES = MAX_RENDERED_ARTIFACT_BYTES + MAX_STREAM_OVERHEAD_BYTES
GZIP_CHUNK_SIZE = 64 * 1024


def read_bounded_gzip_stream(archive_path, max_compressed_bytes, max_stream_bytes):
    """Read and decompress a regular gzip archive within strict byte limits."""
    if max_compressed_bytes < 0 or max_stream_bytes < 0:
        raise ValueError("Definition artifact size limits must be non-negative")
    flags = os.O_RDONLY | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0)
    fd = os.open(archive_path, flags)
    with os.fdopen(fd, "rb") as raw:
        st = os.fstat(raw.fileno())
        if not stat.S_ISREG(st.st_mode):
            raise ValueError(f"Definition artifact is not a regular file: {archive_path}")
        if st.st_size > max_compressed_bytes:
            raise ValueError(
                f"Definition artifact compressed data exceeds {max_compressed_bytes} bytes"
            )
        compressed = raw.read(max_compressed_bytes + 1)
    if len(compressed) > max_compressed_bytes:
        raise ValueError(
            f"Definition artifact compressed data exceeds {max_compressed_bytes} bytes"
        )

    decompressed = bytearray()
    with gzip.GzipFile(fileobj=io.BytesIO(compressed), mode="rb") as gz:
        while True:
            remaining = max_stream_bytes - len(decompressed)
            chunk = gz.read(min(GZIP_CHUNK_SIZE, remaining + 1))
            if not chunk:
                break
            decompressed.extend(chunk)
            if len(decompressed) > max_stream_bytes:
                raise ValueError(
                    f"Definition artifact stream exceeds {max_stream_bytes} bytes"
                )
    return bytes(decompressed)


# tar の走査でも gzip 展開は進むため、メンバーごとのヘッダを読んだ時点で
# 非圧縮サイズの合計を制限する。ファイル内容の上限だけでは gzip bomb の CPU 消費を止められない。
def collect_members(archive, allowed, max_total_bytes):
    members = {}
    total_bytes = 0
    for member_count, member in enumerate(archive, 1):
        if member_count > MAX_ARTIFACT_MEMBERS:
            raise ValueError(f"Definition artifact has too many members (limit {MAX_ARTIFACT_MEMBERS})")
        name = member.name
        if member.size < 0 or not member.isfile() or name in members or not allowed(name):
            raise ValueError(f"Unexpected definition artifact member: {name!r}")
        total_bytes += member.size
        if total_bytes > max_total_bytes:
            raise ValueError(
                f"Definition artifact uncompressed data exceeds {max_total_bytes} bytes"
            )
        members[name] = member
    return members


def check_version(archive, members, expected_version):
    validate_version(expected_version, "expected_version")
    version = (expected_version + "\n").encode()
    with archive.extractfile(members[VERSION]) as source:
        if source.read(len(version) + 1) != version:
            raise ValueError("Definition artifact version does not match the update")


def import_definitions(archive_path, root, expected_version):
    """Import the rendered-header artifact in the write-enabled pr job."""
    stream = read_bounded_gzip_stream(
        archive_path,
        MAX_COMPRESSED_RENDERED_ARTIFACT_BYTES,
        MAX_RENDERED_ARTIFACT_BYTES + MAX_STREAM_OVERHEAD_BYTES,
    )
    with tarfile.open(fileobj=io.BytesIO(stream), mode="r:") as archive:
        members = collect_members(
            archive,
            lambda name: name == VERSION or HEADER.fullmatch(name),
            MAX_RENDERED_ARTIFACT_BYTES,
        )
        if VERSION not in members or INDEX not in members or len(members) < 3:
            raise ValueError("Incomplete definition artifact")

        check_version(archive, members, expected_version)

        for name, member in members.items():
            destination = root / name
            destination.parent.mkdir(parents=True, exist_ok=True)
            with archive.extractfile(member) as source, destination.open("wb") as output:
                shutil.copyfileobj(source, output)

        for pattern in ("qzss_*.h", "ublox_qzss_*.h"):
            for old in (root / "src/definition").glob(pattern):
                if old.relative_to(root).as_posix() not in members:
                    old.unlink()


def import_definition_json(archive_path, output_path, expected_version):
    """Validate the data-only JSON artifact and write its canonical JSON."""
    stream = read_bounded_gzip_stream(
        archive_path,
        MAX_COMPRESSED_JSON_ARTIFACT_BYTES,
        MAX_JSON_ARTIFACT_BYTES + MAX_STREAM_OVERHEAD_BYTES,
    )
    with tarfile.open(fileobj=io.BytesIO(stream), mode="r:") as archive:
        members = collect_members(
            archive,
            lambda name: name in {VERSION, JSON_DATA},
            MAX_JSON_ARTIFACT_BYTES,
        )
        if VERSION not in members or JSON_DATA not in members or len(members) != 2:
            raise ValueError("Incomplete definition data artifact")

        check_version(archive, members, expected_version)

        member = members[JSON_DATA]
        if member.size > MAX_JSON_BYTES:
            raise ValueError(
                f"Definition JSON is too large: {member.size} bytes (limit {MAX_JSON_BYTES})"
            )
        with archive.extractfile(member) as source:
            raw = source.read(MAX_JSON_BYTES + 1)

    data = decode_definition_json(raw)
    validate_definition_data(data)
    if data["azarashi_version"] != expected_version:
        raise ValueError("Definition JSON version does not match the update")

    output_path.parent.mkdir(parents=True, exist_ok=True)
    with output_path.open("w", encoding="utf-8", newline="\n") as output:
        output.write(canonical_json(data))
    return len(data["tables"])


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("archive", type=Path)
    parser.add_argument(
        "--json-out",
        type=Path,
        help="validate ARCHIVE as data-only JSON and write canonical JSON here",
    )
    parser.add_argument(
        "--expected-version",
        default=os.environ.get("EXPECTED_VERSION"),
        help="azarashi version the artifact must carry (default: EXPECTED_VERSION)",
    )
    args = parser.parse_args(argv)
    if not args.expected_version:
        parser.error("EXPECTED_VERSION or --expected-version is required")

    try:
        if args.json_out:
            tables = import_definition_json(args.archive, args.json_out, args.expected_version)
            print(f"Validated definition JSON: {tables} tables")
        else:
            import_definitions(args.archive, Path.cwd(), args.expected_version)
    except (OSError, EOFError, zlib.error, tarfile.TarError, ValueError) as exc:
        print(f"import_definitions: error: {exc}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
