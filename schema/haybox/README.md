# Vendored HayBox schema

The Mk6 build uses the tracked schemas and matching Nanopb options in this
directory. The original Config files came from HayBox-proto at commit
`db4e2f68b5c4ddd407e7c11050a920c4b4ec54c8`. Edit the tracked sources here.
Changes to the PlatformIO dependency cache are local to that installation.

| Source | Scope |
| --- | --- |
| [config.proto](config.proto) and [config.options](config.options) | Config, UltimateProfile, device commands and ProfileStore reads |
| [package.proto](package.proto) and [package.options](package.options) | PackageBody and its mode row, RGB and label fields |

The schemas retain message definitions for earlier operations. The
[Configurator dispatcher](../../HAL/pico/src/comms/ConfiguratorBackend.cpp)
defines the supported command set. Beta 1 writes use [command 11](../../docs/WHOLE_SET.md#replace)
with one PackageBody per ITEM.

## Checking a schema change

Run `python3 tools/config_metadata.py` from the repository root to compare
the generated Config validator with [ConfigWireMetadata.inc](../../src/core/ConfigWireMetadata.inc).
Use `--emit` to print the generated include for review. The hashes in its
historical header identify the original snapshot. The generator checks
the Config message graph and its options, so changes to the separate
package schema also need the [Mk6 build and host tests](../../CONTRIBUTING.md#build-and-test).

Check [RAM and encoded limits](../../DEVELOPERS.md#byte-limits) separately.
Nanopb array bounds affect static storage even when the fields are empty.
