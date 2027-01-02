# Geometric Hash Table

A high-performance Geometric Hash Table implemented in C++ for efficient storage and lookup of 3D triangles.

The implementation features a dense, flat, memory-efficient, and cache-friendly data structure designed to maximize cache-hit rates and lookup performance. Leveraging a collision-free hash function, the hash table is aggressively optimized for ultra-fast lookups.

**I developed the hash table and its console application, while GitHub Copilot generated all the test applications.**

## Project layout

| Project | Role |
|---|---|
| `GeometricHashTable` | Static library containing STL construction, hashing, point/triangle types, and lookup |
| `GeometricHashTable.Console` | Command-line application for querying an STL file |
| `GeometricHashTable.Tests` | GoogleTest suite for console entry-point, parsing, hashing, normalization, reconstruction, collision, and lookup behavior |
| `GeometricHashTable.Benchmarks` | Release-oriented construction, lookup, initialization, hash, and distribution benchmarks |
| `GeometricHashTable.Coverage` | Instrumented executable that runs the shared GoogleTest source and console entry point under Microsoft Code Coverage |

## How it works

1. **Read ASCII STL:** `HashTable::Build()` scans for each `outer loop` record and passes the stream to `ParseTriangle()`. Binary STL is not supported.
2. **Parse coordinates:** `Geometry::ParseTriangle(std::ifstream&, Triangle&)` reads lines (skipping leading whitespace and blank lines) while they start with the lowercase keyword `vertex`, writing each into the next vertex slot.
3. **Normalize:** `Triangle` is an aggregate, so initialization preserves supplied vertex order. Calling `Triangle::Normalize()` sorts its vertices in place; `ParseTriangle()` normalizes parsed facets.
4. **Hash:** Coordinates are converted to grid integers with `std::llround(coordinate / tolerance)`, then mixed with `Mix64()`. By default, triangle vertex hashes are sorted before combining, so the hash is independent of vertex order.
5. **Store:** `_ParseTriangles()` reads each facet through `ParseTriangle()` and stores the normalized triangle in its computed slot only if that slot is empty. Collisions retain only the first triangle in a slot.
6. **Reconstruct:** `Build()` returns `false` if the file cannot be opened or the capacity is zero, clearing previously stored triangles. Otherwise it clears and resizes the table; a later parsing exception leaves the successfully loaded prefix of the new file.
7. **Lookup:** `Lookup()` hashes the query to one slot and compares the stored and supplied vertices in order using `Point3` grid-cell equality. Before any successful build, it returns `false`.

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

HashTable table;
if (!table.Build(1'000'000, "GeometricHashTable.Console/wavy_surface_100000.stl"))
	throw std::runtime_error("Unable to build hash table");

Triangle triangle{
	Point3{ 0.0, 0.0, 0.0 },
	Point3{ 1.0, 0.0, 0.6661729 },
	Point3{ 1.0, 1.0, 0.6646931 }};
triangle.Normalize();

bool exists = table.Lookup(triangle);

std::ifstream stlFile("triangle.stl");
// Position stlFile at the first vertex record before parsing.
Triangle parsedTriangle;
ParseTriangle(stlFile, parsedTriangle);
```

## Command-line executable

```text
GeometricHashTable.Console.exe <stl-file> <triangle>
```

The triangle argument contains three brace-delimited points. Quote the argument in PowerShell:

```powershell
.\x64\Release\GeometricHashTable.Console.exe `
  .\GeometricHashTable.Console\wavy_surface_100000.stl `
  "{{0.0,0.0,0.0}{1.0,0.0,0.6661729}{1.0,1.0,0.6646931}}"
```

The executable reports STL construction time, whether the triangle exists, and lookup time on standard output. Usage and error diagnostics are written to standard error. Its query parser extracts coordinates but does not validate the delimiter characters or reject trailing text; use the documented format and validate untrusted queries separately.

## Unit tests

Run the GoogleTest executable directly:

```powershell
.\x64\Release\GeometricHashTable.Tests.exe
```

The tests cover, among other cases:

- positive, negative, negative scientific-notation (including `-1.000000e+00`), CRLF, whitespace-formatted, very small finite, and large finite coordinates within the quantization range (the tiny values are asserted component-by-component, not only through quantized equality)
- `ParseTriangle()` parsing of signed/scientific and very small finite coordinates, invalid numbers, partial assignment on a conversion error, ignored trailing text after a coordinate, and bit-exact round trips for deterministic randomized values across a wide exponent range
- complete facets whose final vertex ends at EOF, through both `Build()` and the console process; successful metadata-only STL rebuilds also verify old contents are cleared
- console query parsing, invalid or missing coordinates at every position, reporting, empty files, whitespace-only queries, locked files, and process-level argument handling; process-level checks also exercise signed and scientific query formats, error precedence, all six vertex permutations, hit/miss queries against both shipped STL fixtures, and same-/adjacent-quantization-cell changes at all nine coordinates for both positive-origin and negative-coordinate fixtures
- lookup before a successful build, including after initial open and zero-capacity failures, and recovery after a successful build
- `Build()` return values and reconstruction state after open failures and zero-capacity requests, including a changed capacity, parsing failures, same-path file replacement, and subsequent successful builds; repeated rebuild sequences are checked against the slot model across multiple capacities
- known and missing triangles in the included 100,000-facet wavy surface and 128-facet closed disk STL fixtures, using a strict independent fixture parser and a first-writer-wins slot model that shares production hashing and equality; both fixtures are rebuilt and compared against the model across multiple table capacities
- randomized sparse-table/oracle comparisons across prime, power-of-two, and large capacities, including absent lookup probes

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

Run the same suite against the disk fixture:

```powershell
.\x64\Release\GeometricHashTable.Benchmarks.exe `
  .\GeometricHashTable.Console\disk_solid_32.stl 5 1000000
```

