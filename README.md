# Geometric Hash Table

A C++20 utility for loading triangles from ASCII STL files into a compact, direct-mapped lookup table. It combines coordinate quantization with an order-independent triangle hash to support fast membership checks.

The hash is **not collision-free**. Each triangle maps to one slot, and a slot already occupied by a different triangle is not probed or expanded; the later triangle cannot be retrieved from the table. A larger table can reduce collisions, but cannot eliminate them.

## Project layout

| Project | Role |
|---|---|
| `GeometricHashTable` | Static library containing STL construction, hashing, point/triangle types, and lookup |
| `GeometricHashTable.Console` | Command-line application for querying an STL file |
| `GeometricHashTable.Tests` | GoogleTest suite for parsing, hashing, normalization, reconstruction, collision, and lookup behavior |
| `GeometricHashTable.Benchmarks` | Release-oriented construction, lookup, initialization, hash, and distribution benchmarks |
| `GeometricHashTable.Coverage` | Instrumented executable that runs the shared GoogleTest source under Microsoft Code Coverage |

## How it works

1. **Read ASCII STL:** `HashTable::Construct()` scans for lines beginning with `outer loop` and reads the following three lines as vertex records. Binary STL is not supported.
2. **Parse coordinates:** `GetVertex()` fills a caller-provided `Point3&`. It requires the `vertex` prefix, then uses `std::from_chars` to read three coordinates; conversion errors throw an exception derived from `std::runtime_error`.
3. **Normalize:** `Triangle` is an aggregate, so initialization preserves the supplied vertex order. Calling `GetNormalizedTriangle()` sorts the triangle in place, lexicographically by quantized coordinate cell, and returns a reference to it. `HashTable` normalizes facets as it stores them; callers must normalize query triangles before `Lookup()` because lookup compares the stored and supplied vertices in order.
4. **Hash:** Coordinates are converted to grid integers with `std::llround(coordinate / tolerance)`, then mixed with `mix64()`. By default, triangle vertex hashes are sorted before combining, so the hash is independent of vertex order.
5. **Store:** `_ConstructTriangle()` normalizes each facet and stores it in its computed slot only if that slot is empty. There is no collision chain or probing.
6. **Reconstruct:** Each successful `Construct()` clears and resizes the table before reading the new file, replacing the previously loaded contents. A file-open failure occurs before this reset, so existing contents remain available.
7. **Lookup:** `Lookup()` hashes the query to one slot and compares the stored and supplied vertices in order using `Point3` grid-cell equality; it does not normalize the query.

### Quantization and equality

`Point3` equality is **same quantized cell**, not “absolute difference is less than epsilon.” Each coordinate is rounded with `std::llround(value / 1e-6)`; points are equal only when all three rounded integers match. Hashing uses the same quantization by default, so points considered equal by the normal `HashTable` path produce matching point hashes and triangle bucket indexes. Triangle equality remains vertex-order-sensitive; `GetNormalizedTriangle()` provides canonical order. `HashTable::Lookup()` does not normalize its argument, so normalize caller-created queries first (the console application does this).

This rule is transitive and keeps equality aligned with hashing, but it has a boundary trade-off: two very close values can be unequal if they lie on opposite sides of a rounding boundary. Conversely, values in one cell can differ by nearly `1e-6`. Half-cell ties follow `std::llround` rounding (away from zero). Direct callers of `hashPoint` or `hashTriangle` that pass a custom tolerance should not assume it matches `Point3` equality; the table uses the default `1e-6`, matching `detail::EPSILON`.

Quantization requires finite coordinates whose scaled values fit the range of `long long`. `GetVertex()` parses numeric fields but does not currently enforce that range or reject non-finite values, so callers should validate STL coordinates before loading them.

Primary source files:

- `GeometricHashTable/Triangle.h` - points, quantized equality/order and STL vertex parsing
- `GeometricHashTable/Hash.h` - quantization, mixing and bucket reduction
- `GeometricHashTable/HashTable.h/.cpp` - STL construction and direct bucket lookup
- `GeometricHashTable.Console/main.cpp` - command-line interface

## Requirements

- Windows
- Visual Studio with the Desktop development with C++ workload and C++20 support
- MSVC `v145` build tools (the toolset selected by these project files)
- NuGet for package restore
- Microsoft Code Coverage Console for gated coverage collection

