#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <execution>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <vector>

#include "../GeometricHashTable/Triangle.h"
#include "../GeometricHashTable/Hash.h"
#include "../GeometricHashTable/HashTable.h"

using Clock = std::chrono::steady_clock;
using Duration = std::chrono::duration<double, std::nano>;


using namespace Geometry;


namespace {

constexpr std::uint32_t TABLE_SIZE = 1'000'000;

struct Summary
{
	double min;
	double mean;
	double median;
	double max;
};

struct BenchmarkOptions
{
	std::size_t constructionIterations = 5;
	std::size_t lookupIterations = 1'000'000;
	std::filesystem::path stlPath;
};

std::filesystem::path UniqueTemporaryPath()
{
	static std::atomic<unsigned long long> counter{ 0 };
	return std::filesystem::temp_directory_path() /
		("GeometricHashTable.Benchmarks." +
			std::to_string(Clock::now().time_since_epoch().count()) + "." +
			std::to_string(counter.fetch_add(1)) + ".stl");
}

class TemporaryStlFile
{
public:
	explicit TemporaryStlFile(const std::string& contents)
		: m_path(UniqueTemporaryPath())
	{
		std::ofstream file(m_path);
		if (!file)
			throw std::runtime_error("Unable to create temporary STL file for benchmark checks.");

		file << contents;
		if (!file)
		{
			file.close();
			std::error_code error;
			std::filesystem::remove(m_path, error);
			throw std::runtime_error("Unable to write temporary STL file for benchmark checks.");
		}
	}

	~TemporaryStlFile()
	{
		std::error_code error;
		std::filesystem::remove(m_path, error);
	}

	const std::filesystem::path& path() const { return m_path; }

private:
	std::filesystem::path m_path;
};

Summary Summarize(std::vector<double> samples)
{
	std::sort(samples.begin(), samples.end());

	const double mean = std::accumulate(samples.begin(), samples.end(), 0.0) /
		static_cast<double>(samples.size());

	const std::size_t middle = samples.size() / 2;
	const double median = samples.size() % 2 == 0
		? (samples[middle - 1] + samples[middle]) / 2.0
		: samples[middle];

	return { samples.front(), mean, median, samples.back() };
}

void PrintSummary(const char* name, const Summary& summary, const char* unit,
	double operationsPerRun = 0.0, bool milliseconds = false)
{
	std::cout << std::left << std::setw(34) << name
		<< std::right << " min=" << std::fixed << std::setprecision(3) << summary.min << unit
		<< " mean=" << summary.mean << unit
		<< " median=" << summary.median << unit
		<< " max=" << summary.max << unit;

	if (operationsPerRun > 0.0)
	{
		const double throughput = milliseconds
			? operationsPerRun * 1'000.0 / summary.median
			: operationsPerRun * 1'000'000'000.0 / summary.median;
		std::cout << " throughput=" << std::setprecision(2) << throughput << " ops/sec";
	}

	std::cout << '\n';
}

std::size_t ParseSizeOption(const char* value, const char* optionName)
{
	if (value == nullptr || *value == '\0')
		throw std::invalid_argument(std::string("Invalid benchmark ") + optionName + ".");

	const std::string_view text(value);
	std::size_t parsed = 0;
	const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed);
	if (result.ec != std::errc() || result.ptr != text.data() + text.size())
		throw std::invalid_argument(std::string("Invalid benchmark ") + optionName + ": " + value);

	return parsed;
}

BenchmarkOptions ParseOptions(int argc, char* argv[])
{
	if (argc > 4)
		throw std::invalid_argument("Unexpected benchmark arguments.");

	BenchmarkOptions options;

	if (argc > 1)
		options.stlPath = argv[1];
	if (argc > 2)
		options.constructionIterations = ParseSizeOption(argv[2], "construction-runs");
	if (argc > 3)
		options.lookupIterations = ParseSizeOption(argv[3], "lookup-iterations");

	if (options.constructionIterations == 0)
		options.constructionIterations = 1;
	if (options.lookupIterations == 0)
		options.lookupIterations = 1;

	if (options.stlPath.empty())
	{
		const std::filesystem::path repositoryRoot = std::filesystem::path(__FILE__).parent_path().parent_path();
		options.stlPath = repositoryRoot / "GeometricHashTable.Console" / "wavy_surface_100000.stl";
	}

	return options;
}

Triangle BuildTriangle(double x1, double y1, double z1,
	double x2, double y2, double z2,
	double x3, double y3, double z3)
{
	Triangle triangle{
		Point3{ x1, y1, z1 },
		Point3{ x2, y2, z2 },
		Point3{ x3, y3, z3 } };
	triangle.Normalize();
	return triangle;
}

std::vector<Triangle> LoadLookupTriangles(const std::filesystem::path& stlPath,
	std::size_t maximumCount);

std::size_t CountStlFacets(const std::filesystem::path& stlPath)
{
	std::ifstream input(stlPath);
	if (!input)
		throw std::runtime_error("Unable to open STL fixture to count benchmark facets.");

	std::size_t facetCount = 0;
	std::string line;
	while (std::getline(input >> std::ws, line))
	{
		if (line.starts_with("outer loop"))
			++facetCount;
	}

	return facetCount;
}

struct BenchmarkSlotLayout
{
	std::uint8_t IsOccupied;
	alignas(Triangle) std::uint8_t TriangleStorage[sizeof(Triangle)];
};

void InitializeSlotsSerial(std::vector<BenchmarkSlotLayout>& slots)
{
	for (auto& slot : slots)
		std::memset(&slot, 0, sizeof(slot));
}

void InitializeSlotsParallel(std::vector<BenchmarkSlotLayout>& slots)
{
	std::for_each(std::execution::par_unseq, slots.begin(), slots.end(),
		[](BenchmarkSlotLayout& slot) { std::memset(&slot, 0, sizeof(slot)); });
}

void InitializeSlotsWithBulkZero(std::vector<BenchmarkSlotLayout>& slots)
{
	std::memset(slots.data(), 0, slots.size() * sizeof(BenchmarkSlotLayout));
}

bool IsSlotZeroed(const BenchmarkSlotLayout& slot)
{
	const auto* bytes = reinterpret_cast<const unsigned char*>(&slot);
	return std::all_of(bytes, bytes + sizeof(slot),
		[](unsigned char value) { return value == 0; });
}

void RunInitializationStrategy(const char* name, const BenchmarkOptions& options,
	void (*initialize)(std::vector<BenchmarkSlotLayout>&))
{
	std::vector<BenchmarkSlotLayout> slots(TABLE_SIZE);
	initialize(slots);

	std::vector<double> samples;
	samples.reserve(options.constructionIterations);

	for (std::size_t iteration = 0; iteration < options.constructionIterations; ++iteration)
	{
		std::memset(slots.data(), 0xFF, slots.size() * sizeof(BenchmarkSlotLayout));

		const auto start = Clock::now();
		initialize(slots);
		const auto end = Clock::now();

		if (!std::all_of(slots.begin(), slots.end(), IsSlotZeroed))
		{
			throw std::runtime_error(std::string("Initialization benchmark failed: ") + name);
		}

		samples.push_back(
			std::chrono::duration_cast<Duration>(end - start).count() / 1'000'000.0);
	}

	PrintSummary(name, Summarize(samples), " ms");
}

void RunInitializationBenchmarks(const BenchmarkOptions& options)
{
	const double storageMiB = static_cast<double>(TABLE_SIZE * sizeof(BenchmarkSlotLayout)) /
		(1024.0 * 1024.0);
	std::cout << "\nSlot initialization strategies (" << TABLE_SIZE << " slots, "
		<< std::fixed << std::setprecision(1) << storageMiB
		<< " MiB; all bytes reset to zero)\n";
	RunInitializationStrategy("init-slots-serial", options, InitializeSlotsSerial);
	RunInitializationStrategy("init-slots-parallel", options, InitializeSlotsParallel);
	RunInitializationStrategy("init-slots-bulk-zero", options, InitializeSlotsWithBulkZero);
}

