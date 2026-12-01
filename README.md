# Geometric Hash Table

Geometric lookup table for ASCII STL vertices. This is a C++20 application with no external dependencies.

Dense, flat, memory efficient, cache friendly, super fast Hash table targeting higher Cache-hit rates.

Having given that Hash function is collision-free, implementation is heavily optimized for Lookups.

## Project layout

| Project | Role |
|---|---|
| `GeometricHashTable` | Application project containing the STL construction, hashing, lookup implementation, and command-line executable |
| `GeometricHashTable.Tests` | GoogleTest suite for parsing, hashing, normalization, reconstruction, collision, and lookup behavior |
| `GeometricHashTable.Benchmarks` | Release-oriented construction, lookup, initialization, hash, and distribution benchmarks |
| `GeometricHashTable.Coverage` | Instrumented test executable for Microsoft Visual Studio Code Coverage |

## How it works

1. **Read ASCII STL:** `HashTable::Construct()` scans for lines beginning with `outer loop` and reads the following three lines as vertex records. Binary STL is not supported.
2. **Parse coordinates:** `GetVertex()` fills a caller-provided `Point3&`. It requires the `vertex` prefix, then uses `std::from_chars` to read three coordinates; conversion errors throw `std::runtime_error`.
3. **Normalize:** The `Triangle` point constructor and `GetNormalizedTriangle()` sort vertices by X, then Y, then Z, treating coordinate differences below `1e-6` as ties. This aims to make construction and lookups independent of vertex order when using the normal `Triangle` constructor; see the ordering caveat below.
4. **Hash:** Coordinates are quantized with `std::llround(coordinate / tolerance)`, then mixed with `mix64()`. By default, triangle vertex hashes are sorted before combining, so the hash is order-independent.
5. **Store:** `_ConstructTriangle()` stores a triangle in its computed slot only if that slot is empty.
6. **Lookup:** `Lookup()` hashes the query to one slot and compares its triangle using `Point3`'s strict per-coordinate absolute tolerance of `1e-6`.

Primary source files:

- `GeometricHashTable/Triangle.h` - points, triangle ordering and STL vertex parsing
- `GeometricHashTable/Hash.h` - quantization, mixing and bucket reduction
- `GeometricHashTable/HashTable.h/.cpp` - STL construction and direct bucket lookup
- `GeometricHashTable/main.cpp` - command-line interface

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

All four Visual Studio projects are configured for Win32 and x64. The commands below use x64 and Release because those outputs are selected by the workflow and test runners.

## C++ API

```cpp
#include "GeometricHashTable/Triangle.h"
#include "GeometricHashTable/HashTable.h"

HashTable table(1'000'000);
table.Construct("GeometricHashTable.Console/wavy_surface_100000.stl");

Triangle triangle(
	Point3{ 0.0, 0.0, 0.0 },
	Point3{ 1.0, 0.0, 0.6661729 },
	Point3{ 1.0, 1.0, 0.6646931 });

bool exists = table.Lookup(triangle);

Point3 parsedVertex;
GetVertex("vertex 1.25 -2.5 3.75", parsedVertex);
// parsedVertex == Point3{ 1.25, -2.5, 3.75 }
```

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

The GoogleTest suite contains 72 tests across point, triangle, parser, hash, and hash-table behavior. The coverage executable builds this same test source, so coverage collection runs the same suite rather than a separate set of tests.

The tests cover, among other cases:

- positive, negative, scientific, CRLF, whitespace-formatted, and very small finite coordinates
- parser prefix validation and the current behavior for malformed, missing, out-of-range, incomplete-exponent, trailing, and non-finite coordinate input
- `GetVertex()` conversion errors for malformed, missing, and out-of-range coordinates, plus accepted numeric prefixes and ignored trailing tokens
- point equality and lexicographic ordering
- NaN-characterized behavior and negative-zero quantization
- every triangle vertex permutation
- winding-sensitive and winding-independent hash variants
- custom tolerances and table-size bounds
- empty, degenerate, duplicate, and colliding facets
- repeated and failed reconstruction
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

- construction at 250k, 1m, and 4m buckets
- serial, parallel, and bulk slot initialization
- exact, reordered, within-tolerance successful, missing, near-tolerance, mixed, randomized, and collision lookup workloads
- order-independent and winding-sensitive triangle hashes, plus point, quantization, mixer, and reference-based `GetVertex()` microbenchmarks
- hash distribution across 4096 buckets
- tolerance-aware point ordering and triangle-normalization microbenchmarks

Lookup workloads validate expected results with checksums and fail the executable on a mismatch. Benchmark timings are observations, not asserted performance thresholds; run Release builds on a representative, otherwise-idle machine when comparing results.

## Code coverage

Collect Microsoft Visual Studio Code Coverage from an unoptimized Debug build:

```powershell
.\Run-Coverage.ps1
```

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

In the latest verified Debug run, all **72 tests passed**. The selected base-code sources reached **97.27% line coverage** and **98.07% block coverage** (Hash: 100.00% / 100.00%; Triangle: 94.59% / 96.20%; HashTable: 97.14% / 98.80%). These figures are environment-dependent; the generated XML report and script gate are authoritative.

## Continuous integration

`.github/workflows/msbuild.yml` runs on pushes and pull requests to `master`. It:

1. restores NuGet packages;
2. builds the solution for x64 Release;
3. runs the unit-test executable;
4. runs a benchmark smoke workload with one construction run and 32 lookup iterations;
5. rebuilds and runs the instrumented Debug coverage executable with the shared 72-test suite;
6. enforces the configured coverage thresholds; and
7. uploads the coverage XML as the `geometric-hash-table-coverage` artifact.

## Repository conventions

- Keep unit tests in `GeometricHashTable.Tests/HashTable.GoogleTests.cpp`; the coverage project compiles this shared test source as well.
- Keep benchmark-only workloads in `GeometricHashTable.Benchmarks/Benchmarks.cpp`.
- Do not use benchmark timings as correctness assertions; use checksum and result validation for benchmark correctness.
