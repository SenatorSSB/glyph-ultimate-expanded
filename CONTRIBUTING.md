# Build and contribute

Read [For developers](DEVELOPERS.md) for code locations, implementation limits and tests. The [glossary](GLOSSARY.md) explains player terminology.

Use a clean Git clone of the exact public commit. A source archive without
Git identity must first be committed in a new local repository, which changes
the embedded build ID. The About screen and device information use the short
Git ID. Diagnostics embed the full public commit. VERSION and the changelog
identify the product. Keep wire, storage and profile identifiers independent.

## Build and test

The [offline round trip and compiler tests](tools/fixtures/ultimate_abi3/README.md#reproduce-the-sparse-fixture)
run without PlatformIO. For the complete suite use the [CI build sequence](.github/workflows/test.yml)
below.

Use Python 3.14, Git, C11 and C++17 compilers and a virtual environment outside
the checkout. PlatformIO needs network access to resolve dependencies in
[platformio.ini](platformio.ini) and [env.ini](config/glyph/env.ini).
Some version ranges can resolve differently over time.

```sh
python3 -m pip install platformio==6.1.19 grpcio-tools jsonschema
pio run -e glyph_mk6
python3 tools/test_public.py
```

Run from the repository root with Python assertions enabled. The
[build hook](builder_scripts/native_target_metrics.py) checks for a clean
commit, including untracked files. Run the tests after building so the
host probes can find Nanopb and PacketIO in `.pio/libdeps/glyph_mk6`.
The [factory harness](tools/fixtures/glyph_package_v1/transaction/build.py)
also needs the exact Arduino-Pico 3.6.3 framework from the PlatformIO core
directory. Keep `PLATFORMIO_CORE_DIR` consistent between the build and tests.

The build produces `.pio/build/glyph_mk6/firmware.uf2`, the program image.
The [Fresh Install image](#reproduce-the-two-mk6-images) requires a separate
packaging step. The suite checks the compiler, evaluator, embedded factory
files and whole-set recovery on the host. Record hardware results separately.
None of these commands installs firmware.

## Proposing a change

Branch from main. Include a small focused test, explain compatibility impact
and identify any untested hardware assumptions. Never attach real profiles,
private logs, machine paths or device IDs. Keep contribution and licensing
notices intact. Maintainers review changes in isolation and reproduce tests
before accepting an equivalent change into development. Product releases
carry reviewed changes forward with attribution. External pull requests
receive no release credentials. AI assistance is welcome with human review.

## Reproduce the two Mk6 images

Install Zig 0.15.2 for your host. After the ordinary build, run these
commands in the same checkout. The output path (`../pair` below) must be new.
The scripts operate only on local files.

```sh
python3 tools/config_metadata.py
python3 tools/firmware_pair.py ../pair
python3 tools/test_public.py --pair ../pair
```

The pair includes a SHA256SUMS file. The combined test checks both UF2s
against the BIN, simulates ROM programming and boots the resulting storage
with the host harness. Update must keep all bytes of the populated volume
through startup, including a 30-profile set. Fresh must install the starters.
Before distributing an update, repeat the upgrade with libraries saved on
the previous public firmware and verify readback with the matching Senscope.
Keep Update and Fresh separate and include both checksums.

The Update file is the unmodified program. For Fresh Install the wrapper
first completes the last program sector with up to 15 erased-value (0xff)
pages. This keeps the [RP2040 boot ROM's erase groups](https://github.com/raspberrypi/pico-bootrom-rp2040/blob/b2/bootrom/virtual_disk.c#L181-L216)
aligned with physical sectors at the address jump. The postprocessor then
adds 2,048 zero-filled pages from 0x1017f000 through 0x101fefff. Use the
wrapper for this step. The program and embedded defaults are identical
in both variants. The reserved sector starting at 0x101ff000 is excluded.
The script checks the map, the BIN and every emitted block and refuses
a changed postprocessor. The upstream input cap is 2,000,000 bytes.

## Factory and dependency sources

[Starter projects and compiler fingerprints](config/factory/manifest.json)
travel with the firmware. No Senscope checkout is needed to compile.
For changes, edit the four projects in Senscope. Run
`npm run --silent profile -- factory-export --out ../generated` at the
paired release, compare all six outputs to config/factory and review every
difference. Preserve the ABI3 source pin. Recreate the filesystem objects
from the complete packages after a Mk6 build with Arduino-Pico 3.6.3.

```sh
python3 tools/fixtures/glyph_package_v1/transaction/factory.py --out ../objects
cmp ../objects/FactoryFiles.inc include/core/FactoryFiles.inc
```

Use a new directory each time. The generator runs the production storage
code against simulated flash. Keep the matching source, scripts, hashes
and build environment for every release. To rebuild with modified libraries,
unpack the matching dependency supplement in a new directory. Follow its
REBUILD.sh for SDK and OTA objects. Set PLATFORMIO_CORE_DIR to the
unpacked root, supply PlatformIO's normal compiler and tool packages, and copy
libdeps into .pio/libdeps in a clean clone. Edit the desired dependency there
or in the corresponding framework directory. Rebuild and relink from scratch
with the commands above. Keep the modified source with its binary. Use only a
separately approved manual installation procedure for the exact target.
No device access is needed for compilation, modification or relinking.
