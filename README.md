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

1. **Read ASCII STL:** `HashTable::Construct()` scans for each `outer loop` record and passes the stream to `GetTriangle()`. Binary STL is not supported.
2. **Parse coordinates:** `Geometry::GetTriangle(std::ifstream&, Triangle&)` reads lines (skipping leading whitespace and blank lines) while they start with the lowercase keyword `vertex`, writing each into the next vertex slot. The first non-vertex line (normally `endloop`) ends the facet and is consumed. Exactly one separator character is skipped before each coordinate. Numeric conversion errors are surfaced as `std::system_error`. The parser does not count vertices: fewer than three leave stale or default slots (a phantom triangle, or the origin triangle when there are none), a missing `endloop` swallows the next `outer loop` line so that facet is lost, and four or more consecutive vertex lines write out of bounds.
3. **Normalize:** `Triangle` is an aggregate, so initialization preserves supplied vertex order. Calling `Triangle::Normalize()` sorts its vertices in place; `GetTriangle()` normalizes parsed facets.
4. **Hash:** Coordinates are converted to grid integers with `std::llround(coordinate / tolerance)`, then mixed with `mix64()`. By default, triangle vertex hashes are sorted before combining, so the hash is independent of vertex order.
5. **Store:** `_ConstructTriangle()` normalizes each facet and stores it in its computed slot only if that slot is empty. There is no collision chain or probing.
6. **Reconstruct:** Each successful `Construct()` clears and resizes the table before reading the new file, replacing the previously loaded contents. A file-open failure occurs before this reset, so existing contents remain available.
7. **Lookup:** `Lookup()` hashes the query to one slot and compares the stored and supplied vertices in order using `Point3` grid-cell equality.

## Primary source files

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

using namespace Geometry;

HashTable table(1'000'000);
table.Construct("GeometricHashTable.Console/wavy_surface_100000.stl");

Triangle triangle{
	Point3{ 0.0, 0.0, 0.0 },
	Point3{ 1.0, 0.0, 0.6661729 },
	Point3{ 1.0, 1.0, 0.6646931 }};
triangle.Normalize();

bool exists = table.Lookup(triangle);

