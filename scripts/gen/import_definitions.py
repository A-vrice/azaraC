"""Import only the generated definitions from the read-only generation job."""

import os
import re
import shutil
import sys
import tarfile
from pathlib import Path


HEADER = re.compile(r"src/definition/(?:_index|qzss_[a-z0-9_]+)\.h")
VERSION = ".azarashi-version"
INDEX = "src/definition/_index.h"


def import_definitions(archive_path, root, expected_version):
    with tarfile.open(archive_path, "r:gz") as archive:
        members = {}
        for member in archive:
            name = member.name
            if (not member.isfile() or name in members
                    or not (name == VERSION or HEADER.fullmatch(name))):
                raise ValueError(f"Unexpected definition artifact member: {name!r}")
            members[name] = member

        if VERSION not in members or INDEX not in members or len(members) < 3:
            raise ValueError("Incomplete definition artifact")

        version = (expected_version + "\n").encode()
        with archive.extractfile(members[VERSION]) as source:
            if source.read(len(version) + 1) != version:
                raise ValueError("Definition artifact version does not match the update")

        for name, member in members.items():
            with archive.extractfile(member) as source, (root / name).open("wb") as destination:
                shutil.copyfileobj(source, destination)

        for old in (root / "src/definition").glob("qzss_*.h"):
            if old.relative_to(root).as_posix() not in members:
                old.unlink()


if __name__ == "__main__":
    import_definitions(Path(sys.argv[1]), Path.cwd(), os.environ["EXPECTED_VERSION"])