Measured groups include:

- fresh-table construction at 250k, 1m, and 4m buckets, plus repeated construction on a reused table, growth and shrinkage between 250k and 1m buckets, and empty-file, replacement-file, and missing-file reconstruction; facet throughput is based on the actual count of `outer loop` records in the selected fixture
- serial, parallel, and bulk initialization of equivalent slot layouts, with every strategy resetting and validating all bytes in every slot
- a valid multi-facet preflight with two independently expected hits and an absent query
- exact and explicitly normalized reordered queries, negative scientific-notation STL construction with exact/same-cell hits and adjacent-cell misses along x, y, and z, interleaved non-vertex-record, incomplete-facet, empty-facet and missing-`endloop` known-defect characterizations, repeated-vertex exact/same-cell hit and miss checks, same-quantized-cell hits, adjacent-cell misses, missing, mixed, randomized, and controlled direct-map collision hit/miss workloads
- hash distribution across 4096 buckets, with a deterministic 65,536-sample correctness preflight that fails if either hash collapses into an empty bucket or exceeds 64 entries per bucket
- quantized-cell point ordering and explicit `Triangle::Normalize()` workloads covering permutations, duplicate vertices, and quantized ordering ties; tied-vertex lookup preflights all hit and adjacent-cell miss permutations even on one-iteration runs
- triangle equality with reproducibly shuffled normalized, unordered, same-cell, and adjacent-cell pairs; zero-duration samples report throughput as `n/a`
- an odd/even sample-count self-check for benchmark min, mean, median, and max calculations before workloads run

## Code coverage

Collect Microsoft Visual Studio Code Coverage from an unoptimized Debug build:

```powershell
.\Run-Coverage.ps1
```

The summary attributes a function to the source file of its first reported range, excluding test functions that only contain an inlined production range. It aggregates function-level counts and chooses the most-covered instance for duplicate source mappings; it is not a per-line union across instances, so inspect the XML for detailed attribution.

To run the separate 100% Release-configuration coverage gate used in CI (the coverage project disables optimization even in Release, so this is not coverage of the optimized release binary):

```powershell
.\Run-Coverage.ps1 -Configuration Release -Output .\coverage-release.xml `
  -MinimumLineCoverage 100 -MinimumBlockCoverage 100 `
  -MinimumSourceLineCoverage 100 -MinimumSourceBlockCoverage 100
```

By default, the report is written to `coverage.xml`. The script also verifies:

- overall coverage of at least 90% lines and 95% blocks
- at least 90% line and block coverage for each instrumented base source file
- instrumented `HashTable` functions: `Build`, `_Init`, `_Hash`, `_ParseTriangles`, and `Lookup`; each required function, the stream parser, and the console entry point must have at least one covered line or block

The thresholds are configurable:

```powershell
.\Run-Coverage.ps1 `
  -MinimumLineCoverage 90 `
  -MinimumBlockCoverage 95 `
  -MinimumSourceLineCoverage 90 `
  -MinimumSourceBlockCoverage 90
```

## Continuous integration

`.github/workflows/msbuild.yml` runs on pushes and pull requests to `master`. It:

1. restores NuGet packages;
2. builds the solution for x64 Release;
3. exercises the built console and benchmark executables with process-level CLI checks (`.\Test-Cli.ps1`), including exact diagnostic stream assertions, benchmark empty and metadata-only fixture rejection, zero-iteration behavior, workload-section checks, relative fixture paths, coverage-runner parameter rejection, and a per-process timeout;
4. runs the unit-test executable;
5. runs benchmark smoke workloads on both STL fixtures with one construction run and 32 lookup iterations;
6. rebuilds and runs the instrumented Debug and Release coverage executables with the shared GoogleTest suite;
7. enforces the existing Debug thresholds and a separate 100% overall and per-source line and block gate for Release; and
8. uploads both coverage XML reports as the `geometric-hash-table-coverage` artifact.