The repository includes GoogleTest as a package under `packages/`.

## Build

From a Developer PowerShell or the repository root:

```powershell
nuget restore packages.config -PackagesDirectory packages
msbuild GeometricHashTable.slnx /m /p:Configuration=Release /p:Platform=x64
```

The repository contains five Visual Studio projects. The workflow builds x64 Release; Debug x64 is used for coverage collection.

## C++ API

```cpp
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

#include "GeometricHashTable/Triangle.h"
#include "GeometricHashTable/HashTable.h"

HashTable table(1'000'000);
table.Construct("GeometricHashTable.Console/wavy_surface_100000.stl");

Triangle triangle{
	Point3{ 0.0, 0.0, 0.0 },
	Point3{ 1.0, 0.0, 0.6661729 },
	Point3{ 1.0, 1.0, 0.6646931 }};
triangle.GetNormalizedTriangle();

bool exists = table.Lookup(triangle);

Point3 parsedVertex;
GetVertex("vertex 1.25 -2.5 3.75", parsedVertex);
// parsedVertex == Point3{ 1.25, -2.5, 3.75 }
```

The standard-library includes above are required because the current public headers use declarations they do not include themselves. Include `Triangle.h` before `HashTable.h`.

`GetVertex()` requires a valid `Point3&` output argument. After confirming the `vertex` prefix, it parses three numeric fields with `std::from_chars`. A conversion error—including a malformed or missing coordinate and an out-of-range value—is reported as `std::runtime_error`. Numeric parsing is prefix-based: an incomplete exponent in the third coordinate (for example, `3e`) can be accepted as `3`, and text after the third parsed number is ignored; the same malformed token in an earlier coordinate can make the following conversion fail. Earlier output components may already have been assigned if a later conversion fails. Supply well-formed ASCII STL vertex lines; this parser is not a complete STL validator.

## Command-line executable

```text
GeometricHashTable.exe <stl-file> <triangle>
```

The triangle argument contains three brace-delimited points. Quote the argument in PowerShell:

```powershell
.\x64\Release\GeometricHashTable.exe `
  .\GeometricHashTable.Console\wavy_surface_100000.stl `
  "{{0.0,0.0,0.0}{1.0,0.0,0.6661729}{1.0,1.0,0.6646931}}"
```

The executable reports STL construction time, whether the triangle exists, and lookup time.

## Unit tests

Run the GoogleTest executable directly:

```powershell
.\x64\Release\GeometricHashTable.Tests.exe
```

The shared GoogleTest source contains 78 tests across five suites. The coverage executable builds this same source, so code-coverage runs execute the same tests, including negative scientific-notation parsing, negative-coordinate construction and lookup, and reconstruction of a one-bucket table after a collision.

| Suite | Tests |
|---|---:|
| `Point3Tests` | 8 |
| `TriangleTests` | 5 |
| `VertexParsingTests` | 11 |
| `HashTests` | 19 |
| `HashTableTests` | 35 |
| **Total** | **78** |

The tests cover, among other cases:

- positive, negative, negative scientific-notation (including `-1.000000e+00`), CRLF, whitespace-formatted, and very small finite coordinates
- negative scientific-notation STL construction and lookup, including exact and same-cell hits plus adjacent-cell misses along each coordinate axis
- parser prefix validation and the current behavior for malformed, missing, out-of-range, incomplete-exponent, trailing, and non-finite coordinate input
- `GetVertex()` conversion errors for malformed, missing, and out-of-range coordinates, plus accepted numeric prefixes and ignored trailing tokens
- point equality and lexicographic ordering by quantization cell
- explicit, in-place triangle normalization across all vertex permutations, including duplicate vertices
- matching point/triangle equality and default-hash results, including same-cell and adjacent-cell boundary cases
- NaN-characterized parsing/comparison behavior and negative-zero quantization
- every triangle vertex permutation
- winding-sensitive and winding-independent hash variants
- custom tolerances and table-size bounds
- empty, degenerate, duplicate, and colliding facets
- the ordered-vertex comparison performed by `Lookup()` and the requirement to normalize query triangles
- same-cell and adjacent-cell hash-table lookups, including coordinates differing by less than `1e-6` but quantizing differently
- initial construction; same-file, different-file, and empty-file reconstruction; replacement of an occupied one-bucket slot; preservation of existing data after a file-open failure; and partial state after a malformed reconstruction
- known and missing triangles in the included 100,000-facet STL fixture

