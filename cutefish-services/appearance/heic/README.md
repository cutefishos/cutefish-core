# Native HEIC wallpaper import

A C++17, offline adapter for local HEIC image collections. The only installed
executable is `cutefish-wallpaper-import-heic`; there is no Python runtime,
FFmpeg, video player, network fetch, or built-in wallpaper. The integration
may run this separate worker from Appearance; the C++ API in `import.h` is
also usable directly. The worker accepts an absolute or relative input path:

```sh
cutefish-wallpaper-import-heic /path/to/landscape.heic
cutefish-wallpaper-import-heic --data-home /absolute/test/data /path/to/landscape.heic
```

Success prints one absolute managed `cover.jpg` path, with no diagnostic on
stdout. Failure exits nonzero with a diagnostic on stderr. The source file is
never changed. The default data home matches Cutefish's passwd home followed
by `.local/share`. Ordinary JPEG/PNG wallpaper selection does not need this
binary. A generic static HEIC with no Apple metadata uses its true primary
image. Unrecognized private macOS metadata is not treated as a schedule.

## Build

The distribution should install development packages for **libheif >=1.15**,
**libplist >=2.2**, libjpeg-turbo (ICC profile support), Expat, OpenSSL libcrypto
and pkg-config. Install an HEVC libheif decoding plugin at runtime, e.g.
libheif-plugin-libde265 on systems which package codecs separately. An HEVC
encoding plugin such as libheif-plugin-x265 is needed **only** to run the
fixture tests. The main project may include this directory using
`add_subdirectory(appearance/heic)`.

```sh
cmake -S . -B build -DCMAKE_INSTALL_PREFIX=/usr -DCUTEFISH_HEIC_IMPORT_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
DESTDIR="$PWD/staging" cmake --install build
```

## Format, privacy and bounds

* Inspect the HEVC HEIF container brands, enumerate **top-level** libheif item
  IDs in logical order, resolve the actual primary ID, and skip auxiliary images
  and thumbnails. Namespace-aware Expat reads both RDF attribute and element
  forms of `{http://ns.apple.com/namespace/1.0/}h24`, `solar` and `apr` on
  any top-level image. Strict Base64 and libplist decode binary or XML plists.
  Indices, numeric ranges and appearance mappings are checked before publishing.
* Extract stills sequentially, applying libheif geometric transformations and
  embedding the source ICC profile if present. Eight-bit RGB/JPEG output is
  intentional. This does not promise bit-identical archival output, EDR/HDR
  replay, exact macOS transition heuristics or support for private shader formats.
  An HEVC-coded HEIC brand is required; MOV, AVIF and remote URLs are not sources.
* A content digest (OpenSSL EVP SHA-256) identifies a private immutable bundle
  under `backgrounds/cutefish/user/medusa-heic/<64hex>/`. Its associated
  `.medusa-heic-v1` marker, `asset.tsv`, `cover.jpg` and numbered
  `still-NNNN.jpg` files can be checked by the service. The source name is
  optional display text only, with control characters stripped. The publish
  lock is `.publish.lock` in the managed root; temporary directories and output
  are private. Publication uses a completed sibling directory rename; a damaged
  **recognized** bundle can be repaired, but unrelated files are not removed.
* A regular, nonsymlink source up to 512 MiB is read into one immutable
  snapshot. Metadata budgets: 2 MiB/XMP packet, 8 MiB total, 1,024 anchors per
  type. Media budgets: 256 top-level images, 50 MP per frame, 900 MP per
  collection; geometric output is checked again after decode. Limits from
  libheif remain enabled. The worker, not the caller, additionally caps address
  space and CPU time. JPEGs are generated once; switching the wallpaper
  does not rerun the HEVC decoder.
* The legacy prototype storage directory, marker and descriptor magic are
  intentionally retained so existing managed imports continue to work.
* `asset.tsv` is UTF-8 text. Header `MEDUSA_HEIC<TAB>1`, then TAB-separated
  rows: `v index still-NNNN.jpg`, `d primaryIndex`, `t fraction index`,
  `s solarElevation solarAzimuth index`, `a light|dark index`, and optional
  `n displayName`. Paths are generated, never loaded from the metadata.

## Real-media checks

The noninstalled `cutefish-heic-fixture MODE OUTPUT.heic` writes independently
generated, three-image HEVC HEICs using libheif, with primary at index 1. Modes:
`h24`, `solar`, `apr`, `mixed`, `xml`, `static`, `rotated`, `bad-xmp`,
`bad-conflict`, `bad-index`. Test pixels are red, green, blue at indices 0, 1, 2. Independently
decode the exported JPEGs to verify the actual indices, primary and rotation;
test damaged inputs, clip/file rejection, XMP conflicts or bad indices, cache
repair, ownership boundaries and concurrent publication. These are **synthetic
HEIC containers with real Apple-format metadata**, not testing on proprietary
Apple artwork. The test-only `gallery` mode instead takes four local binary P6
8-bit PPM images after OUTPUT.heic and writes a time schedule at 00/06/12/18h.
It is optional and never used by the shipped importer.

Metadata reference: [HEIC fields and data model](https://github.com/qligier/HeicOfAWallpaper/wiki/The-format).
[libheif](https://github.com/strukturag/libheif) supplies item and geometric
semantics; [libplist](https://github.com/libimobiledevice/libplist) supplies
native binary/XML plist decoding.
