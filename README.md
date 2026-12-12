# Geometric Hash Table

Dense, flat, memory efficient, cache friendly, super fast Hash table targeting higher Cache-hit rates. Having given that Hash function is collision-free, implementation is heavily optimized for Lookups.

## Project layout

| Project | Role |
|---|---|
| `GeometricHashTable` | Static library containing STL construction, hashing, point/triangle types, and lookup |
| `GeometricHashTable.Console` | Command-line application for querying an STL file |
| `GeometricHashTable.Tests` | GoogleTest suite for console entry-point, parsing, hashing, normalization, reconstruction, collision, and lookup behavior |
| `GeometricHashTable.Benchmarks` | Release-oriented construction, lookup, initialization, hash, and distribution benchmarks |
| `GeometricHashTable.Coverage` | Instrumented executable that runs the shared GoogleTest source and console entry point under Microsoft Code Coverage |

## How it works

1. **Read ASCII STL:** `HashTable::Construct()` takes each line beginning with `vertex` into a rolling three-point buffer and stores that buffer whenever it sees a line beginning with `endloop`. It does not reset or validate the vertex count at facet boundaries, so malformed or incomplete facets can cause unintended triangles to be stored. Binary STL is not supported.
2. **Parse coordinates:** `GetVertex()` fills a caller-provided `Point3&` by parsing three coordinates after the expected six-character prefix offset. It does not validate that prefix; numeric conversion errors throw `std::system_error` (derived from `std::runtime_error`).
3. **Normalize:** `Triangle` is an aggregate, so initialization preserves the supplied vertex order. Calling `GetNormalizedTriangle()` sorts the triangle in place, lexicographically by quantized coordinate cell, and returns a reference to it. `HashTable` normalizes facets as it stores them; callers must normalize query triangles before `Lookup()` because lookup compares the stored and supplied vertices in order.
4. **Hash:** Coordinates are converted to grid integers with `std::llround(coordinate / tolerance)`, then mixed with `mix64()`. By default, triangle vertex hashes are sorted before combining, so the hash is independent of vertex order.
5. **Store:** `_ConstructTriangle()` normalizes each facet and stores it in its computed slot only if that slot is empty. There is no collision chain or probing.
6. **Reconstruct:** Each successful `Construct()` clears and resizes the table before reading the new file, replacing the previously loaded contents. A file-open failure occurs before this reset, so existing contents remain available.
7. **Lookup:** `Lookup()` hashes the query to one slot and compares the stored and supplied vertices in order using `Point3` grid-cell equality; it does not normalize the query.

### Quantization and equality

`Point3` equality is **same quantized cell**, not “absolute difference is less than epsilon.” Each coordinate is rounded with `std::llround(value / 1e-6)`; points are equal only when all three rounded integers match. Hashing uses the same quantization by default, so points considered equal by the normal `HashTable` path produce matching point hashes and triangle bucket indexes. Triangle equality remains vertex-order-sensitive; `GetNormalizedTriangle()` provides canonical order. `HashTable::Lookup()` does not normalize its argument, so normalize caller-created queries first (the console application does this).

This rule is transitive and keeps equality aligned with hashing, but it has a boundary trade-off: two very close values can be unequal if they lie on opposite sides of a rounding boundary. Conversely, values in one cell can differ by nearly `1e-6`. Half-cell ties follow `std::llround` rounding (away from zero). Direct callers of `hashPoint` or `hashTriangle` that pass a custom tolerance should not assume it matches `Point3` equality; the table uses the default `1e-6`, matching `detail::EPSILON`.

Quantization requires finite coordinates whose scaled values fit the range of `long long`. `GetVertex()` does not enforce that range or reject non-finite values, and `HashTable::Construct()` does not validate facet structure or report incomplete/malformed records that are skipped. Validate STL contents before loading; malformed vertex sequences can be silently discarded or grouped differently than their facet boundaries suggest.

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

