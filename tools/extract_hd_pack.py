#!/usr/bin/env python3
"""Copy the optional HD Texture Pack out of the Disc 2 image.

The app uses the package where it is: it belongs in its Documents folder, next to the two disc
images, under its own name.
"""

import argparse
import hashlib
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from verify_disc import DiscImage

FOLDER = "content/0000000000000000/555308b6/00000002"
PACKAGES = {
    "EE6AD050002B5EEB981B7E5A0F7F7B6F90F85B8855": "d720fdb00c0dde6713e1a00e0af1c55512709ae8171a6c853247a4d6df52245c",
}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("disc2", type=Path, help="the Disc 2 ISO")
    parser.add_argument("destination", type=Path, help="folder to write the package into")
    args = parser.parse_args()
    try:
        args.destination.mkdir(parents=True, exist_ok=True)
        with args.disc2.open("rb") as stream:
            image = DiscImage(stream, args.disc2.stat().st_size)
            for name, expected in PACKAGES.items():
                # find_file reports a missing file, as on Disc 1, which has no packages.
                entry = image.find_file(f"{FOLDER}/{name.lower()}")
                target = args.destination / name
                digest = hashlib.sha256()
                stream.seek(entry.offset)
                left = entry.length
                with target.open("wb") as out:
                    while left:
                        block = stream.read(min(left, 64 << 20))
                        if not block:
                            raise ValueError("the image ended inside a package")
                        digest.update(block)
                        out.write(block)
                        left -= len(block)
                if digest.hexdigest() != expected:
                    target.unlink()
                    raise ValueError(
                        f"{name} differs from the one this port was tested with: "
                        f"{digest.hexdigest()}"
                    )
                print(f"Wrote {target} ({entry.length} bytes)")
    except (OSError, ValueError) as exc:
        parser.exit(1, f"FAIL: {exc}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