## Benchmarks

```text
GeometricHashTable.Benchmarks.exe [stl-file] [construction-runs] [lookup-iterations]
```

Defaults:

- STL: `GeometricHashTable.Console/wavy_surface_100000.stl`
- Construction runs: `5`
- Lookup iterations: `1,000,000`

Run the benchmark suite with custom values:

```powershell
.\x64\Release\GeometricHashTable.Benchmarks.exe `
  .\GeometricHashTable.Console\wavy_surface_100000.stl 5 1000000
```

Use a short smoke workload locally or in CI:

```powershell
.\x64\Release\GeometricHashTable.Benchmarks.exe `
  .\GeometricHashTable.Console\wavy_surface_100000.stl 1 32
```

Measured groups include:

- fresh-table construction at 250k, 1m, and 4m buckets, plus repeated construction on a reused table
- serial, parallel, and bulk slot initialization
- exact and explicitly normalized reordered queries, negative scientific-notation STL construction with exact/same-cell hits and adjacent-cell misses along x, y, and z, same-quantized-cell hits, adjacent-cell misses, missing, mixed, randomized, and controlled direct-map collision hit/miss workloads
- order-independent and winding-sensitive triangle hashes, plus point, quantization, mixer, and `GetVertex()` microbenchmarks for ordinary and negative scientific-notation coordinates
- hash distribution across 4096 buckets
- quantized-cell point ordering and explicit `GetNormalizedTriangle()` normalization microbenchmarks

Lookup workloads validate expected results with checksums and fail the executable on a mismatch. The negative scientific-notation parser workload verifies the exact parsed coordinates before and after timing; its lookup workload checks exact and same-cell hits plus adjacent-cell misses on each axis. A controlled one-bucket fixture also verifies that the first triangle remains lookupable while a colliding second triangle is rejected. These correctness checks guard negative-coordinate parsing, the equality/hash contract, and the documented direct-map collision behavior. This executable is a benchmark smoke/correctness harness, not a separate unit-test project. Benchmark timings are observations, not asserted performance thresholds; run Release builds on a representative, otherwise-idle machine when comparing results.

## Code coverage

Collect Microsoft Visual Studio Code Coverage from an unoptimized Debug build:

```powershell
.\Run-Coverage.ps1
```

Release coverage runs also disable compiler and whole-program optimization in the dedicated coverage project so the report retains source mappings for the base-code files. This is intentionally not an optimized production Release build.

By default, the report is written to `coverage.xml`. The script also verifies:

- overall coverage of at least 90% lines and 95% blocks
- at least 90% line and block coverage for each instrumented base source file
- instrumented `HashTable` functions: `Construct`, `_Initialize`, `_ConstructTriangle`, and `Lookup`

The thresholds are configurable:

```powershell
.\Run-Coverage.ps1 `
  -MinimumLineCoverage 90 `
  -MinimumBlockCoverage 95 `
  -MinimumSourceLineCoverage 90 `
  -MinimumSourceBlockCoverage 90
```

The coverage executable compiles the shared GoogleTest source and `HashTable.cpp` directly, ensuring the production implementation is included in the collected report. The shared tests cover negative scientific-notation parsing and STL construction, exact and same-cell negative-coordinate lookup, and adjacent-cell misses along x, y, and z, in addition to reconstruction behaviors such as clearing, repeated loads, empty input, preservation on file-open failure, and the partial table state left by a parse failure. The gate reports only the selected base-code files (`Hash.h`, `Triangle.h`, and `HashTable.cpp`); test harness and benchmark code are not the coverage target. Coverage percentages depend on compiler and instrumentation details; the generated XML report and script gate are authoritative. Re-run `Run-Coverage.ps1` after source or test changes rather than relying on previously recorded percentages.

## Test review and next priorities

The current validation set is broad for the library's present behavior: 78 unit tests cover the point, triangle, parser, hash, and hash-table contracts; benchmark workloads validate representative lookup results, including negative scientific-notation vertices and direct-map collision hit/miss behavior; and CI runs both the unit suite and coverage gate. Verification after the latest changes: **78/78 unit tests passed**, the Release benchmark smoke workload passed, and the Debug coverage gate passed at **96.77% line coverage and 98.45% block coverage** overall.