std::ifstream stlFile("triangle.stl");
// Position stlFile at the first vertex record before parsing.
Triangle parsedTriangle;
GetTriangle(stlFile, parsedTriangle);
```

The standard-library includes above are required because the current public headers use declarations they do not include themselves. Include `Triangle.h` before `HashTable.h`.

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

The shared GoogleTest source contains 160 active tests across nine suites, plus 10 `DISABLED_` tests that document known defects (run them with `--gtest_also_run_disabled_tests`; those that exercise undefined behavior can abort and must not be run in the Debug coverage executable). Known base-code defects are pinned by active characterization tests where that is safe, and by `DISABLED_` tests that state the desired behavior. The unit-test and coverage projects compile the console `main.cpp` with its entry point renamed, allowing the actual command-line orchestration to be exercised in-process while keeping the production console target unchanged. Coverage runs execute the same tests against instrumented library and console source.

| Suite | Tests |
|---|---:|
| `ConsoleTests` | 17 |
| `Point3Tests` | 11 |
| `TriangleTests` | 9 |
| `TriangleParsingTests` | 29 |
| `HashTests` | 29 |
| `HashTableTests` | 56 |
| `ParseResultTests` | 2 |
| `IsAlmostEqualTests` | 1 |
| `HashTableModelTests` | 6 |
| **Total** | **160** |

The tests cover, among other cases:

- positive, negative, negative scientific-notation (including `-1.000000e+00`), CRLF, whitespace-formatted, and very small finite coordinates (the tiny values are asserted component-by-component, not only through quantized equality)
- negative scientific-notation STL construction and lookup, including exact and same-cell hits plus adjacent-cell misses along each coordinate axis
- `GetTriangle()` parsing of signed/scientific and very small finite coordinates, invalid or incomplete coordinates, partial assignment on a conversion error, and ignored trailing text after a coordinate
- long vertex lines, consecutive triangles, and a final vertex at EOF; conversion result pointer and error-code propagation
- `GetTriangle()` stream handling for consecutive vertex records and non-vertex records interleaved between them; the tests characterize that an interleaved non-vertex record ends the facet early, leaving the remaining slots unchanged (the facet is stored with default or stale vertices)
- point equality and lexicographic ordering by quantization cell
- explicit, idempotent in-place triangle normalization across all vertex permutations, including duplicate vertices
- matching point/triangle equality and default-hash results, including same-cell and adjacent-cell boundary cases
- NaN-characterized parsing/comparison behavior and negative-zero quantization
- every triangle vertex permutation
- winding-sensitive and winding-independent hash variants, with fixed reference vectors for point and triangle hashes
- custom-tolerance triangle hashing across same-cell coordinate variants, vertex permutations, and bounded table sizes; deterministic structured point and triangle samples also check bucket spread
- empty, degenerate (including exactly two repeated vertices), duplicate, and colliding facets; one-bucket collision tests verify the first facet in file order is retained. Malformed numeric data on a matching vertex line raises a conversion error while preserving facets already parsed. Interleaved records and incomplete groups can produce unintended stored triangles; characterization tests assert the current phantom triangles and `DISABLED_` tests state the intended behavior.
- the ordered-vertex comparison performed by `Lookup()` and the requirement to normalize query triangles
- same-cell and adjacent-cell hash-table lookups, including coordinates differing by less than `1e-6` but quantizing differently
- initial construction; same-file, different-file, and empty-file reconstruction; replacement of an occupied one-bucket slot; preservation of existing data after a file-open failure; replacement-table partial state after malformed numeric input interrupts reconstruction; clearing the table when malformed input appears before the first successfully parsed facet; and isolation between separately constructed tables during reconstruction
- known and missing triangles in the included 100,000-facet STL fixture
- console entry-point argument-count, extra-argument and missing-file handling (invalid invocations return failure and print the current `Usage:` and `Example:` text); successful hit/miss output and exit codes; the current behavior of skipping non-vertex construction records; scientific-notation query parsing with vertex normalization; malformed and out-of-range query numbers that currently fail stream extraction silently and still produce a normal lookup report; and an existing directory path that reaches the STL-open failure handler
- STL construction with unrelated non-vertex records between vertices is currently characterized as storing the facet as origin vertices; this is a known parser limitation, not supported behavior
- additional coverage: `GetTriangle()` stream contract (terminator consumption, stale slots, CRLF/tabs/blank lines, BOM, bit-exact round trips, one-separator and lowercase-only limitations); `mix64` reference vectors, avalanche, range-reduction consistency and bucket evenness; compile-time layout/copy/move `static_assert`s; and randomized model tests that compare the table against an independent line-based STL parser plus a first-wins direct-map oracle (including the 100,000-facet fixture, sparse and collision-heavy tables, in-cell/out-of-cell perturbations, all vertex permutations and concurrent const lookups)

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
- serial, parallel, and bulk initialization of equivalent slot layouts, with every strategy resetting and validating all bytes in every slot
- exact and explicitly normalized reordered queries, negative scientific-notation STL construction with exact/same-cell hits and adjacent-cell misses along x, y, and z, interleaved non-vertex-record, incomplete-facet, empty-facet and missing-`endloop` current-behavior checks, repeated-vertex exact/same-cell hit and miss checks, same-quantized-cell hits, adjacent-cell misses, missing, mixed, randomized, and controlled direct-map collision hit/miss workloads
- order-independent, custom-tolerance, and winding-sensitive triangle hashes, plus point, quantization, mixer, and stream-based `GetTriangle()` parser microbenchmarks, including consecutive short and long records; core point/triangle hash benchmarks first validate fixed output vectors
- hash distribution across 4096 buckets, with a deterministic 65,536-sample correctness preflight that fails if either hash collapses into an empty bucket or exceeds 64 entries per bucket
- quantized-cell point ordering and explicit `Triangle::Normalize()` workloads covering permutations, duplicate vertices, and quantized ordering ties
- full `facet`/`outer loop`/`endloop`/`endfacet` block parsing, a 20,000-facet synthetic STL construction checked against a first-wins oracle, and a fixture validation that compares `GetTriangle()` with an independent parser and every lookup with the oracle (reporting the direct-map hit rate)

Lookup workloads validate expected results individually before timing and also use checksums to fail the executable on a mismatch, including randomized query sets, repeated-vertex exact/same-cell cases, and the empty-reconstruction check that a reused table no longer returns its previous triangle. For an incomplete facet, the benchmark checks the current behavior: the phantom triangle is retained (and so is a facet lost to a missing `endloop`). These are characterizations of known limitations, not evidence that such input is supported. The construction harness also verifies that independently constructed tables retain separate contents when one is reconstructed. The hash microbenchmarks verify fixed point, order-independent triangle, and winding-sensitive triangle outputs against known vectors before timing. The custom-tolerance triangle-hash benchmark verifies same-cell equivalence and vertex-permutation invariance before timing, then checks its result checksum. Ordinary, bounded-input, and negative scientific-notation parser workloads verify exact parsed coordinates before and after timing; the bounded-input workload excludes trailing backing-storage text from the string passed to the parser. The negative-coordinate lookup workload checks exact and same-cell hits plus adjacent-cell misses on each axis. One-bucket collision fixtures verify that the first triangle in file order remains lookupable and the displaced triangle is rejected, in both facet orders. These correctness checks guard coordinate parsing, the equality/hash contract, reconstruction, and the documented direct-map collision behavior. This executable is a benchmark smoke/correctness harness, not a separate unit-test project. Benchmark timings are observations, not asserted performance thresholds; run Release builds on a representative, otherwise-idle machine when comparing results.

## Code coverage

Collect Microsoft Visual Studio Code Coverage from an unoptimized Debug build:

```powershell
.\Run-Coverage.ps1
```

Release coverage runs also disable compiler and whole-program optimization in the dedicated coverage project so the report retains source mappings for the base-code files. This is intentionally not an optimized production Release build.

By default, the report is written to `coverage.xml`. The script also verifies:

- overall coverage of at least 90% lines and 95% blocks
- at least 90% line and block coverage for each instrumented base source file
- instrumented `HashTable` functions: `Construct`, `_Initialize`, `_ConstructTriangle`, and `Lookup`; each required function, the stream parser, and the console entry point must have at least one covered line or block

The thresholds are configurable:

```powershell
.\Run-Coverage.ps1 `
  -MinimumLineCoverage 90 `
  -MinimumBlockCoverage 95 `
  -MinimumSourceLineCoverage 90 `
  -MinimumSourceBlockCoverage 90