`GetVertex()` requires a valid `Point3&` output argument. It does not validate the `vertex` prefix; it starts parsing at the expected six-character offset and uses `std::from_chars` for three numeric fields. A conversion error—including a malformed or missing coordinate and an out-of-range value—is reported as `std::runtime_error`. Numeric parsing is prefix-based: an incomplete exponent in the third coordinate (for example, `3e`) can be accepted as `3`, and text after the third parsed number is ignored; the same malformed token in an earlier coordinate can make the following conversion fail. Earlier output components may already have been assigned if a later conversion fails. Supply well-formed ASCII STL vertex lines; this parser is not a complete STL validator.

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

The shared GoogleTest source contains 100 tests across six suites. The unit-test and coverage projects compile the console `main.cpp` with its entry point renamed, allowing the actual command-line orchestration to be exercised in-process while keeping the production console target unchanged. Coverage runs execute the same tests against instrumented library and console source.

| Suite | Tests |
|---|---:|
| `ConsoleTests` | 9 |
| `Point3Tests` | 8 |
| `TriangleTests` | 5 |
| `VertexParsingTests` | 14 |
| `HashTests` | 20 |
| `HashTableTests` | 44 |
| **Total** | **100** |

The tests cover, among other cases:

- positive, negative, negative scientific-notation (including `-1.000000e+00`), CRLF, whitespace-formatted, and very small finite coordinates (the tiny values are asserted component-by-component, not only through quantized equality)
- negative scientific-notation STL construction and lookup, including exact and same-cell hits plus adjacent-cell misses along each coordinate axis
- `GetVertex()` conversion behavior for malformed, missing, out-of-range, incomplete-exponent, trailing, and non-finite coordinate input; it does not validate the expected `vertex` prefix
- `GetVertex()` conversion errors for malformed, missing, and out-of-range coordinates, partial output assignment after a later-coordinate failure, accepted numeric prefixes, ignored trailing tokens, and bounded strings constructed from non-null-terminated source ranges
- point equality and lexicographic ordering by quantization cell
- explicit, in-place triangle normalization across all vertex permutations, including duplicate vertices
- matching point/triangle equality and default-hash results, including same-cell and adjacent-cell boundary cases
- NaN-characterized parsing/comparison behavior and negative-zero quantization
- every triangle vertex permutation
- winding-sensitive and winding-independent hash variants
- custom-tolerance triangle hashing across same-cell coordinate variants, vertex permutations, and bounded table sizes
- empty, degenerate (including exactly two repeated vertices), duplicate, and colliding facets; one-bucket collision tests verify the first facet in file order is retained; non-vertex STL records are skipped even between vertex records, and malformed numeric data on a matching vertex line raises a conversion error while preserving facets already parsed. Incomplete groups are not validated as complete facets and may produce unintended stored triangles.
- the ordered-vertex comparison performed by `Lookup()` and the requirement to normalize query triangles
- same-cell and adjacent-cell hash-table lookups, including coordinates differing by less than `1e-6` but quantizing differently
- initial construction; same-file, different-file, and empty-file reconstruction; replacement of an occupied one-bucket slot; preservation of existing data after a file-open failure; replacement-table partial state after malformed numeric input interrupts reconstruction; clearing the table when malformed input appears before the first successfully parsed facet; and isolation between separately constructed tables during reconstruction
- known and missing triangles in the included 100,000-facet STL fixture
- console entry-point argument-count, extra-argument and missing-file handling (invalid invocations return failure and print the current `Usage:` and `Example:` text); successful hit/miss output and exit codes; the current behavior of skipping non-vertex construction records; scientific-notation query parsing with vertex normalization; a bounded malformed numeric token that reaches the query-conversion exception handler; and an existing directory path that reaches the STL-open failure handler
- STL construction continues collecting three vertex records when unrelated non-vertex records occur between them

The console tests invoke the real entry-point function in-process; they do not spawn the built executable or test operating-system shell quoting. Empty or unterminated triangle strings are not passed to the current parser because its scan has no end-of-input bound; add those cases after that production behavior is hardened. Likewise, tests avoid calling `GetVertex()` with strings shorter than the assumed prefix offset.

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

