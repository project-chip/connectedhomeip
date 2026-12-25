"""Prepare the EasyLink ADM sources for Matter 1.6.1 without editing the SDK."""

import subprocess
import sys
import tempfile
from pathlib import Path


def main() -> None:
    """Apply the Matter API changes to temporary copies and publish the results."""
    patch, output, *sources = map(Path, sys.argv[1:])
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as staging:
        staged = Path(staging)
        for source in sources:
            (staged / source.name).write_text(source.read_text())
        subprocess.run(
            ["patch", "--batch", "--forward", "--fuzz=0", "-p1", "-i", str(patch.resolve())],
            cwd=staged,
            check=True,
        )
        for source in sources:
            (staged / source.name).replace(output / source.name)


if __name__ == "__main__":
    main()