```

The coverage executable compiles the shared GoogleTest source, `HashTable.cpp`, and the console `main.cpp` entry point (renamed for the test executable), ensuring both the production library and console orchestration are instrumented. The same suite exercises console argument validation, successful hit/miss reporting, current malformed-query extraction behavior (with the intended error handling retained as a disabled test), negative scientific-notation parsing and STL construction, quantized lookups, repeated-vertex triangles, and reconstruction behavior. The gate reports the selected production sources (`Hash.h`, `Triangle.h`, `HashTable.cpp`, and `GeometricHashTable.Console/main.cpp`), and requires the stream-based `GetTriangle()` parser to appear in the coverage report. Test harness and benchmark code are not the coverage target. Coverage percentages depend on compiler and instrumentation details; the generated XML report and script gate are authoritative. Re-run `Run-Coverage.ps1` after source or test changes rather than relying on previously recorded percentages.

## Validation status

| Layer | Current evidence | Notes |
|---|---|---|
| Build | x64 Release solution and Debug coverage executable built successfully | Debug coverage linking reports two missing GoogleTest PDB warnings (LNK4099) |
| GoogleTest | x64 Release: **160/160 active tests passed** (10 `DISABLED_` defect-demonstration tests not run by default); x64 Debug coverage executable: **160/160 passed** | Disabled tests record desired behavior that current parser/table defects do not satisfy; dangerous undefined-behavior cases are not run in Debug |
| Benchmarks | x64 Release smoke run (`1 32`) exits 0 | Checksum, oracle, characterization, and fixed hash-vector checks pass; the fixture hit rate is about 95.21% of facets because of direct-map collisions |
| Coverage tests | Debug `Run-Coverage.ps1` passes its gate | 96.45% overall line coverage and 97.83% block coverage; each instrumented file exceeds 90% line and block coverage |

The coverage executable compiles the same GoogleTest source as the unit-test executable. A previous Debug abort in `TriangleParsingTests.IncompleteCoordinatesThrowSystemError` was caused by `GetTriangle()` passing `first > last` to `std::from_chars` for a vertex line with a missing trailing coordinate (`vertex 1 2`); that input is now covered only by a `DISABLED_` test so the Debug gate runs to completion.

### Release readiness

**Not ready for release.** The active unit tests, benchmark smoke run and coverage gate pass, but they partly characterize known defects rather than prove intended behavior. Blocking issues in the untouched base code: (1) `GetTriangle()` has an unbounded vertex index, so four or more consecutive `vertex` lines write out of bounds, and a vertex line with a missing coordinate passes `first > last` to `std::from_chars` (undefined behavior); (2) incomplete facets store phantom triangles (stale or origin vertices), and a missing `endloop` silently loses the next facet; (3) the console query parser has no end-of-input check, ignores failed/out-of-range numeric extraction (so malformed input can produce a success-shaped lookup report), and compares `triangleStr == ""` by pointer; (4) `Lookup()` on an unconstructed or zero-capacity table indexes an empty vector; (5) direct-map collisions silently discard triangles (about 4.8% of facets in the bundled fixture), contradicting the collision-free premise; (6) the STL parser accepts only lowercase keywords and one separator character. Also note that the headers are not self-contained and `Hash.h` relies on MSVC-only `std::_Unsigned128`. Resolve or explicitly constrain these behaviors, enable the corresponding `DISABLED_` tests, and rerun the Release unit suite, benchmark smoke test, and coverage gate before release. No production code was changed.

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