| Validation layer | Useful evidence | Not a substitute for |
|---|---|---|
| GoogleTest unit suite | Deterministic behavior of parsing, quantization, hashing, reconstruction, collisions, and lookup | Tests of a separately built command-line process or malformed-input safety beyond the cases listed above |
| Benchmark executable | Smoke-level correctness checks and repeatable observations of selected workloads | A statistically controlled performance baseline or a pass/fail performance threshold |
| Coverage gate | Instrumented line and block execution for the selected library source files | Proof of correctness, test quality, or coverage of the console and benchmark applications |

Negative-coordinate validation includes direct scientific-notation parsing, plus exact and same-cell lookup hits and adjacent-cell misses independently on x, y, and z in the shared GoogleTest source (and therefore in the coverage executable). The benchmark separately validates the parsed negative values and runs the same negative-cell lookup matrix against a temporary STL fixture with checksum-verified results. These are correctness checks, not performance thresholds; safer behavior should be tested alongside a production change that implements it, rather than making current unsafe or partial behavior look intentional.

The highest-value additions to make with future production changes are:

1. **Parser hardening:** table-driven valid/invalid ASCII STL records, including whitespace and token boundaries, trailing data, non-finite numbers, and coordinates outside the quantizer's representable range.
2. **Safe construction semantics:** tests for the chosen behavior after malformed input, plus repeated and empty reconstruction; if construction becomes transactional, verify that a failed replacement preserves the previous table.
3. **Capacity and collision policy:** define and test lookup/construction behavior for a zero-capacity table and verify whichever collision guarantees the API promises.
4. **Consumer integration:** a console-process test for argument validation, parse failures, exit status, and a known hit/miss, along with a compile-only check that each public header works when included on its own.
5. **Performance regression tracking:** if performance is a release requirement, record repeated Release measurements on controlled hardware and compare them to an agreed baseline; keep timing thresholds out of ordinary unit tests.

## Known limitations and release readiness

- **A malformed STL can leave a partial reconstruction.** The current table is reset after the file opens and facets are then loaded incrementally. If parsing fails partway through, prior contents have already been cleared and earlier facets from the new file may remain. A file-open failure occurs before reset and preserves the previous contents.
- **Use a nonzero table size.** A zero-sized table may be constructed with an empty file, but constructing non-empty input or calling `Lookup()` has no valid slot and is unsafe.
- **Validate coordinates before loading.** Non-finite values and values whose scaled magnitude exceeds the `long long` range are not rejected by the parser, while quantization requires representable finite inputs.
- **Validate console triangle arguments.** `GetTriangle()` assumes the expected brace-delimited structure and does not bounds-check separator scanning, so malformed or truncated input is not robustly handled.
- **Account for direct-map collisions.** A colliding triangle is not retained, so lookup may return false for a triangle that appeared in the STL. Increase table size to reduce, not eliminate, this risk.
- **Public headers are not self-contained.** Consumers must currently supply standard-library includes and include `Triangle.h` before `HashTable.h`; this is an avoidable integration burden for a reusable library.

The table can be reconstructed from another STL, but release readiness is **conditional, not production-ready by default**. In addition to the limitations above, callers must normalize query triangles before lookup; this is easy to miss because triangle hashing itself is order-independent. Before release, make public headers self-contained, clarify or enforce the query-normalization contract, and resolve or explicitly accept the input-validation, zero-capacity, partial-reconstruction, and collision behaviors. Passing unit tests and the configured coverage threshold alone do not establish release readiness.

## Continuous integration

`.github/workflows/msbuild.yml` runs on pushes and pull requests to `master`. It:

1. restores NuGet packages;
2. builds the solution for x64 Release;
3. runs the unit-test executable;
4. runs a benchmark smoke workload with one construction run and 32 lookup iterations;
5. rebuilds and runs the instrumented Debug coverage executable with the shared GoogleTest suite;
6. enforces the configured coverage thresholds; and
7. uploads the coverage XML as the `geometric-hash-table-coverage` artifact.

## Repository conventions

- Keep unit tests in `GeometricHashTable.Tests/HashTable.GoogleTests.cpp`; the coverage project compiles this shared test source as well.
- Keep benchmark-only workloads in `GeometricHashTable.Benchmarks/Benchmarks.cpp`.
- Do not use benchmark timings as correctness assertions; use checksum and result validation for benchmark correctness.