- fresh-table construction at 250k, 1m, and 4m buckets, plus repeated construction on a reused table and repeated empty-file, replacement-file, and missing-file reconstruction; facet throughput is based on the actual count of `outer loop` records in the selected fixture
- serial, parallel, and bulk slot initialization
- exact and explicitly normalized reordered queries, negative scientific-notation STL construction with exact/same-cell hits and adjacent-cell misses along x, y, and z, interleaved non-vertex-record hit/miss checks, repeated-vertex exact/same-cell hit and miss checks, same-quantized-cell hits, adjacent-cell misses, missing, mixed, randomized, and controlled direct-map collision hit/miss workloads
- order-independent, custom-tolerance, and winding-sensitive triangle hashes, plus point, quantization, mixer, and `GetVertex()` microbenchmarks for ordinary, bounded-input, and negative scientific-notation coordinates
- hash distribution across 4096 buckets
- quantized-cell point ordering and explicit `GetNormalizedTriangle()` normalization microbenchmarks

Lookup workloads validate expected results with checksums and fail the executable on a mismatch, including the interleaved-record construction hit/miss checks, the repeated-vertex exact/same-cell cases, and the empty-reconstruction check that a reused table no longer returns its previous triangle. The construction harness also verifies that independently constructed tables retain separate contents when one is reconstructed. The custom-tolerance triangle-hash benchmark verifies same-cell equivalence and vertex-permutation invariance before timing, then checks its result checksum. Ordinary, bounded-input, and negative scientific-notation parser workloads verify exact parsed coordinates before and after timing; the bounded-input workload excludes trailing backing-storage text from the string passed to the parser. The negative-coordinate lookup workload checks exact and same-cell hits plus adjacent-cell misses on each axis. One-bucket collision fixtures verify that the first triangle in file order remains lookupable and the displaced triangle is rejected, in both facet orders. These correctness checks guard coordinate parsing, the equality/hash contract, reconstruction, and the documented direct-map collision behavior. This executable is a benchmark smoke/correctness harness, not a separate unit-test project. Benchmark timings are observations, not asserted performance thresholds; run Release builds on a representative, otherwise-idle machine when comparing results.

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

The coverage executable compiles the shared GoogleTest source, `HashTable.cpp`, and the console `main.cpp` entry point (renamed for the test executable), ensuring both the production library and console orchestration are instrumented. The same suite exercises console argument validation, successful hit/miss reporting, query-conversion error handling, negative scientific-notation parsing and STL construction, quantized lookups, repeated-vertex triangles, and reconstruction behavior. The gate reports the selected production sources (`Hash.h`, `Triangle.h`, `HashTable.cpp`, and `GeometricHashTable.Console/main.cpp`); test harness and benchmark code are not the coverage target. Coverage percentages depend on compiler and instrumentation details; the generated XML report and script gate are authoritative. Re-run `Run-Coverage.ps1` after source or test changes rather than relying on previously recorded percentages.

## Validation status

Latest validation evidence (2026-12-12):

| Layer | Current evidence | Notes |
|---|---|---|
| Build | Full solution build succeeded | Validated in the current Visual Studio workspace |
| GoogleTest | x64 Release run: **100/100 passed** in the unit-test executable | Entry point is called in-process; does not validate shell quoting or establish safety for malformed/untrusted triangle input |
| Benchmarks | x64 Release smoke run succeeded with one construction run and 32 lookup iterations | Includes correctness workloads and independent-table isolation; smoke timings are not a statistically controlled baseline or performance gate |
| Coverage tests | Instrumented executable ran **100/100 passed**; coverage gate passed at **96.48% lines / 97.91% blocks** | Per-source coverage thresholds also passed; report is generated by `Run-Coverage.ps1` |

The coverage executable compiles the same GoogleTest source as the unit-test executable, so unit cases—including independent-table isolation, bounded-source-range parser coverage, and malformed reconstruction state—are automatically exercised under instrumentation. The suite and benchmark harness cover lookup/hash behavior, reconstruction, negative scientific notation, and collision behavior. However, the current STL reader stores its current vertex buffer on every `endloop` without checking that the facet contributed exactly three vertices. Malformed input can therefore create unintended stored triangles; validate source STL files or harden the parser and add rejection tests before release. Console parsing also scans triangle arguments without an end-of-input bound, so empty or unterminated input is not safe to test until that parser is hardened.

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
