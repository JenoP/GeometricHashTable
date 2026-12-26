# Geometric Hash Table

A high-performance Geometric Hash Table implemented in C++ for efficient storage and lookup of 3D triangles.

The implementation features a dense, flat, memory-efficient, and cache-friendly data structure designed to maximize cache-hit rates and minimize lookup overhead. Leveraging a collision-free hash function for the target dataset, the hash table is heavily optimized for fast triangle lookups.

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
4. **Hash:** Coordinates are converted to grid integers with `std::llround(coordinate / tolerance)`, then mixed with `mix64()`. By default, triangle vertex hashes are sorted before combining, so the hash is independent of vertex order.
5. **Store:** `_LoadTriangles()` reads each facet through `ParseTriangle()` and stores the normalized triangle in its computed slot only if that slot is empty. 
6. **Reconstruct:** `Build()` clears the table before opening the file, then resizes it and loads the new contents.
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
table.Build("GeometricHashTable.Console/wavy_surface_100000.stl");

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

The tests cover, among other cases:

- positive, negative, negative scientific-notation (including `-1.000000e+00`), CRLF, whitespace-formatted, and very small finite coordinates (the tiny values are asserted component-by-component, not only through quantized equality)
- `ParseTriangle()` parsing of signed/scientific and very small finite coordinates, invalid numbers, partial assignment on a conversion error, and ignored trailing text after a coordinate
- `ParseTriangle()` stream handling for consecutive vertex records and non-vertex records interleaved between them; the tests characterize that an interleaved non-vertex record ends the facet early, leaving the remaining slots unchanged (the facet is stored with default or stale vertices)
- console query parsing, invalid or missing coordinates at every position, reporting, and process-level argument handling
- the ordered-vertex comparison performed by `Lookup()` and the requirement to normalize query triangles
- known and missing triangles in the included 100,000-facet STL fixture, using a strict independent fixture parser and a first-writer-wins slot model that shares production hashing and equality
- console reporting for two distinct facets that collide in the table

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
- hash distribution across 4096 buckets, with a deterministic 65,536-sample correctness preflight that fails if either hash collapses into an empty bucket or exceeds 64 entries per bucket
- quantized-cell point ordering and explicit `Triangle::Normalize()` workloads covering permutations, duplicate vertices, and quantized ordering ties

## Code coverage

Collect Microsoft Visual Studio Code Coverage from an unoptimized Debug build:

```powershell
.\Run-Coverage.ps1
```

Release coverage runs also disable compiler and whole-program optimization in the dedicated coverage project so the report retains source mappings for the base-code files. This is intentionally not an optimized production Release build.

By default, the report is written to `coverage.xml`. The script also verifies:

- overall coverage of at least 90% lines and 95% blocks
- at least 90% line and block coverage for each instrumented base source file
- instrumented `HashTable` functions: `Build`, `_Initialize`, `_LoadTriangles`, and `Lookup`; each required function, the stream parser, and the console entry point must have at least one covered line or block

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
3. exercises the built console and benchmark executables with process-level CLI checks (`.\Test-Cli.ps1`), including benchmark missing-fixture and zero-iteration cases;
4. runs the unit-test executable;
5. runs a benchmark smoke workload with one construction run and 32 lookup iterations;
6. rebuilds and runs the instrumented Debug coverage executable with the shared GoogleTest suite;
7. enforces the configured coverage thresholds; and
8. uploads the coverage XML as the `geometric-hash-table-coverage` artifact.