void RunIndependentTableValidation()
{
	TemporaryStlFile firstFile(
		"solid first\n outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\nendsolid first\n");
	TemporaryStlFile secondFile(
		"solid second\n outer loop\n  vertex 5 5 0\n  vertex 6 5 0\n  vertex 5 6 0\n endloop\nendsolid second\n");
	TemporaryStlFile emptyFile("solid empty\nendsolid empty\n");
	const Triangle firstTriangle = BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0);
	const Triangle secondTriangle = BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0);
	HashTable firstTable(65'536);
	HashTable secondTable(65'536);

	firstTable.Build(firstFile.path().string());
	secondTable.Build(secondFile.path().string());
	if (!firstTable.Lookup(firstTriangle) || firstTable.Lookup(secondTriangle) ||
		secondTable.Lookup(firstTriangle) || !secondTable.Lookup(secondTriangle))
	{
		throw std::runtime_error("Independent-table benchmark validation failed before reconstruction.");
	}

	firstTable.Build(emptyFile.path().string());
	if (firstTable.Lookup(firstTriangle) || !secondTable.Lookup(secondTriangle))
		throw std::runtime_error("Independent-table benchmark validation failed after reconstruction.");

	std::cout << "independent-table-isolation: passed\n";
}

int RunConstructionBenchmarks(const BenchmarkOptions& options)
{
	if (!std::filesystem::exists(options.stlPath))
	{
		std::cerr << "STL fixture not found: " << options.stlPath << '\n';
		return 1;
	}

	RunIndependentTableValidation();
	const std::size_t facetCount = CountStlFacets(options.stlPath);
	const double facetsPerRun = static_cast<double>(facetCount);
	std::vector<double> samples;
	samples.reserve(options.constructionIterations);

	{
		HashTable warmup(TABLE_SIZE);
		warmup.Build(options.stlPath.string());
	}

	for (std::size_t iteration = 0; iteration < options.constructionIterations; ++iteration)
	{
		HashTable table(TABLE_SIZE);
		const auto start = Clock::now();
		table.Build(options.stlPath.string());
		const auto end = Clock::now();
		samples.push_back(std::chrono::duration_cast<Duration>(end - start).count() / 1'000'000.0);
	}

	const Summary summary = Summarize(samples);
	std::cout << "\nConstruction (" << facetCount << "-facet STL, table-size summary)\n";
	std::cout << "  fixture: " << options.stlPath << '\n';
	PrintSummary("construct-table-1m", summary, " ms", facetsPerRun, true);

	{
		const std::vector<Triangle> sampleTriangles = LoadLookupTriangles(options.stlPath, 1);
		const Triangle& sampleTriangle = sampleTriangles.front();
		HashTable reusedTable(TABLE_SIZE);
		reusedTable.Build(options.stlPath.string());
		if (!reusedTable.Lookup(sampleTriangle))
			throw std::runtime_error("Construction reuse benchmark warmup lookup failed.");

		std::vector<double> reuseSamples;
		reuseSamples.reserve(options.constructionIterations);
		for (std::size_t iteration = 0; iteration < options.constructionIterations; ++iteration)
		{
			const auto start = Clock::now();
			reusedTable.Build(options.stlPath.string());
			const auto end = Clock::now();
			reuseSamples.push_back(
				std::chrono::duration_cast<Duration>(end - start).count() / 1'000'000.0);
			if (!reusedTable.Lookup(sampleTriangle))
				throw std::runtime_error("Construction reuse benchmark lookup failed.");
		}

		PrintSummary("construct-reuse-table-1m", Summarize(reuseSamples), " ms", facetsPerRun, true);

		TemporaryStlFile emptyStl("solid empty\nendsolid empty\n");
		std::vector<double> emptyReuseSamples;
		emptyReuseSamples.reserve(options.constructionIterations);
		for (std::size_t iteration = 0; iteration < options.constructionIterations; ++iteration)
		{
			const auto start = Clock::now();
			reusedTable.Build(emptyStl.path().string());
			const auto end = Clock::now();
			emptyReuseSamples.push_back(
				std::chrono::duration_cast<Duration>(end - start).count() / 1'000'000.0);
			if (reusedTable.Lookup(sampleTriangle))
				throw std::runtime_error("Empty reconstruction benchmark retained a previous triangle.");
		}

		PrintSummary("construct-reuse-empty-table-1m", Summarize(emptyReuseSamples), " ms");

		TemporaryStlFile replacementStl(
			"solid replacement\n"
			" outer loop\n  vertex 5 5 0\n  vertex 6 5 0\n  vertex 5 6 0\n endloop\n"
			"endsolid replacement\n");
		const Triangle replacementTriangle = BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0);
		std::vector<double> replacementSamples;
		replacementSamples.reserve(options.constructionIterations);
		for (std::size_t iteration = 0; iteration < options.constructionIterations; ++iteration)
		{
			const auto start = Clock::now();
			reusedTable.Build(replacementStl.path().string());
			const auto end = Clock::now();
			replacementSamples.push_back(
				std::chrono::duration_cast<Duration>(end - start).count() / 1'000'000.0);
			if (!reusedTable.Lookup(replacementTriangle) || reusedTable.Lookup(sampleTriangle))
				throw std::runtime_error("Replacement reconstruction benchmark retained incorrect table state.");
		}
		PrintSummary("construct-reuse-replacement-table-1m", Summarize(replacementSamples), " ms");

		const std::filesystem::path missingPath = UniqueTemporaryPath();
		try
		{
			reusedTable.Build(missingPath.string());
			throw std::runtime_error("Missing reconstruction benchmark unexpectedly succeeded.");
		}
		catch (const std::invalid_argument&)
		{
			// A failed Build leaves table state unspecified, so do not lookup until a valid rebuild.
			std::cout << "construct-reuse-missing-file-1m: invalid_argument (state not queried)\n";
		}

		reusedTable.Build(replacementStl.path().string());
		if (!reusedTable.Lookup(replacementTriangle) || reusedTable.Lookup(sampleTriangle))
			throw std::runtime_error("Malformed reconstruction benchmark did not establish replacement contents.");

		TemporaryStlFile malformedStl(
			"solid malformed_replacement\n"
			" outer loop\n  vertex invalid 5 5\n endloop\n"
			"endsolid malformed_replacement\n");
		try
		{
			reusedTable.Build(malformedStl.path().string());
			throw std::runtime_error("Malformed reconstruction benchmark unexpectedly succeeded.");
		}
		catch (const std::system_error&)
		{
			if (reusedTable.Lookup(replacementTriangle) || reusedTable.Lookup(sampleTriangle))
				throw std::runtime_error("Malformed reconstruction benchmark retained previous table contents.");
			std::cout << "construct-reuse-malformed-rebuild-cleared-1m: system_error (replacement contents cleared)\n";
		}

		reusedTable.Build(replacementStl.path().string());
		if (!reusedTable.Lookup(replacementTriangle) || reusedTable.Lookup(sampleTriangle))
			throw std::runtime_error("Valid reconstruction failed after malformed-file recovery.");
		std::cout << "construct-reuse-recover-after-malformed-file-1m: passed\n";
	}

	for (const uint32_t tableSize : { 250'000u, 4'000'000u })
	{
		std::vector<double> scalingSamples;
		scalingSamples.reserve(options.constructionIterations);

		for (std::size_t iteration = 0; iteration < options.constructionIterations; ++iteration)
		{
			HashTable table(tableSize);
			const auto start = Clock::now();
			table.Build(options.stlPath.string());
			const auto end = Clock::now();
			scalingSamples.push_back(
				std::chrono::duration_cast<Duration>(end - start).count() / 1'000'000.0);
		}

		const Summary scalingSummary = Summarize(scalingSamples);
		const std::string name = tableSize >= 1'000'000
			? "construct-table-" + std::to_string(tableSize / 1'000'000) + "m"
			: "construct-table-" + std::to_string(tableSize / 1'000) + "k";
		PrintSummary(name.c_str(), scalingSummary, " ms", facetsPerRun, true);
	}

	return 0;
}

void RunLookupBenchmark(const char* name, const HashTable& table,
	const Triangle& triangle, std::size_t iterations,
	bool expectedResult)
{
	std::uint64_t checksum = 0;

	const auto start = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
		checksum += table.Lookup(triangle) ? 1 : 0;
	const auto end = Clock::now();

	const double elapsedNanoseconds = std::chrono::duration_cast<Duration>(end - start).count();
	const double nsPerLookup = elapsedNanoseconds / static_cast<double>(iterations);

	const bool checksumMatches = expectedResult
		? checksum == iterations
		: checksum == 0;

	if (!checksumMatches)
		throw std::runtime_error(std::string("Lookup benchmark checksum mismatch: ") + name);

	std::cout << std::left << std::setw(34) << name
		<< std::right << " time=" << std::fixed << std::setprecision(3)
		<< nsPerLookup << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / nsPerLookup << " ops/sec\n";
}

std::vector<Triangle> LoadLookupTriangles(const std::filesystem::path& stlPath,
	std::size_t maximumCount)
{
	std::ifstream input(stlPath);
	if (!input)
		throw std::runtime_error("Unable to open STL fixture for randomized lookup benchmark.");

	std::vector<Triangle> triangles;
	triangles.reserve(std::min(maximumCount, std::size_t{ 16'384 }));
	std::string line;

	while (triangles.size() < maximumCount && std::getline(input >> std::ws, line))
	{
		if (line.starts_with("outer loop"))
		{
			Triangle triangle;
			ParseTriangle(input, triangle);
			triangle.Normalize();
			triangles.push_back(triangle);
		}
	}

	if (triangles.empty())
		throw std::runtime_error("STL fixture contains no ASCII triangle vertices.");

	return triangles;
}

void RunRandomizedLookupBenchmark(const char* name, const HashTable& table,
	const std::vector<Triangle>& queries, const std::vector<std::uint8_t>& expectedResults,
	std::size_t iterations)
{
	if (queries.empty() || queries.size() != expectedResults.size())
		throw std::invalid_argument("Randomized lookup benchmark requires matching non-empty queries and expectations.");

	for (std::size_t index = 0; index < queries.size(); ++index)
	{
		const bool expected = expectedResults[index] != 0;
		if (table.Lookup(queries[index]) != expected)
			throw std::runtime_error(std::string("Randomized lookup preflight mismatch: ") + name);
	}

	std::vector<std::size_t> order(queries.size());
	std::iota(order.begin(), order.end(), 0);
	std::mt19937 random(0x5EEDu);
	std::shuffle(order.begin(), order.end(), random);

	std::uint64_t expectedChecksum = 0;
	for (std::size_t index = 0; index < iterations; ++index)
		expectedChecksum += expectedResults[order[index % order.size()]];

	std::uint64_t checksum = 0;
	const auto start = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
		checksum += table.Lookup(queries[order[index % order.size()]]) ? 1 : 0;
	const auto end = Clock::now();

	const double elapsedNanoseconds = std::chrono::duration_cast<Duration>(end - start).count();
	const double nsPerLookup = elapsedNanoseconds / static_cast<double>(iterations);
	if (checksum != expectedChecksum)
		throw std::runtime_error(std::string("Randomized lookup checksum mismatch: ") + name);

	std::cout << std::left << std::setw(34) << name
		<< std::right << " queries=" << queries.size()
		<< " time=" << std::fixed << std::setprecision(3) << nsPerLookup << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / nsPerLookup << " ops/sec\n";
}

void RunNegativeScientificLookupBenchmarks(std::size_t iterations)
{
	TemporaryStlFile file(
		"solid negative_scientific\n"
		" outer loop\n"
		"  vertex -1.000000e+00 -2.000000e+00 -3.000000e+00\n"
		"  vertex -1.500000e+00 -2.000000e+00 -3.000000e+00\n"
		"  vertex -1.000000e+00 -2.500000e+00 -3.000000e+00\n"
		" endloop\n"
		"endsolid negative_scientific\n");
	HashTable table(4'096);
	table.Build(file.path().string());

	const Triangle negativeHit = BuildTriangle(
		-1.0, -2.0, -3.0,
		-1.5, -2.0, -3.0,
		-1.0, -2.5, -3.0);
	const Triangle negativeSameCellHit = BuildTriangle(
		-1.0000001, -2.0000001, -3.0000001,
		-1.5000001, -2.0000001, -3.0000001,
		-1.0000001, -2.5000001, -3.0000001);
	const std::array<Triangle, 3> negativeAdjacentCellMisses = {{
		BuildTriangle(-1.0000006, -2.0, -3.0, -1.5, -2.0, -3.0, -1.0, -2.5, -3.0),
		BuildTriangle(-1.0, -2.0000006, -3.0, -1.5, -2.0, -3.0, -1.0, -2.5, -3.0),
		BuildTriangle(-1.0, -2.0, -3.0000006, -1.5, -2.0, -3.0, -1.0, -2.5, -3.0)
	}};

	std::cout << "\nNegative scientific-notation lookup validation (" << iterations << " iterations)\n";
	RunLookupBenchmark("lookup-negative-scientific-hit", table, negativeHit, iterations, true);
	RunLookupBenchmark("lookup-negative-same-cell-hit", table, negativeSameCellHit, iterations, true);
	RunLookupBenchmark("lookup-negative-adjacent-x-miss", table,
		negativeAdjacentCellMisses[0], iterations, false);
	RunLookupBenchmark("lookup-negative-adjacent-y-miss", table,
		negativeAdjacentCellMisses[1], iterations, false);
	RunLookupBenchmark("lookup-negative-adjacent-z-miss", table,
		negativeAdjacentCellMisses[2], iterations, false);
}

void RunInterleavedRecordLookupBenchmarks(std::size_t iterations)
{
	TemporaryStlFile file(
		"solid interleaved_records\n"
		" outer loop\n"
		"  vertex 0 0 0\n"
		"  facet normal 0 0 1\n"
		"  vertex 1 0 0\n"
		"  vertex 0 1 0\n"
		"  endloop\n"
		"endsolid interleaved_records\n");
	HashTable table(4'096);
	table.Build(file.path().string());

	const Triangle retained = BuildTriangle(0, 0, 0, 0, 0, 0, 0, 0, 0);
	const Triangle partial = BuildTriangle(0, 0, 0, 0, 0, 0, 1, 0, 0);
	const Triangle intended = BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0);
	const Triangle absent = BuildTriangle(5, 5, 5, 6, 5, 5, 5, 6, 5);
	std::cout << "\nInterleaved STL record current-behavior validation (" << iterations << " iterations)\n";
	// ParseTriangle stops at the interleaved record, so no vertex of this facet is read before it and
	// the facet is stored as three default origin vertices.
	RunLookupBenchmark("lookup-interleaved-parsed-hit", table, retained, iterations, true);
	RunLookupBenchmark("lookup-interleaved-partial-miss", table, partial, iterations, false);
	RunLookupBenchmark("lookup-interleaved-intended-miss", table, intended, iterations, false);
	RunLookupBenchmark("lookup-interleaved-record-miss", table, absent, iterations, false);

	TemporaryStlFile incompleteThenValid(
		"solid incomplete_then_valid\n"
		" outer loop\n  vertex 20 20 20\n  vertex 21 20 20\n endloop\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n"
		"endsolid incomplete_then_valid\n");
	HashTable recoveryTable(4'096);
	recoveryTable.Build(incompleteThenValid.path().string());
	const Triangle followingFacet = BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0);
	const Triangle phantomFacet = BuildTriangle(0, 0, 0, 20, 20, 20, 21, 20, 20);
	std::cout << "\nIncomplete-facet recovery validation (" << iterations << " iterations)\n";
	RunLookupBenchmark("lookup-after-incomplete-facet-hit", recoveryTable,
		followingFacet, iterations, true);
	// KNOWN DEFECT (characterization): the incomplete facet is stored with a default vertex.
	RunLookupBenchmark("lookup-incomplete-facet-phantom-hit", recoveryTable,
		phantomFacet, iterations, true);

	TemporaryStlFile missingEndloop(
		"solid missing_endloop\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n"
		" outer loop\n  vertex 5 5 0\n  vertex 6 5 0\n  vertex 5 6 0\n endloop\n"
		"endsolid missing_endloop\n");
	HashTable swallowTable(4'096);
	swallowTable.Build(missingEndloop.path().string());
	std::cout << "\nMissing-endloop validation (" << iterations << " iterations)\n";
	RunLookupBenchmark("lookup-before-missing-endloop-hit", swallowTable,
		BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0), iterations, true);
	RunLookupBenchmark("lookup-swallowed-facet-miss", swallowTable,
		BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0), iterations, false);

	TemporaryStlFile emptyFacet("solid empty_facet\n outer loop\n endloop\nendsolid empty_facet\n");
	HashTable emptyFacetTable(4'096);
	emptyFacetTable.Build(emptyFacet.path().string());
	std::cout << "\nEmpty-facet validation (" << iterations << " iterations)\n";
	RunLookupBenchmark("lookup-empty-facet-origin-hit", emptyFacetTable, Triangle{}, iterations, true);
}

void RunRepeatedVertexLookupBenchmarks(std::size_t iterations)
{
	TemporaryStlFile file(
		"solid repeated_vertex\n"
		" outer loop\n"
		"  vertex 0 0 0\n"
		"  vertex 0 0 0\n"
		"  vertex 1 0 0\n"
		" endloop\n"
		"endsolid repeated_vertex\n");
	HashTable table(4'096);
	table.Build(file.path().string());

	const Triangle repeatedVertexHit = BuildTriangle(0, 0, 0, 0, 0, 0, 1, 0, 0);
	const Triangle sameCellHit = BuildTriangle(1, 0, 0, 0.0000001, 0, 0, 0, 0, 0);
	const Triangle missing = BuildTriangle(0, 0, 0, 0, 0, 0, 2, 0, 0);
	std::cout << "\nRepeated-vertex triangle lookup validation (" << iterations << " iterations)\n";
	RunLookupBenchmark("lookup-repeated-vertex-hit", table,
		repeatedVertexHit, iterations, true);
	RunLookupBenchmark("lookup-repeated-vertex-same-cell-hit", table,
		sameCellHit, iterations, true);
	RunLookupBenchmark("lookup-repeated-vertex-miss", table, missing, iterations, false);
}

void RunCollisionLookupBenchmarks(std::size_t iterations)
{
	TemporaryStlFile file(
		"solid collision\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n"
		" outer loop\n  vertex 5 5 0\n  vertex 6 5 0\n  vertex 5 6 0\n endloop\n"
		"endsolid collision\n");
	HashTable table(1);
	table.Build(file.path().string());

	const Triangle originTriangle = BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0);
	const Triangle offsetTriangle = BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0);
	std::cout << "\nDirect-map collision lookup validation (" << iterations << " iterations)\n";
	RunLookupBenchmark("lookup-one-bucket-primary-hit", table, originTriangle, iterations, true);
	RunLookupBenchmark("lookup-one-bucket-displaced-miss", table, offsetTriangle, iterations, false);

	TemporaryStlFile reversedFile(
		"solid reversed_collision\n"
		" outer loop\n  vertex 5 5 0\n  vertex 6 5 0\n  vertex 5 6 0\n endloop\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n"
		"endsolid reversed_collision\n");
	HashTable reversedTable(1);
	reversedTable.Build(reversedFile.path().string());
	RunLookupBenchmark("lookup-one-bucket-reversed-primary-hit", reversedTable,
		offsetTriangle, iterations, true);
	RunLookupBenchmark("lookup-one-bucket-reversed-displaced-miss", reversedTable,
		originTriangle, iterations, false);
}

int RunLookupBenchmarks(const BenchmarkOptions& options)
{
	RunNegativeScientificLookupBenchmarks(options.lookupIterations);
	RunInterleavedRecordLookupBenchmarks(options.lookupIterations);
	RunRepeatedVertexLookupBenchmarks(options.lookupIterations);
	RunCollisionLookupBenchmarks(options.lookupIterations);

	HashTable table(TABLE_SIZE);
	table.Build(options.stlPath.string());

	const std::vector<Triangle> firstTriangle = LoadLookupTriangles(options.stlPath, 1);
	const Triangle known = firstTriangle.front();
	if (!table.Lookup(known))
		throw std::runtime_error("The first STL facet was not available for lookup benchmarking.");

	Triangle reordered{ known[2], known[1], known[0] };
	reordered.Normalize();

	const auto coordinateVariant = [](double value, bool sameCell) {
		const std::int64_t originalCell = Quantize(value, EPSILON);
		const std::array<double, 12> offsets{
			0.1, -0.1, 0.2, -0.2, 0.4, -0.4,
			0.6, -0.6, 1.1, -1.1, 2.1, -2.1 };
		for (const double offset : offsets) {
			const double candidate = value + offset * EPSILON;
			if (candidate != value &&
				((Quantize(candidate, EPSILON) == originalCell) == sameCell))
				return candidate;
		}
		if (sameCell)
			return value;
		throw std::runtime_error("Unable to construct an adjacent-cell benchmark coordinate.");
	};

	Triangle withinCell = known;
	withinCell[2].z = coordinateVariant(withinCell[2].z, true);
	withinCell.Normalize();
	Triangle adjacentCell = known;
	adjacentCell[2].x = coordinateVariant(adjacentCell[2].x, false);
	adjacentCell.Normalize();

	Triangle missing;
	bool foundMissing = false;
	for (std::uint32_t attempt = 0; attempt <= TABLE_SIZE; ++attempt) {
		const double offset = 10.0 + static_cast<double>(attempt);
		missing = BuildTriangle(offset, offset, offset,
			offset + 0.1, offset, offset,
			offset, offset + 0.1, offset);
		if (!table.Lookup(missing)) {
			foundMissing = true;
			break;
		}
	}
	if (!foundMissing)
		throw std::runtime_error("Unable to construct an absent-triangle benchmark query.");
	if (!table.Lookup(known) || !table.Lookup(reordered) || table.Lookup(missing))
		throw std::runtime_error("Mixed lookup benchmark preflight mismatch.");

	std::cout << "\nLookup (" << options.lookupIterations << " iterations)\n";
	RunLookupBenchmark("lookup-known", table, known, options.lookupIterations, true);
	RunLookupBenchmark("lookup-reordered-normalized", table, reordered, options.lookupIterations, true);
	RunLookupBenchmark("lookup-same-quantized-cell-hit", table, withinCell,
		options.lookupIterations, true);
	RunLookupBenchmark("lookup-adjacent-quantized-cell-miss", table, adjacentCell,
		options.lookupIterations, false);
	RunLookupBenchmark("lookup-missing", table, missing, options.lookupIterations, false);

	for (const uint32_t tableSize : { 250'000u, 1'000'000u, 4'000'000u })
	{
		HashTable sizedTable(tableSize);
		sizedTable.Build(options.stlPath.string());
		const std::string knownName = "lookup-known-table-" +
			(tableSize >= 1'000'000
				? std::to_string(tableSize / 1'000'000) + "m"
				: std::to_string(tableSize / 1'000) + "k");
		RunLookupBenchmark(knownName.c_str(), sizedTable, known,
			options.lookupIterations, true);
	}

	std::uint64_t checksum = 0;
	const auto start = Clock::now();
	for (std::size_t index = 0; index < options.lookupIterations; ++index)
	{
		if (index % 3 == 0)
			checksum += table.Lookup(known) ? 1 : 0;
		else if (index % 3 == 1)
			checksum += table.Lookup(reordered) ? 1 : 0;
		else
			checksum += table.Lookup(missing) ? 1 : 0;
	}
	const auto end = Clock::now();

	const double elapsedNanoseconds = std::chrono::duration_cast<Duration>(end - start).count();
	const double nsPerLookup = elapsedNanoseconds / static_cast<double>(options.lookupIterations);
	const std::uint64_t expectedKnownAndReordered =
		options.lookupIterations - options.lookupIterations / 3;

	std::cout << std::left << std::setw(34) << "lookup-mixed-2hit-1miss"
		<< std::right << " time=" << std::fixed << std::setprecision(3)
		<< nsPerLookup << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / nsPerLookup << " ops/sec\n";

	if (checksum != expectedKnownAndReordered)
		throw std::runtime_error("Mixed lookup benchmark checksum mismatch.");

	const auto lookupTriangles = LoadLookupTriangles(options.stlPath, 16'384);
	const auto allTriangles = LoadLookupTriangles(options.stlPath,
		std::numeric_limits<std::size_t>::max());
	std::unordered_map<std::uint32_t, Triangle> referenceSlots;
	for (const Triangle& sourceTriangle : allTriangles)
		referenceSlots.try_emplace(HashTriangle(sourceTriangle[0], sourceTriangle[1],
				 sourceTriangle[2], TABLE_SIZE, EPSILON, true), sourceTriangle);

	for (const std::size_t requestedSize : { 64u, 1'024u, 16'384u })
	{
		const std::size_t queryCount = std::min(requestedSize, lookupTriangles.size());
		const std::vector<Triangle> queries(
			lookupTriangles.begin(), lookupTriangles.begin() + queryCount);
		std::vector<std::uint8_t> expectedResults;
		expectedResults.reserve(queryCount);
		for (const Triangle& query : queries)
		{
			const auto found = referenceSlots.find(HashTriangle(query[0], query[1],
				query[2], TABLE_SIZE, EPSILON, true));
			expectedResults.push_back(found != referenceSlots.end() && found->second == query);
		}

		const std::string name = "lookup-random-" + std::to_string(queryCount);
		RunRandomizedLookupBenchmark(name.c_str(), table, queries, expectedResults,
			options.lookupIterations);
	}

	return 0;
}

void RunHashBenchmarks(std::size_t iterations)
{
	const Point3 a{ 1.25, -2.5, 3.75 };
	const Point3 b{ -4.0, 5.0, 6.0 };
	const Point3 c{ 7.0, 8.0, -9.0 };
	constexpr std::uint64_t expectedPointHash = 5'797'839'087'491'914'956ULL;
	constexpr std::uint32_t expectedOrderIndependentHash = 340'200u;
	constexpr std::uint32_t expectedWindingSensitiveHash = 430'691u;
	if (HashPoint(a, 1e-6) != expectedPointHash ||
		HashTriangle(a, b, c, TABLE_SIZE, 1e-6, true) != expectedOrderIndependentHash ||
		HashTriangle(a, b, c, TABLE_SIZE, 1e-6, false) != expectedWindingSensitiveHash)
	{
		throw std::runtime_error("Hash benchmark reference-vector validation failed.");
	}

	std::cout << "\nHash microbenchmark (" << iterations << " iterations)\n";

	std::uint64_t orderIndependentChecksum = 0;
	const auto orderIndependentStart = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
	{
		const Point3 variedA{ a.x + static_cast<double>(index % 1'000) * 1e-6, a.y, a.z };
		orderIndependentChecksum += HashTriangle(variedA, b, c, TABLE_SIZE, 1e-6, true);
	}
	const auto orderIndependentEnd = Clock::now();
	const double orderIndependentNs = std::chrono::duration_cast<Duration>(
		orderIndependentEnd - orderIndependentStart).count() / static_cast<double>(iterations);

	std::cout << std::left << std::setw(34) << "hashTriangle-order-independent"
		<< std::right << std::fixed << std::setprecision(3)
		<< " time=" << orderIndependentNs << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / orderIndependentNs << " hashes/sec"
		<< " checksum=" << orderIndependentChecksum << '\n';

	constexpr double customTolerance = 1e-2;
	const Point3 customA{ 1.001, -2.001, 3.001 };
	const Point3 customB{ 4.001, 5.001, -6.001 };
	const Point3 customC{ -7.001, 8.001, 9.001 };
	const Point3 sameCellA{ 1.002, -2.002, 3.002 };
	const Point3 sameCellB{ 4.002, 5.002, -6.002 };
	const Point3 sameCellC{ -7.002, 8.002, 9.002 };
	const std::uint32_t expectedCustomHash = HashTriangle(
		customA, customB, customC, TABLE_SIZE, customTolerance, true);
	if (expectedCustomHash != HashTriangle(customB, customC, customA,
		TABLE_SIZE, customTolerance, true) ||
		expectedCustomHash != HashTriangle(sameCellA, sameCellB, sameCellC,
			TABLE_SIZE, customTolerance, true))
	{
		throw std::runtime_error("Custom-tolerance triangle hash benchmark validation failed.");
	}

	std::uint64_t cycleChecksum = 0;
	for (std::size_t index = 0; index < 1'000; ++index)
	{
		const double offset = static_cast<double>(index) * 1e-5;
		const Point3 variedA{ customA.x + offset, customA.y, customA.z };
		cycleChecksum += HashTriangle(variedA, customB, customC,
			TABLE_SIZE, customTolerance, true);
	}
	std::uint64_t expectedCustomToleranceChecksum =
		cycleChecksum * (iterations / 1'000);
	for (std::size_t index = 0; index < iterations % 1'000; ++index)
	{
		const double offset = static_cast<double>(index) * 1e-5;
		const Point3 variedA{ customA.x + offset, customA.y, customA.z };
		expectedCustomToleranceChecksum += HashTriangle(variedA, customB, customC,
			TABLE_SIZE, customTolerance, true);
	}

	std::uint64_t customToleranceChecksum = 0;
	const auto customToleranceStart = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
	{
		const double offset = static_cast<double>(index % 1'000) * 1e-5;
		const Point3 variedA{ customA.x + offset, customA.y, customA.z };
		customToleranceChecksum += HashTriangle(variedA, customB, customC,
			TABLE_SIZE, customTolerance, true);
	}
	const auto customToleranceEnd = Clock::now();
	const double customToleranceNs = std::chrono::duration_cast<Duration>(
		customToleranceEnd - customToleranceStart).count() / static_cast<double>(iterations);
	if (customToleranceChecksum != expectedCustomToleranceChecksum)
		throw std::runtime_error("Custom-tolerance triangle hash benchmark checksum mismatch.");

	std::cout << std::left << std::setw(34) << "hashTriangle-custom-tolerance"
		<< std::right << std::fixed << std::setprecision(3)
		<< " time=" << customToleranceNs << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / customToleranceNs << " hashes/sec"
		<< " checksum=" << customToleranceChecksum << '\n';

	std::uint64_t windingSensitiveChecksum = 0;
	const auto windingSensitiveStart = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
	{
		const Point3 variedA{ a.x + static_cast<double>(index % 1'000) * 1e-6, a.y, a.z };
		windingSensitiveChecksum += HashTriangle(variedA, b, c, TABLE_SIZE, 1e-6, false);
	}
	const auto windingSensitiveEnd = Clock::now();
	const double windingSensitiveNs = std::chrono::duration_cast<Duration>(
		windingSensitiveEnd - windingSensitiveStart).count() / static_cast<double>(iterations);

	std::cout << std::left << std::setw(34) << "hashTriangle-winding-sensitive"
		<< std::right << std::fixed << std::setprecision(3)
		<< " time=" << windingSensitiveNs << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / windingSensitiveNs << " hashes/sec"
		<< " checksum=" << windingSensitiveChecksum << '\n';

	std::uint64_t pointChecksum = 0;
	const auto pointStart = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
	{
		const Point3 variedPoint{ a.x + static_cast<double>(index % 1'000) * 1e-6, a.y, a.z };
		pointChecksum += HashPoint(variedPoint, 1e-6);
	}
	const auto pointEnd = Clock::now();
	const double pointNs = std::chrono::duration_cast<Duration>(
		pointEnd - pointStart).count() / static_cast<double>(iterations);

	std::uint64_t quantizeChecksum = 0;
	const auto quantizeStart = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
		quantizeChecksum += static_cast<std::uint64_t>(Quantize(a.x + static_cast<double>(index % 1'000) * 1e-6, 1e-6));
	const auto quantizeEnd = Clock::now();
	const double quantizeNs = std::chrono::duration_cast<Duration>(
		quantizeEnd - quantizeStart).count() / static_cast<double>(iterations);

	std::cout << std::left << std::setw(34) << "quantize"
		<< std::right << std::fixed << std::setprecision(3)
		<< " time=" << quantizeNs << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / quantizeNs << " quantizes/sec"
		<< " checksum=" << quantizeChecksum << '\n';

	std::cout << std::left << std::setw(34) << "hashPoint"
		<< std::right << std::fixed << std::setprecision(3)
		<< " time=" << pointNs << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / pointNs << " hashes/sec"
		<< " checksum=" << pointChecksum << '\n';

	const std::uint32_t permutationExpected = HashTriangle(a, b, c, TABLE_SIZE, 1e-6, true);
	if (permutationExpected != HashTriangle(a, c, b, TABLE_SIZE, 1e-6, true) ||
		permutationExpected != HashTriangle(b, a, c, TABLE_SIZE, 1e-6, true) ||
		permutationExpected != HashTriangle(b, c, a, TABLE_SIZE, 1e-6, true) ||
		permutationExpected != HashTriangle(c, a, b, TABLE_SIZE, 1e-6, true) ||
		permutationExpected != HashTriangle(c, b, a, TABLE_SIZE, 1e-6, true))
	{
		throw std::runtime_error("Triangle hash permutation benchmark validation failed.");
	}

	std::uint64_t permutationChecksum = 0;
	const auto permutationStart = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
	{
		const Point3 variedA{ a.x + static_cast<double>(index % 1'000) * 1e-6, a.y, a.z };
		permutationChecksum += HashTriangle(variedA, b, c, TABLE_SIZE, 1e-6, true);
		permutationChecksum += HashTriangle(variedA, c, b, TABLE_SIZE, 1e-6, true);
		permutationChecksum += HashTriangle(b, variedA, c, TABLE_SIZE, 1e-6, true);
		permutationChecksum += HashTriangle(b, c, variedA, TABLE_SIZE, 1e-6, true);
		permutationChecksum += HashTriangle(c, variedA, b, TABLE_SIZE, 1e-6, true);
		permutationChecksum += HashTriangle(c, b, variedA, TABLE_SIZE, 1e-6, true);
	}
	const auto permutationEnd = Clock::now();
	const double permutationNs = std::chrono::duration_cast<Duration>(
		permutationEnd - permutationStart).count() /
		(static_cast<double>(iterations) * 6.0);

	std::cout << std::left << std::setw(34) << "hashTriangle-six-permutations"
		<< std::right << std::fixed << std::setprecision(3)
		<< " time=" << permutationNs << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / permutationNs << " hashes/sec"
		<< " checksum=" << permutationChecksum << '\n';

	std::uint64_t mixerChecksum = 0;
	const auto mixerStart = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
		mixerChecksum += Mix64(static_cast<std::uint64_t>(index));
	const auto mixerEnd = Clock::now();
	const double mixerNs = std::chrono::duration_cast<Duration>(
		mixerEnd - mixerStart).count() / static_cast<double>(iterations);

	std::cout << std::left << std::setw(34) << "mix64"
		<< std::right << std::fixed << std::setprecision(3)
		<< " time=" << mixerNs << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / mixerNs << " mixes/sec"
		<< " checksum=" << mixerChecksum << '\n';

	TemporaryStlFile parserStl(
		"vertex 1.25 -2.5 3.75\n"
		"vertex -1.25e-2 2.5e+1 3.75e0\n"
		"vertex -1.000000e+00 -2.500000e-01 3.750000e+00\n");
	std::ifstream parserInput(parserStl.path());
	Triangle parsedTriangle;
	ParseTriangle(parserInput, parsedTriangle);
	const auto hasExpectedParsedTriangle = [](const Triangle& triangle)
	{
		return triangle[0].x == -1.0 && triangle[0].y == -0.25 &&
			triangle[0].z == 3.75 && triangle[1].x == -0.0125 &&
			triangle[1].y == 25.0 && triangle[1].z == 3.75 &&
			triangle[2].x == 1.25 && triangle[2].y == -2.5 &&
			triangle[2].z == 3.75;
	};
	if (!hasExpectedParsedTriangle(parsedTriangle))
		throw std::runtime_error("ParseTriangle benchmark validation failed.");

	std::uint64_t parserChecksum = 0;
	Triangle measuredTriangle;
	const auto parserStart = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
	{
		parserInput.clear();
		parserInput.seekg(0);
		ParseTriangle(parserInput, measuredTriangle);
		parserChecksum += HashPoint(measuredTriangle[0], EPSILON);
	}
	const auto parserEnd = Clock::now();
	const std::uint64_t expectedParserChecksum =
		static_cast<std::uint64_t>(HashPoint(parsedTriangle[0], EPSILON)) * iterations;
	if (parserChecksum != expectedParserChecksum ||
		!hasExpectedParsedTriangle(measuredTriangle))
	{
		throw std::runtime_error("ParseTriangle benchmark result mismatch.");
	}

	const double parserNs = std::chrono::duration_cast<Duration>(
		parserEnd - parserStart).count() / static_cast<double>(iterations);

	std::cout << std::left << std::setw(34) << "ParseTriangle-stream-parser"
		<< std::right << std::fixed << std::setprecision(3)
		<< " time=" << parserNs << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / parserNs << " triangles/sec"
		<< " checksum=" << parserChecksum << '\n';
}

void ValidateHashDistribution()
{
	constexpr std::uint32_t bucketCount = 4096;
	constexpr std::size_t sampleCount = 65'536;

	const auto validate = [](const char* name, const auto& bucketFor)
	{
		std::vector<std::uint32_t> occupancy(bucketCount, 0);
		for (std::size_t index = 0; index < sampleCount; ++index)
			++occupancy[bucketFor(index)];

		const auto emptyBuckets = std::count(occupancy.begin(), occupancy.end(), 0u);
		const auto maximumOccupancy = *std::max_element(occupancy.begin(), occupancy.end());
		if (emptyBuckets != 0 || maximumOccupancy > 64)
			throw std::runtime_error(std::string("Hash distribution validation failed: ") + name);
	};

	validate("hashPoint", [](std::size_t index)
	{
		const double coordinate = static_cast<double>(index % 1'000'000) * 1e-6;
		const Point3 point{ coordinate, -coordinate * 0.75, coordinate * 1.25 };
		return static_cast<std::size_t>(HashPoint(point, 1e-6) % bucketCount);
	});
	validate("hashTriangle", [](std::size_t index)
	{
		const double coordinate = static_cast<double>(index % 1'000'000) * 1e-6;
		const Point3 a{ coordinate, coordinate * 0.25, -coordinate * 0.5 };
		const Point3 b{ coordinate + 1.0, -coordinate * 0.75, coordinate * 1.25 };
		const Point3 c{ -coordinate, coordinate * 0.5, coordinate + 2.0 };
		return static_cast<std::size_t>(HashTriangle(a, b, c, bucketCount));
	});
}

void RunTriangleHashDistributionBenchmark(std::size_t iterations)
{
	ValidateHashDistribution();
	constexpr std::uint32_t distributionBucketCount = 4096;
	std::vector<std::uint32_t> occupancy(distributionBucketCount, 0);

	std::uint64_t checksum = 0;
	const auto start = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
	{
		const double coordinate = static_cast<double>(index % 1'000'000) * 1e-6;
		const Point3 a{ coordinate, coordinate * 0.25, -coordinate * 0.5 };
		const Point3 b{ coordinate + 1.0, -coordinate * 0.75, coordinate * 1.25 };
		const Point3 c{ -coordinate, coordinate * 0.5, coordinate + 2.0 };
		const std::uint32_t bucket = HashTriangle(a, b, c, distributionBucketCount) % distributionBucketCount;
		++occupancy[bucket];
		checksum += bucket;
	}
	const auto end = Clock::now();

	std::uint32_t emptyBuckets = 0;
	std::uint32_t maximumOccupancy = 0;
	for (const std::uint32_t count : occupancy)
	{
		emptyBuckets += count == 0 ? 1u : 0u;
		maximumOccupancy = std::max(maximumOccupancy, count);
	}

	const double elapsedNanoseconds = std::chrono::duration_cast<Duration>(end - start).count();
	const double nsPerHash = elapsedNanoseconds / static_cast<double>(iterations);

	std::cout << "\nTriangle hash distribution (" << iterations << " 4096-bucket samples)\n";
	std::cout << std::left << std::setw(34) << "hashTriangle-distribution"
		<< std::right << std::fixed << std::setprecision(3)
		<< " time=" << nsPerHash << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / nsPerHash << " hashes/sec"
		<< " empty=" << emptyBuckets
		<< " max-occupancy=" << maximumOccupancy
		<< " checksum=" << checksum << '\n';
}

void RunHashDistributionBenchmark(std::size_t iterations)
{
	constexpr std::uint32_t distributionBucketCount = 4096;
	std::vector<std::uint32_t> occupancy(distributionBucketCount, 0);

	std::uint64_t checksum = 0;
	const auto start = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
	{
		const double coordinate = static_cast<double>(index % 1'000'000) * 1e-6;
		const Point3 point{
			coordinate,
			-coordinate * 0.75,
			coordinate * 1.25 };
		const std::uint32_t bucket = HashPoint(point, 1e-6) % distributionBucketCount;
		++occupancy[bucket];
		checksum += bucket;
	}
	const auto end = Clock::now();

	std::uint32_t emptyBuckets = 0;
	std::uint32_t maximumOccupancy = 0;
	for (const std::uint32_t count : occupancy)
	{
		emptyBuckets += count == 0 ? 1u : 0u;
		maximumOccupancy = std::max(maximumOccupancy, count);
	}

	const double elapsedNanoseconds = std::chrono::duration_cast<Duration>(end - start).count();
	const double nsPerHash = elapsedNanoseconds / static_cast<double>(iterations);

	std::cout << "\nHash distribution (" << iterations << " 4096-bucket samples)\n";
	std::cout << std::left << std::setw(34) << "hashPoint-distribution"
		<< std::right << std::fixed << std::setprecision(3)
		<< " time=" << nsPerHash << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / nsPerHash << " hashes/sec"
		<< " empty=" << emptyBuckets
		<< " max-occupancy=" << maximumOccupancy
		<< " checksum=" << checksum << '\n';
}

void RunToleranceAndNormalizationBenchmarks(std::size_t iterations)
{
	if (Quantize(-0.0, 1e-6) != 0 || Quantize(-1e-6, 1e-6) != -1 ||
		Quantize(1e-6, 1e-6) != 1)
	{
		throw std::runtime_error("Tolerance boundary benchmark validation failed.");
	}

	std::uint64_t toleranceChecksum = 0;
	const auto toleranceStart = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
	{
		const double coordinate = static_cast<double>(index % 10'000) * 1e-6;
		const Point3 point{ coordinate, -coordinate * 2.0, coordinate * 3.0 };
		toleranceChecksum += HashPoint(point, 1e-6);
		toleranceChecksum += HashPoint(point, 1e-3);
	}
	const auto toleranceEnd = Clock::now();
	const double toleranceNs = std::chrono::duration_cast<Duration>(
		toleranceEnd - toleranceStart).count() /
		(static_cast<double>(iterations) * 2.0);

	std::cout << "\nTolerance and normalization microbenchmarks (" << iterations << " iterations)\n";
	std::cout << std::left << std::setw(34) << "hashPoint-two-tolerances"
		<< std::right << std::fixed << std::setprecision(3)
		<< " time=" << toleranceNs << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / toleranceNs << " hashes/sec"
		<< " checksum=" << toleranceChecksum << '\n';

	const Point3 higherXLowerY{ 1.0 + EPSILON * 0.25, 1.0, 3.0 };
	const Point3 lowerXHigherY{ 1.0, 2.0, 3.0 };
	std::uint64_t orderingChecksum = 0;
	const auto orderingStart = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
		orderingChecksum += higherXLowerY < lowerXHigherY ? 1u : 0u;
	const auto orderingEnd = Clock::now();
	const double orderingNs = std::chrono::duration_cast<Duration>(
		orderingEnd - orderingStart).count() / static_cast<double>(iterations);
	if (orderingChecksum != iterations)
		throw std::runtime_error("Tolerance-aware point ordering benchmark result mismatch.");

	std::cout << std::left << std::setw(34) << "Point3-tolerance-ordering"
		<< std::right << std::fixed << std::setprecision(3)
		<< " time=" << orderingNs << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / orderingNs << " comparisons/sec"
		<< " checksum=" << orderingChecksum << '\n';

	std::uint64_t normalizationChecksum = 0;
	const auto normalizationStart = Clock::now();
	for (std::size_t index = 0; index < iterations; ++index)
	{
		Triangle triangle{
			Point3{ static_cast<double>(index % 17), 4.0, -2.0 },
			Point3{ -1.0, static_cast<double>(index % 11), 8.0 },
			Point3{ 2.0, -3.0, static_cast<double>(index % 19) }
		};
		triangle.Normalize();
		normalizationChecksum += Mix64(static_cast<std::uint64_t>(triangle[0].x)
			^ static_cast<std::uint64_t>(triangle[2].z));
	}
	const auto normalizationEnd = Clock::now();
	const double normalizationNs = std::chrono::duration_cast<Duration>(
		normalizationEnd - normalizationStart).count() /
		static_cast<double>(iterations);

	std::cout << std::left << std::setw(34) << "triangle-explicit-normalization"
		<< std::right << std::fixed << std::setprecision(3)
		<< " time=" << normalizationNs << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / normalizationNs << " triangles/sec"
		<< " checksum=" << normalizationChecksum << '\n';
}

bool ExactlyEqual(const Triangle& left, const Triangle& right)
{
	for (std::size_t index = 0; index < left.size(); ++index)
	{
		if (left[index].x != right[index].x || left[index].y != right[index].y ||
			left[index].z != right[index].z)
			return false;
	}
	return true;
}

void RunInPlaceNormalizationWorkload(std::size_t iterations)
{
	const Point3 a{ 1.0, 3.0, 5.0 };
	const Point3 b{ 2.0, 2.0, 4.0 };
	const Point3 c{ 3.0, 1.0, 6.0 };
	const Point3 tiedX{ 1.0 + EPSILON * 0.25, 2.0, 0.0 };
	const std::array<Triangle, 8> inputs{{
		Triangle{ a, b, c }, Triangle{ a, c, b }, Triangle{ b, a, c },
		Triangle{ b, c, a }, Triangle{ c, a, b }, Triangle{ c, b, a },
		Triangle{ c, a, a }, Triangle{ a, tiedX, c }
	}};
	const std::array<Triangle, 3> expected{{
		Triangle{ a, b, c }, Triangle{ a, a, c }, Triangle{ tiedX, a, c }
	}};
	std::array<Triangle, 1024> results;
	Duration elapsed{};

	for (std::size_t offset = 0; offset < iterations;)
	{
		const std::size_t count = std::min(results.size(), iterations - offset);
		for (std::size_t i = 0; i < count; ++i)
			results[i] = inputs[(offset + i) % inputs.size()];

		const auto start = Clock::now();
		for (std::size_t i = 0; i < count; ++i)
			results[i].Normalize();
		elapsed += Clock::now() - start;

		for (std::size_t i = 0; i < count; ++i)
		{
			const std::size_t input = (offset + i) % inputs.size();
			const std::size_t expectedIndex = input < 6 ? 0 : input - 5;
			if (!ExactlyEqual(results[i], expected[expectedIndex]))
				throw std::runtime_error("In-place normalization workload result mismatch at input " +
					std::to_string(input));
		}
		offset += count;
	}

	std::cout << "\nIn-place normalization workload (six permutations, repeated vertex, tolerance tie)\n";
	std::cout << "normalize-in-place-batch time=" << std::fixed << std::setprecision(3)
		<< elapsed.count() / static_cast<double>(iterations) << " ns/op validated="
		<< iterations << '\n';
}

void RunConsecutiveParserWorkload(const char* name, bool longRecords, std::size_t runs)
{
	constexpr std::size_t triangleCount = 128;
	const Triangle first{ Point3{ -1.0, 2.0, 3.0 }, Point3{ 0.0, 1.0, 2.0 },
		Point3{ 3.0, 4.0, 5.0 } };
	const Triangle second{ Point3{ -4.0, -3.0, -2.0 }, Point3{ 1.0, 2.0, 3.0 },
		Point3{ 5.0, 6.0, 7.0 } };
	// Each facet's vertex run must be closed by a non-vertex record (endloop); ParseTriangle consumes it.
	const std::string firstRecords = longRecords
		? "vertex 3.000000000000000000e+00 4.000000000000000000e+00 5.000000000000000000e+00\n"
		  "vertex -1.000000000000000000e+00 2.000000000000000000e+00 3.000000000000000000e+00\n"
		  "vertex 0.000000000000000000e+00 1.000000000000000000e+00 2.000000000000000000e+00\n"
		  "endloop\n"
		: "vertex 3 4 5\nvertex -1 2 3\nvertex 0 1 2\nendloop\n";
	const std::string secondRecords = longRecords
		? "vertex 5.000000000000000000e+00 6.000000000000000000e+00 7.000000000000000000e+00\n"
		  "vertex 1.000000000000000000e+00 2.000000000000000000e+00 3.000000000000000000e+00\n"
		  "vertex -4.000000000000000000e+00 -3.000000000000000000e+00 -2.000000000000000000e+00\n"
		  "endloop\n"
		: "vertex 5 6 7\nvertex 1 2 3\nvertex -4 -3 -2\nendloop\n";
	std::string contents;
	for (std::size_t i = 0; i < triangleCount; ++i)
		contents += i % 2 == 0 ? firstRecords : secondRecords;
	TemporaryStlFile file(contents);
	std::ifstream input(file.path());
	if (!input)
		throw std::runtime_error(std::string("Unable to open parser workload: ") + name);

	std::vector<Triangle> results(triangleCount);
	std::vector<double> samples;
	for (std::size_t run = 0; run < runs; ++run)
	{
		input.clear();
		input.seekg(0);
		if (!input)
			throw std::runtime_error(std::string("Unable to rewind parser workload: ") + name);
		const auto start = Clock::now();
		for (Triangle& triangle : results)
			ParseTriangle(input, triangle);
		const auto end = Clock::now();
		for (std::size_t i = 0; i < results.size(); ++i)
		{
			if (!ExactlyEqual(results[i], i % 2 == 0 ? first : second))
				throw std::runtime_error(std::string("Parser workload result mismatch: ") + name +
					" triangle " + std::to_string(i));
		}
		samples.push_back(std::chrono::duration_cast<Duration>(end - start).count() /
			static_cast<double>(triangleCount));
	}
	PrintSummary(name, Summarize(samples), " ns/triangle");
	std::cout << "  validated " << triangleCount << " consecutive triangles per run\n";
}

std::string FormatDouble(double value)
{
	std::array<char, 64> buffer{};
	const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
	return std::string(buffer.data(), result.ptr);
}

std::string FacetBlock(const Triangle& triangle)
{
	std::string block = "  facet normal 0 0 1\n    outer loop\n";
	for (const Point3& point : triangle)
		block += "      vertex " + FormatDouble(point.x) + " " + FormatDouble(point.y) +
			" " + FormatDouble(point.z) + "\n";
	return block + "    endloop\n  endfacet\n";
}

std::string BuildStl(const std::vector<Triangle>& triangles)
{
	std::string contents = "solid generated\n";
	for (const Triangle& triangle : triangles)
		contents += FacetBlock(triangle);
	return contents + "endsolid generated\n";
}

// Coordinates are multiples of 0.125, so they are exact and never near a quantization boundary.
std::vector<Triangle> RandomGridTriangles(std::size_t count, std::uint32_t seed)
{
	std::mt19937 random(seed);
	std::uniform_int_distribution<int> coordinate(-4000, 4000);
	std::vector<Triangle> triangles;
	triangles.reserve(count);
	for (std::size_t index = 0; index < count; ++index)
	{
		Triangle triangle;
		for (Point3& point : triangle)
			point = Point3{ coordinate(random) * 0.125, coordinate(random) * 0.125,
				coordinate(random) * 0.125 };
		triangle.Normalize();
		triangles.push_back(triangle);
	}
	return triangles;
}

// Line-based reference parser that deliberately shares no code with ParseTriangle.
std::vector<Triangle> ParseFacetsIndependently(const std::filesystem::path& path)
{
	std::ifstream input(path);
	if (!input)
		throw std::runtime_error("Unable to open STL file for independent parsing.");

	std::vector<Triangle> facets;
	std::vector<Point3> pending;
	std::string line;
	while (std::getline(input, line))
	{
		const std::size_t first = line.find_first_not_of(" \t");
		if (first == std::string::npos || line.compare(first, 6, "vertex") != 0)
			continue;

		char* cursor = nullptr;
		const char* text = line.c_str() + first + 6;
		Point3 point;
		point.x = std::strtod(text, &cursor);
		point.y = std::strtod(cursor, &cursor);
		point.z = std::strtod(cursor, &cursor);
		pending.push_back(point);
		if (pending.size() == static_cast<std::size_t>(TRIANGLE_VERTEX_COUNT))
		{
			Triangle facet{ pending[0], pending[1], pending[2] };
			facet.Normalize();
			facets.push_back(facet);
			pending.clear();
		}
	}
	return facets;
}

using ReferenceSlots = std::unordered_map<std::uint32_t, Triangle>;

ReferenceSlots BuildReferenceSlots(const std::vector<Triangle>& triangles, std::uint32_t tableSize)
{
	ReferenceSlots slots;
	for (const Triangle& triangle : triangles)
		slots.try_emplace(HashTriangle(triangle[0], triangle[1], triangle[2], tableSize, EPSILON, true),
			triangle);
	return slots;
}

bool ReferenceContains(const ReferenceSlots& slots, const Triangle& triangle, std::uint32_t tableSize)
{
	const auto found = slots.find(
		HashTriangle(triangle[0], triangle[1], triangle[2], tableSize, EPSILON, true));
	return found != slots.end() && found->second == triangle;
}

std::size_t ValidateAgainstReference(const char* name, const HashTable& table,
	const ReferenceSlots& slots, std::uint32_t tableSize, const std::vector<Triangle>& probes)
{
	std::size_t hits = 0;
	for (const Triangle& probe : probes)
	{
		const bool expected = ReferenceContains(slots, probe, tableSize);
		if (table.Lookup(probe) != expected)
			throw std::runtime_error(std::string("Reference oracle mismatch: ") + name);
		hits += expected ? 1 : 0;
	}
	return hits;
}

void RunFixtureParserAndTableValidation(const BenchmarkOptions& options)
{
	const std::vector<Triangle> independent = ParseFacetsIndependently(options.stlPath);
	const std::vector<Triangle> viaParser = LoadLookupTriangles(options.stlPath,
		std::numeric_limits<std::size_t>::max());
	if (independent.size() != CountStlFacets(options.stlPath) || independent.size() != viaParser.size())
		throw std::runtime_error("Fixture facet count differs between independent parser and ParseTriangle.");
	for (std::size_t index = 0; index < independent.size(); ++index)
	{
		if (!ExactlyEqual(independent[index], viaParser[index]))
			throw std::runtime_error("Fixture facet " + std::to_string(index) +
				" differs between independent parser and ParseTriangle.");
	}

	HashTable table(TABLE_SIZE);
	table.Build(options.stlPath.string());
	const ReferenceSlots slots = BuildReferenceSlots(independent, TABLE_SIZE);
	const std::size_t hits = ValidateAgainstReference("fixture", table, slots, TABLE_SIZE, independent);

	std::cout << "\nFixture parser/oracle validation\n"
		<< "  facets=" << independent.size() << " occupied-slots=" << slots.size()
		<< " found=" << hits << " hit-rate=" << std::fixed << std::setprecision(2)
		<< 100.0 * static_cast<double>(hits) / static_cast<double>(independent.size()) << "%\n";
	if (hits != slots.size())
		throw std::runtime_error("Fixture hits differ from occupied slots.");
}

void RunSyntheticStlConstructionWorkload(std::size_t runs)
{
	constexpr std::size_t facetCount = 20'000;
	constexpr std::uint32_t tableSize = 250'000;
	const std::vector<Triangle> stored = RandomGridTriangles(facetCount, 0xC0FFEEu);
	const std::vector<Triangle> absent = RandomGridTriangles(facetCount, 0xBEEFu);
	TemporaryStlFile file(BuildStl(stored));
	const ReferenceSlots slots = BuildReferenceSlots(stored, tableSize);

	HashTable table(tableSize);
	std::vector<double> samples;
	std::size_t storedHits = 0;
	for (std::size_t run = 0; run < runs; ++run)
	{
		const auto start = Clock::now();
		table.Build(file.path().string());
		const auto end = Clock::now();
		samples.push_back(std::chrono::duration_cast<Duration>(end - start).count() / 1'000'000.0);

		storedHits = ValidateAgainstReference("synthetic-stored", table, slots, tableSize, stored);
		if (ValidateAgainstReference("synthetic-absent", table, slots, tableSize, absent) != 0)
			throw std::runtime_error("Synthetic absent triangle unexpectedly found.");
	}

	std::cout << "\nSynthetic STL construction (" << facetCount << " facets, table " << tableSize << ")\n";
	PrintSummary("construct-synthetic-20k", Summarize(samples), " ms",
		static_cast<double>(facetCount), true);
	std::cout << "  validated against oracle: occupied-slots=" << slots.size()
		<< " found=" << storedHits << '\n';
	if (storedHits < slots.size())
		throw std::runtime_error("Synthetic table lost an oracle-retained facet.");
}

void RunSyntheticCollisionLookupWorkload(std::size_t constructionRuns, std::size_t lookupIterations)
{
	constexpr std::uint32_t tableSize = 4'096;
	const std::vector<Triangle> stored = RandomGridTriangles(4'096, 0xC0A1E550u);
	const std::vector<Triangle> absent = RandomGridTriangles(4'096, 0xA11E55u);
	TemporaryStlFile file(BuildStl(stored));
	const ReferenceSlots slots = BuildReferenceSlots(stored, tableSize);

	HashTable table(tableSize);
	std::vector<double> constructionSamples;
	std::size_t storedHits = 0;
	for (std::size_t run = 0; run < constructionRuns; ++run)
	{
		const auto start = Clock::now();
		table.Build(file.path().string());
		const auto end = Clock::now();
		constructionSamples.push_back(std::chrono::duration_cast<Duration>(end - start).count() /
			1'000'000.0);

		storedHits = ValidateAgainstReference("synthetic-collision-stored", table,
			slots, tableSize, stored);
		if (ValidateAgainstReference("synthetic-collision-absent", table,
			slots, tableSize, absent) != 0)
			throw std::runtime_error("Synthetic collision workload unexpectedly found an absent triangle.");
	}

	std::cout << "\nSynthetic direct-map collision workload (4096 facets, table " << tableSize << ")\n";
	PrintSummary("construct-synthetic-collision-4k", Summarize(constructionSamples), " ms",
		static_cast<double>(stored.size()), true);

	std::uint64_t checksum = 0;
	const auto lookupStart = Clock::now();
	for (std::size_t index = 0; index < lookupIterations; ++index)
		checksum += table.Lookup(stored[index % stored.size()]) ? 1 : 0;
	const auto lookupEnd = Clock::now();
	const double nsPerLookup = std::chrono::duration_cast<Duration>(lookupEnd - lookupStart).count() /
		static_cast<double>(lookupIterations);

	std::uint64_t expectedChecksum = 0;
	for (std::size_t index = 0; index < lookupIterations; ++index)
		expectedChecksum += ReferenceContains(slots, stored[index % stored.size()], tableSize) ? 1 : 0;
	if (checksum != expectedChecksum)
		throw std::runtime_error("Synthetic collision lookup checksum mismatch.");

	std::cout << std::left << std::setw(34) << "lookup-synthetic-collision-4k"
		<< std::right << " hits=" << storedHits << "/" << stored.size()
		<< std::fixed << std::setprecision(3)
		<< " time=" << nsPerLookup << " ns/op"
		<< " throughput=" << std::setprecision(2)
		<< 1'000'000'000.0 / nsPerLookup << " ops/sec\n";
}

void RunFacetBlockParserWorkload(std::size_t runs)
{
	constexpr std::size_t facetCount = 256;
	const std::vector<Triangle> expected = RandomGridTriangles(facetCount, 0xFACEu);
	TemporaryStlFile file(BuildStl(expected));
	std::ifstream input(file.path());
	if (!input)
		throw std::runtime_error("Unable to open facet block parser workload.");

	std::vector<Triangle> parsed;
	parsed.reserve(facetCount);
	std::vector<double> samples;
	for (std::size_t run = 0; run < runs; ++run)
	{
		input.clear();
		input.seekg(0);
		parsed.clear();
		Triangle scratch;
		std::string line;

		const auto start = Clock::now();
		while (std::getline(input >> std::ws, line))
		{
			if (line.starts_with("outer loop"))
			{
				ParseTriangle(input, scratch);
				parsed.push_back(scratch);
			}
		}
		const auto end = Clock::now();

		if (parsed.size() != expected.size())
			throw std::runtime_error("Facet block parser workload facet count mismatch.");
		for (std::size_t index = 0; index < parsed.size(); ++index)
		{
			if (!ExactlyEqual(parsed[index], expected[index]))
				throw std::runtime_error("Facet block parser workload mismatch at facet " +
					std::to_string(index));
		}
		samples.push_back(std::chrono::duration_cast<Duration>(end - start).count() /
			static_cast<double>(facetCount));
	}

	std::cout << "\nFacet block parser workload (full facet/outer loop/endloop/endfacet blocks)\n";
	PrintSummary("parse-facet-blocks", Summarize(samples), " ns/triangle");
	std::cout << "  validated " << facetCount << " facets per run\n";
}

void PrintUsage(const char* executable)
{
	std::cout
		<< "Usage: " << executable
		<< " [stl-file] [construction-runs] [lookup-iterations]\n"
		<< "Defaults: wavy_surface_100000.stl, 5, 1000000\n";
}

} // namespace

int main(int argc, char* argv[])
{
	if (argc > 1 && (std::string_view(argv[1]) == "--help" || std::string_view(argv[1]) == "-h"))
	{
		PrintUsage(argv[0]);
		return EXIT_SUCCESS;
	}

	try
	{
		const BenchmarkOptions options = ParseOptions(argc, argv);

		std::cout << "Geometric Hash Table Benchmarks\n"
			<< "===============================\n"
			<< "Configuration: Release recommended\n"
			<< "Table size: " << TABLE_SIZE << " buckets\n"
			<< "Construction runs: " << options.constructionIterations << '\n';

		if (RunConstructionBenchmarks(options) != 0)
			return EXIT_FAILURE;
		RunInitializationBenchmarks(options);
		if (RunLookupBenchmarks(options) != 0)
			return EXIT_FAILURE;

		RunHashBenchmarks(options.lookupIterations);
		RunHashDistributionBenchmark(options.lookupIterations);
		RunTriangleHashDistributionBenchmark(options.lookupIterations);
		RunToleranceAndNormalizationBenchmarks(options.lookupIterations);
		RunInPlaceNormalizationWorkload(options.lookupIterations);
		std::cout << "\nConsecutive parser workloads\n";
		RunConsecutiveParserWorkload("parse-consecutive-short", false, options.constructionIterations);
		RunConsecutiveParserWorkload("parse-consecutive-long", true, options.constructionIterations);
		RunFacetBlockParserWorkload(options.constructionIterations);
		RunSyntheticStlConstructionWorkload(options.constructionIterations);
		RunSyntheticCollisionLookupWorkload(options.constructionIterations, options.lookupIterations);
		RunFixtureParserAndTableValidation(options);
		return EXIT_SUCCESS;
	}
	catch (const std::exception& exception)
	{
		std::cerr << "Benchmark failed: " << exception.what() << '\n';
		return EXIT_FAILURE;
	}
}
