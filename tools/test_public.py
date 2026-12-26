"""Offline suite. Run after the Mk6 build in a clean public checkout."""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SUITES = (
    "config_metadata.py",
    "test_lighting.py",
    "test_glyph_axes.py",
    "test_glyph_bundle_native.py",
    "fixtures/ultimate_abi3/target_checks.py",
)
if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Run tests with assertions enabled")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pair", type=Path, help="check the matching Update and Fresh UF2s against populated storage")
    args = parser.parse_args()
    for suite in SUITES:
        print(suite, flush=True)
        subprocess.run([sys.executable, ROOT / "tools" / suite], cwd=ROOT, check=True)

    with tempfile.TemporaryDirectory() as tmp:
        generator = ROOT / "tools/fixtures/glyph_package_v1/transaction/factory.py"
        subprocess.run([sys.executable, generator, "--out", tmp], cwd=ROOT, check=True)
        if (Path(tmp) / "FactoryFiles.inc").read_bytes() != (ROOT / "include/core/FactoryFiles.inc").read_bytes():
            raise SystemExit("Factory regeneration differs")
        print("Factory regeneration matched")
        if args.pair:
            from test_pair import run, check_saved_library
            run(args.pair, ROOT / ".pio/build/glyph_mk6")
            check_saved_library(args.pair, Path(tmp))
