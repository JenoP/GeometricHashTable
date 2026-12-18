#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <random>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include <gtest/gtest.h>

#include "../GeometricHashTable/Triangle.h"
#include "../GeometricHashTable/Hash.h"
#include "../GeometricHashTable/HashTable.h"


using namespace Geometry;


int GeometricHashTableConsoleMain(int argc, char* argv[]);

namespace {

struct ConsoleResult {
	int exitCode;
	std::string standardOutput;
	std::string standardError;
};

ConsoleResult RunConsole(const std::vector<std::string>& arguments) {
	std::vector<char*> argv;
	argv.reserve(arguments.size());
	for (const std::string& argument : arguments)
		argv.push_back(const_cast<char*>(argument.c_str()));

	std::ostringstream standardOutput;
	std::ostringstream standardError;
	std::streambuf* previousOutput = std::cout.rdbuf(standardOutput.rdbuf());
	std::streambuf* previousError = std::cerr.rdbuf(standardError.rdbuf());
	const int exitCode = GeometricHashTableConsoleMain(
		static_cast<int>(argv.size()), argv.data());
	std::cout.rdbuf(previousOutput);
	std::cerr.rdbuf(previousError);

	return { exitCode, standardOutput.str(), standardError.str() };
}

// A per-process counter keeps names unique even when two files are created within one clock tick.
std::filesystem::path UniqueTemporaryPath(const std::string& prefix, const std::string& suffix) {
	static std::atomic<unsigned long long> counter{ 0 };
	return std::filesystem::temp_directory_path() /
		(prefix + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
			"." + std::to_string(counter.fetch_add(1)) + suffix);
}

class TemporaryStlFile {
public:
	explicit TemporaryStlFile(const std::string& contents)
		: m_path(UniqueTemporaryPath("GeometricHashTable.GoogleTests.", ".stl")) {
		std::ofstream file(m_path);
		if (!file) {
			throw std::runtime_error("Unable to create temporary STL file: " + m_path.string());
		}
		file << contents;
		if (!file) {
			file.close();
			std::error_code error;
			std::filesystem::remove(m_path, error);
			throw std::runtime_error("Unable to write temporary STL file: " + m_path.string());
		}
	}

	~TemporaryStlFile() {
		std::error_code error;
		std::filesystem::remove(m_path, error);
	}

	const std::filesystem::path& path() const { return m_path; }

private:
	std::filesystem::path m_path;
};

class TemporaryStlDirectory {
public:
	TemporaryStlDirectory()
		: m_path(UniqueTemporaryPath("GeometricHashTable.GoogleTests.Directory.", "")) {
		if (!std::filesystem::create_directory(m_path)) {
			throw std::runtime_error("Unable to create temporary STL directory: " + m_path.string());
		}
	}

	~TemporaryStlDirectory() {
		std::error_code error;
		std::filesystem::remove(m_path, error);
	}

	const std::filesystem::path& path() const { return m_path; }

private:
	std::filesystem::path m_path;
};

Triangle BuildTriangle(double x1, double y1, double z1,
					   double x2, double y2, double z2,
					   double x3, double y3, double z3) {
	Triangle triangle{ Point3{ x1, y1, z1 }, Point3{ x2, y2, z2 }, Point3{ x3, y3, z3 } };
	triangle.Normalize();
	return triangle;
}

Triangle ReadTriangle(const std::string& contents) {
	TemporaryStlFile file(contents);
	std::ifstream stlFile(file.path());
	if (!stlFile)
		throw std::runtime_error("Unable to open temporary STL file for triangle parsing.");

	Triangle triangle;
	GetTriangle(stlFile, triangle);
	return triangle;
}

// Owns a temporary STL file together with an open stream positioned at its start, so tests can
// inspect where GetTriangle() leaves the stream.
class StlStream {
public:
	explicit StlStream(const std::string& contents)
		: m_file(contents), m_stream(m_file.path()) {
		if (!m_stream)
			throw std::runtime_error("Unable to open temporary STL stream.");
	}

	std::ifstream& stream() { return m_stream; }

	std::string NextLine() {
		std::string line;
		std::getline(m_stream, line);
		return line;
	}

private:
	TemporaryStlFile m_file;
	std::ifstream m_stream;
};

// Independent model of the direct-mapped table: the first facet written to a slot wins.
class OracleTable {
public:
	explicit OracleTable(std::uint32_t size) : m_size(size) {}

	void Insert(const Triangle& triangle) {
		m_slots.try_emplace(hashTriangle(triangle[0], triangle[1], triangle[2], m_size), triangle);
	}

	bool Contains(const Triangle& triangle) const {
		const auto slot = m_slots.find(hashTriangle(triangle[0], triangle[1], triangle[2], m_size));
		return slot != m_slots.end() && slot->second == triangle;
	}

	std::size_t OccupiedSlots() const { return m_slots.size(); }

private:
	std::uint32_t m_size;
	std::unordered_map<std::uint32_t, Triangle> m_slots;
};

std::string FormatDouble(double value) {
	std::array<char, 64> buffer{};
	const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
	return std::string(buffer.data(), result.ptr);
}

std::string VertexRecord(const Point3& point) {
	return "      vertex " + FormatDouble(point.x) + " " + FormatDouble(point.y) + " " +
		FormatDouble(point.z) + "\n";
}

std::string FacetBlock(const Triangle& triangle) {
	return "  facet normal 0 0 1\n    outer loop\n" + VertexRecord(triangle[0]) +
		VertexRecord(triangle[1]) + VertexRecord(triangle[2]) + "    endloop\n  endfacet\n";
}

std::string BuildStl(const std::vector<Triangle>& triangles) {
	std::string contents = "solid generated\n";
	for (const Triangle& triangle : triangles)
		contents += FacetBlock(triangle);
	return contents + "endsolid generated\n";
}

// Coordinates are multiples of 0.125 so they are exact doubles far from any quantization boundary.
Triangle RandomGridTriangle(std::mt19937& random) {
	std::uniform_int_distribution<int> coordinate(-4000, 4000);
	const auto point = [&]() {
		return Point3{ coordinate(random) * 0.125, coordinate(random) * 0.125, coordinate(random) * 0.125 };
	};
	Triangle triangle{ point(), point(), point() };
	triangle.Normalize();
	return triangle;
}

std::vector<Triangle> RandomGridTriangles(std::size_t count, std::uint32_t seed) {
	std::mt19937 random(seed);
	std::vector<Triangle> triangles;
	triangles.reserve(count);
	for (std::size_t index = 0; index < count; ++index)
		triangles.push_back(RandomGridTriangle(random));
	return triangles;
}

// Parses an STL file with plain line scanning (no GetTriangle/HashTable) so it can serve as an
// independent reference for the production parser.
std::vector<Triangle> ParseFacetsIndependently(const std::filesystem::path& path) {
	std::ifstream input(path);
	if (!input)
		throw std::runtime_error("Unable to open STL file for independent parsing.");

	std::vector<Triangle> facets;
	std::vector<Point3> pending;
	std::string line;
	while (std::getline(input, line)) {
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
		if (pending.size() == 3) {
			Triangle facet{ pending[0], pending[1], pending[2] };
			facet.Normalize();
			facets.push_back(facet);
			pending.clear();
		}
	}
	return facets;
}

std::filesystem::path WavySurfacePath() {
	const std::filesystem::path fixtureRelative =
		std::filesystem::path("GeometricHashTable.Console") / "wavy_surface_100000.stl";
	const std::filesystem::path sourceRelative =
		std::filesystem::path(__FILE__).parent_path().parent_path() / fixtureRelative;
	if (std::filesystem::exists(sourceRelative))
		return sourceRelative;

	for (auto directory = std::filesystem::current_path(); !directory.empty();) {
		const std::filesystem::path candidate = directory / fixtureRelative;
		if (std::filesystem::exists(candidate))
			return candidate;

		const std::filesystem::path parent = directory.parent_path();
		if (parent == directory)
			break;
		directory = parent;
	}

	throw std::runtime_error("Unable to locate wavy_surface_100000.stl fixture.");
}

} // namespace

TEST(ConsoleTests, InvalidArgumentCountsAndMissingFilesShowUsageAndFail) {
	const auto expectUsageAndFailure = [](const ConsoleResult& result) {
		EXPECT_EQ(result.exitCode, EXIT_FAILURE);
		EXPECT_NE(result.standardOutput.find(
			"Usage: GeometricHashTable.exe <geometric stl file> <triangle>"),
			std::string::npos);
		EXPECT_NE(result.standardOutput.find("Example:"), std::string::npos);
		EXPECT_TRUE(result.standardError.empty());
	};

	expectUsageAndFailure(RunConsole({ "GeometricHashTable.exe" }));
	expectUsageAndFailure(RunConsole({
		"GeometricHashTable.exe", "existing.stl" }));
	expectUsageAndFailure(RunConsole({
		"GeometricHashTable.exe", "", "{{0,0,0}{1,0,0}{0,1,0}}" }));
	expectUsageAndFailure(RunConsole({
		"GeometricHashTable.exe", "missing-console-test.stl", "{{0,0,0}{1,0,0}{0,1,0}}" }));
	expectUsageAndFailure(RunConsole({
		"GeometricHashTable.exe", "existing.stl", "{{0,0,0}{1,0,0}{0,1,0}}", "unexpected" }));
}

TEST(ConsoleTests, ValidArgumentsReportSuccessfulTriangleLookup) {
	TemporaryStlFile file(
		"solid console_hit\n"
		" outer loop\n  vertex -1 0 0\n  vertex 0 0 0\n  vertex 0 1 0\n endloop\n"
		"endsolid console_hit\n");
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", file.path().string(), "{{-1,0,0}{0,0,0}{0,1,0}}" });

	EXPECT_EQ(result.exitCode, EXIT_SUCCESS);
	EXPECT_NE(result.standardOutput.find("Hash table construction:"), std::string::npos);
	EXPECT_NE(result.standardOutput.find("Given triangle exists."), std::string::npos);
	EXPECT_NE(result.standardOutput.find("Triangle lookup:"), std::string::npos);
	EXPECT_TRUE(result.standardError.empty());
}

TEST(ConsoleTests, ValidArgumentsReportMissingTriangle) {
	TemporaryStlFile file(
		"solid console_miss\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n"
		"endsolid console_miss\n");
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", file.path().string(), "{{5,5,5}{6,5,5}{5,6,5}}" });

	EXPECT_EQ(result.exitCode, EXIT_SUCCESS);
	EXPECT_NE(result.standardOutput.find("Given triangle NOT exists."), std::string::npos);
	EXPECT_TRUE(result.standardError.empty());
}

TEST(ConsoleTests, SkipsNonVertexRecordsDuringConstruction) {
	TemporaryStlFile malformed(
		"solid malformed_console\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  invalid 0 1 0\n endloop\n"
		"endsolid malformed_console\n");
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", malformed.path().string(), "{{0,0,0}{1,0,0}{0,1,0}}" });

	EXPECT_EQ(result.exitCode, EXIT_SUCCESS);
	EXPECT_NE(result.standardOutput.find("Given triangle NOT exists."), std::string::npos);
	EXPECT_TRUE(result.standardError.empty());
}

TEST(ConsoleTests, ParsesScientificNotationAndNormalizesQueryVertices) {
	TemporaryStlFile file(
		"solid console_scientific\n"
		" outer loop\n"
		"  vertex -1.25 -2.5 -3.75\n"
		"  vertex 0.5 -2.5 -3.75\n"
		"  vertex -1.25 0.25 -3.75\n"
		" endloop\n"
		"endsolid console_scientific\n");
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", file.path().string(),
		"{{5.0e-1,-2.5,-3.75}{-1.25e+0,-2.5e0,-3.75}{-1.25,2.5e-1,-3.75}}" });

	EXPECT_EQ(result.exitCode, EXIT_SUCCESS);
	EXPECT_NE(result.standardOutput.find("Given triangle exists."), std::string::npos);
}

TEST(ConsoleTests, NegativeCoordinatesRespectQuantizedLookupTolerance) {
	TemporaryStlFile file(
		"solid console_negative_boundary\n"
		" outer loop\n"
		"  vertex -1.0 -2.0 -3.0\n"
		"  vertex -1.5 -2.0 -3.0\n"
		"  vertex -1.0 -2.5 -3.0\n"
		" endloop\n"
		"endsolid console_negative_boundary\n");

	const ConsoleResult inside = RunConsole({
		"GeometricHashTable.exe", file.path().string(),
		"{{-1.0000004,-2.0000004,-3.0000004}{-1.5000004,-2.0,-3.0}{-1.0,-2.5000004,-3.0}}" });
	EXPECT_EQ(inside.exitCode, EXIT_SUCCESS);
	EXPECT_NE(inside.standardOutput.find("Given triangle exists."), std::string::npos);

	const ConsoleResult outside = RunConsole({
		"GeometricHashTable.exe", file.path().string(),
		"{{-1.0000006,-2.0,-3.0}{-1.5,-2.0,-3.0}{-1.0,-2.5,-3.0}}" });
	EXPECT_EQ(outside.exitCode, EXIT_SUCCESS);
	EXPECT_NE(outside.standardOutput.find("Given triangle NOT exists."), std::string::npos);
}

TEST(ConsoleTests, SignedQueryCoordinatesIncludeNegativeZeroAndLeadingPlus) {
	TemporaryStlFile file(
		"solid console_signed\n"
		" outer loop\n"
		"  vertex 0 0 0\n"
		"  vertex 1 0 0\n"
		"  vertex 0 1 0\n"
		" endloop\n"
		"endsolid console_signed\n");

	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", file.path().string(),
		"{{-0.0,+0.0,-0.0}{+1.0,-0.0,+0.0}{-0.0,+1.0,-0.0}}" });

	EXPECT_EQ(result.exitCode, EXIT_SUCCESS);
	EXPECT_NE(result.standardOutput.find("Given triangle exists."), std::string::npos);
}

TEST(ConsoleTests, MalformedQueryCurrentlyFallsThroughAsDefaultCoordinates) {
	TemporaryStlFile file(
		"solid default_query\n"
		" outer loop\n  vertex 0 0 0\n  vertex 0 0 0\n  vertex 0 0 0\n endloop\n"
		"endsolid default_query\n");
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", file.path().string(), "{{-,0,0}{1,0,0}{0,1,0}}" });

	EXPECT_EQ(result.exitCode, EXIT_SUCCESS);
	EXPECT_TRUE(result.standardError.empty());
	EXPECT_NE(result.standardOutput.find("Hash table construction:"), std::string::npos);
	EXPECT_NE(result.standardOutput.find("Given triangle exists."), std::string::npos);
	EXPECT_NE(result.standardOutput.find("Triangle lookup:"), std::string::npos);
}

TEST(ConsoleTests, DISABLED_MalformedAndOutOfRangeQueryNumbersMustFail) {
	TemporaryStlFile file("solid empty\nendsolid empty\n");
	for (const char* query : { "{{-,0,0}{1,0,0}{0,1,0}}", "{{1e999,0,0}{1,0,0}{0,1,0}}" }) {
		const ConsoleResult result = RunConsole({
			"GeometricHashTable.exe", file.path().string(), query });
		EXPECT_EQ(result.exitCode, EXIT_FAILURE) << query;
		EXPECT_NE(result.standardError.find("Exception:"), std::string::npos) << query;
		EXPECT_TRUE(result.standardOutput.empty()) << query;
	}
}

TEST(ConsoleTests, ExistingDirectoryIsRejectedByUsageValidation) {
	TemporaryStlDirectory directory;
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", directory.path().string(), "{{0,0,0}{1,0,0}{0,1,0}}" });

	EXPECT_EQ(result.exitCode, EXIT_FAILURE);
	EXPECT_NE(result.standardOutput.find("Usage:"), std::string::npos);
	EXPECT_NE(result.standardOutput.find("Example:"), std::string::npos);
	EXPECT_TRUE(result.standardError.empty());
}

TEST(Point3Tests, DefaultAndQuantizedCellEquality) {
	const Point3 origin;
	const Point3 zero{ 0.0, 0.0, 0.0 };
	const Point3 nearby{ EPSILON * 0.4, 0.0, 0.0 };
	const Point3 adjacentCell{ EPSILON * 0.6, 0.0, 0.0 };
	EXPECT_EQ(origin, zero);
	EXPECT_TRUE(origin == nearby);
	EXPECT_FALSE(origin == adjacentCell);
}

TEST(Point3Tests, LexicographicOrdering) {
	const Point3 zBefore{ 1.0, 2.0, 3.0 };
	const Point3 zAfter{ 1.0, 2.0, 4.0 };
	const Point3 yBefore{ 1.0, 2.0, 9.0 };
	const Point3 yAfter{ 1.0, 3.0, 0.0 };
	EXPECT_LT(zBefore, zAfter);
	EXPECT_LT(yBefore, yAfter);
	const Point3 origin;
	EXPECT_FALSE(origin < origin);
}

TEST(Point3Tests, OrderingTreatsCoordinatesInSameQuantizedCellAsTies) {
	const Point3 higherXLowerY{ 1.0 + EPSILON * 0.25, 1.0, 3.0 };
	const Point3 lowerXHigherY{ 1.0, 2.0, 3.0 };
	EXPECT_LT(higherXLowerY, lowerXHigherY);
	EXPECT_FALSE(lowerXHigherY < higherXLowerY);

	const Point3 lowerX{ 0.0, 2.0, 3.0 };
	const Point3 nextCellHigherX{ EPSILON, 1.0, 3.0 };
	EXPECT_LT(lowerX, nextCellHigherX);
}

TEST(TriangleTests, ExplicitNormalizationSortsVerticesAndDefaultIsOrigin) {
	Triangle normalized{ Point3{ 3.0, 3.0, 3.0 }, Point3{ 1.0, 1.0, 1.0 }, Point3{ 2.0, 2.0, 2.0 } };
	normalized.Normalize();
	const Point3 first{ 1.0, 1.0, 1.0 };
	const Point3 second{ 2.0, 2.0, 2.0 };
	const Point3 third{ 3.0, 3.0, 3.0 };
	EXPECT_EQ(normalized[0], first);
	EXPECT_EQ(normalized[1], second);
	EXPECT_EQ(normalized[2], third);

	Triangle defaultTriangle;
	const Triangle originTriangle{ Point3{}, Point3{}, Point3{} };
	EXPECT_EQ(defaultTriangle, originTriangle);
}

TEST(TriangleParsingTests, ParsesSignedAndScientificCoordinatesFromVertexRecords) {
	const Triangle triangle = ReadTriangle(
		"vertex 1.25 -2.5 3.75\n"
		"vertex -1.25e-2 2.5e+1 3.75e0\n"
		"vertex -1.000000e+00 -2.500000e-01 3.750000e+00\n");

	EXPECT_DOUBLE_EQ(triangle[0].x, -1.0);
	EXPECT_DOUBLE_EQ(triangle[0].y, -0.25);
	EXPECT_DOUBLE_EQ(triangle[0].z, 3.75);
	EXPECT_DOUBLE_EQ(triangle[1].x, -0.0125);
	EXPECT_DOUBLE_EQ(triangle[1].y, 25.0);
	EXPECT_DOUBLE_EQ(triangle[1].z, 3.75);
	EXPECT_DOUBLE_EQ(triangle[2].x, 1.25);
	EXPECT_DOUBLE_EQ(triangle[2].y, -2.5);
	EXPECT_DOUBLE_EQ(triangle[2].z, 3.75);
}

TEST(TriangleParsingTests, ParsingStopsAtFirstNonVertexRecordAndLeavesRemainingSlotsUnchanged) {
	const Triangle triangle = ReadTriangle(
		"vertex 1 2 3\n"
		"facet normal 0 0 1\n"
		"vertex 4 5 6\n"
		"endfacet\n"
		"vertex 7 8 9\n");

	// Only the first vertex is read; the other two slots keep their default origin value and
	// the whole triangle is then normalized.
	EXPECT_EQ(triangle, BuildTriangle(1, 2, 3, 0, 0, 0, 0, 0, 0));
	EXPECT_EQ(triangle[2], (Point3{ 1, 2, 3 }));
}

TEST(TriangleParsingTests, InvalidVertexCoordinatesThrowSystemError) {
	EXPECT_THROW(ReadTriangle("vertex invalid 0 0\n"), std::system_error);
	EXPECT_THROW(ReadTriangle("vertex 1e9999 0 0\n"), std::system_error);
}

TEST(HashTests, TriangleHashIsOrderIndependentAndBounded) {
	const Point3 a{ 1.25, -2.5, 3.75 };
	const Point3 b{ -4.0, 5.0, 6.0 };
	const Point3 c{ 7.0, 8.0, -9.0 };

	const std::uint32_t expected = hashTriangle(a, b, c, 4096);
	EXPECT_EQ(expected, hashTriangle(a, c, b, 4096));
	EXPECT_EQ(expected, hashTriangle(b, a, c, 4096));
	EXPECT_EQ(expected, hashTriangle(b, c, a, 4096));
	EXPECT_EQ(expected, hashTriangle(c, a, b, 4096));
	EXPECT_EQ(expected, hashTriangle(c, b, a, 4096));
	EXPECT_LT(expected, 4096u);
}

TEST(HashTests, QuantizationUsesToleranceAndHashHelpersAreStable) {
	EXPECT_EQ(quantize(1.0000004, 1e-6), quantize(1.0000001, 1e-6));
	EXPECT_EQ(quantize(1.0000005, 1e-6), quantize(1.0, 1e-6) + 1);
	EXPECT_EQ(quantize(-1.0000004, 1e-6), quantize(-1.0000001, 1e-6));

	const Point3 point{ -7.25, 0.5, 12.75 };
	EXPECT_EQ(hashPoint(point, 1e-6), hashPoint(point, 1e-6));
	EXPECT_NE(mix64(0), mix64(1));
}

TEST(HashTests, WindingVariantDistinguishesReversedVertexOrder) {
	const Point3 a{ 1.25, -2.5, 3.75 };
	const Point3 b{ -4.0, 5.0, 6.0 };
	const Point3 c{ 7.0, 8.0, -9.0 };

	const std::uint32_t forward = hashTriangle(a, b, c, 4096, 1e-6, false);
	const std::uint32_t reverse = hashTriangle(c, b, a, 4096, 1e-6, false);
	EXPECT_LT(forward, 4096u);
	EXPECT_NE(forward, reverse);
}

TEST(HashTests, WindingVariantDistinguishesCyclicRotations) {
	const Point3 a{ 1.25, -2.5, 3.75 };
	const Point3 b{ -4.0, 5.0, 6.0 };
	const Point3 c{ 7.0, 8.0, -9.0 };

	const std::uint32_t abc = hashTriangle(a, b, c, 4096, 1e-6, false);
	const std::uint32_t bca = hashTriangle(b, c, a, 4096, 1e-6, false);
	const std::uint32_t cab = hashTriangle(c, a, b, 4096, 1e-6, false);
	EXPECT_NE(abc, bca);
	EXPECT_NE(abc, cab);
	EXPECT_NE(bca, cab);
}

TEST(HashTests, CustomToleranceControlsQuantization) {
	const Point3 coarseLeft{ 1.0001, 0.0, 0.0 };
	const Point3 coarseRight{ 1.00049, 0.0, 0.0 };
	const Point3 fineNeighbor{ 1.0000001, 0.0, 0.0 };

	EXPECT_EQ(hashPoint(coarseLeft, 1e-3), hashPoint(coarseRight, 1e-3));
	EXPECT_EQ(quantize(1.0001, 1e-3), quantize(1.00049, 1e-3));
	EXPECT_EQ(hashPoint(fineNeighbor, 1e-6), hashPoint(Point3{ 1.0000004, 0.0, 0.0 }, 1e-6));
}

TEST(HashTableTests, MissingFileAndEmptyStlAreHandled) {
	HashTable table(256);
	EXPECT_THROW(table.Construct("this_file_should_not_exist.stl"), std::invalid_argument);

	TemporaryStlFile empty("solid empty\nendsolid empty\n");
	table.Construct(empty.path().string());
	EXPECT_FALSE(table.Lookup(BuildTriangle(1, 1, 1, 2, 1, 1, 1, 2, 1)));
}

TEST(HashTableTests, ConstructsAndLooksUpMinimalAsciiStl) {
	TemporaryStlFile file(
		"solid test\n"
		"  outer loop\n"
		"   vertex 0 0 0\n"
		"   vertex 0 1 0\n"
		"   vertex 1 0 0\n"
		"  endloop\n"
		"endsolid test\n");

	HashTable table(1'000'000);
	table.Construct(file.path().string());

	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 0, 1, 0, 1, 0, 0)));
	EXPECT_TRUE(table.Lookup(BuildTriangle(1, 0, 0, 0, 0, 0, 0, 1, 0)));
}

TEST(HashTableTests, LookupRequiresCanonicalVertexOrder) {
	TemporaryStlFile file(
		"solid order\n"
		" outer loop\n  vertex 0 0 0\n  vertex 0 1 0\n  vertex 1 0 0\n endloop\n"
		"endsolid order\n");
	HashTable table(1'000'000);
	table.Construct(file.path().string());

	const Triangle unnormalized{ Point3{ 1, 0, 0 }, Point3{ 0, 1, 0 }, Point3{ 0, 0, 0 } };
	EXPECT_FALSE(table.Lookup(unnormalized));
	Triangle normalized = unnormalized;
	normalized.Normalize();
	EXPECT_TRUE(table.Lookup(normalized));
}

TEST(HashTableTests, LookupHonorsToleranceAndQuantization) {
	TemporaryStlFile file(
		"solid tolerance\n"
		"  outer loop\n"
		"   vertex 0 0 0\n"
		"   vertex 0 1 0\n"
		"   vertex 1 0 0\n"
		"  endloop\n"
		"endsolid tolerance\n");

	HashTable table(1'000'000);
	table.Construct(file.path().string());

	Triangle stored = BuildTriangle(0, 0, 0, 0, 1, 0, 1, 0, 0);
	Triangle near = BuildTriangle(0, 0, 0, 0, 1, 0, 1.0 + EPSILON / 10.0, 0, 0);
	Triangle outside = BuildTriangle(0, 0, 0, 0, 1, 0, 1.0 + EPSILON * 2.0, 0, 0);

	EXPECT_TRUE(table.Lookup(stored));
	EXPECT_TRUE(table.Lookup(near));
	EXPECT_FALSE(table.Lookup(outside));
}

TEST(HashTableTests, DuplicateAndDistinctTrianglesAreRetained) {
	TemporaryStlFile file(
		"solid triangles\n"
		"  outer loop\n"
		"   vertex 0 0 0\n"
		"   vertex 2 0 0\n"
		"   vertex 0 2 0\n"
		"  endloop\n"
		"  outer loop\n"
		"   vertex 0 2 0\n"
		"   vertex 0 0 0\n"
		"   vertex 2 0 0\n"
		"  endloop\n"
		"  outer loop\n"
		"   vertex 5 5 0\n"
		"   vertex 6 5 0\n"
		"   vertex 5 6 0\n"
		"  endloop\n"
		"endsolid triangles\n");

	HashTable table(1'000'000);
	table.Construct(file.path().string());
	EXPECT_TRUE(table.Lookup(BuildTriangle(2, 0, 0, 0, 2, 0, 0, 0, 0)));
	EXPECT_TRUE(table.Lookup(BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0)));
}

TEST(HashTableTests, ConstructingEmptyStlClearsPreviouslyLoadedTriangles) {
	TemporaryStlFile populated(
		"solid populated\n  outer loop\n   vertex 0 0 0\n   vertex 1 0 0\n   vertex 0 1 0\n  endloop\nendsolid populated\n");
	TemporaryStlFile empty("solid empty\nendsolid empty\n");

	HashTable table(1'000'000);
	const Triangle previous = BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0);
	table.Construct(populated.path().string());
	ASSERT_TRUE(table.Lookup(previous));

	table.Construct(empty.path().string());
	EXPECT_FALSE(table.Lookup(previous));
}

TEST(HashTableTests, FailedReconstructionPreservesExistingLookups) {
	TemporaryStlFile file(
		"solid state\n  outer loop\n   vertex 0 0 0\n   vertex 1 0 0\n   vertex 0 1 0\n  endloop\nendsolid state\n");

	HashTable table(1'000'000);
	table.Construct(file.path().string());
	EXPECT_THROW(table.Construct("missing_reconstruction_file.stl"), std::invalid_argument);
	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
}

TEST(HashTableTests, MalformedRecordsDuringReconstructionDoNotDiscardParsedFacets) {
	TemporaryStlFile original(
		"solid original\n  outer loop\n   vertex 0 0 0\n   vertex 1 0 0\n   vertex 0 1 0\n  endloop\nendsolid original\n");
	TemporaryStlFile malformed(
		"solid replacement\n"
		" outer loop\n  vertex 5 5 0\n  vertex 6 5 0\n  vertex 5 6 0\n endloop\n"
		" outer loop\n  vertex 7 7 0\n  vertex 8 7 0\n  invalid 7 8 0\n endloop\n"
		"endsolid replacement\n");

	HashTable table(1'000'000);
	const Triangle oldTriangle = BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0);
	const Triangle parsedTriangle = BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0);
	table.Construct(original.path().string());
	ASSERT_TRUE(table.Lookup(oldTriangle));

	EXPECT_NO_THROW(table.Construct(malformed.path().string()));
	EXPECT_FALSE(table.Lookup(oldTriangle));
	EXPECT_TRUE(table.Lookup(parsedTriangle));
}

TEST(HashTableTests, ReconstructingWithDifferentStlReplacesPreviousContents) {
	TemporaryStlFile first(
		"solid first\n  outer loop\n   vertex 0 0 0\n   vertex 1 0 0\n   vertex 0 1 0\n  endloop\nendsolid first\n");
	TemporaryStlFile second(
		"solid second\n  outer loop\n   vertex 5 5 0\n   vertex 6 5 0\n   vertex 5 6 0\n  endloop\nendsolid second\n");

	HashTable table(1'000'000);
	const Triangle oldTriangle = BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0);
	const Triangle newTriangle = BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0);
	table.Construct(first.path().string());
	ASSERT_TRUE(table.Lookup(oldTriangle));

	table.Construct(second.path().string());
	EXPECT_FALSE(table.Lookup(oldTriangle));
	EXPECT_TRUE(table.Lookup(newTriangle));
}

TEST(HashTableTests, ReconstructingSameStlKeepsItsTrianglesLookupable) {
	TemporaryStlFile file(
		"solid repeated\n  outer loop\n   vertex 0 0 0\n   vertex 1 0 0\n   vertex 0 1 0\n  endloop\nendsolid repeated\n");
	HashTable table(1'000'000);
	const Triangle triangle = BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0);

	table.Construct(file.path().string());
	ASSERT_TRUE(table.Lookup(triangle));
	EXPECT_NO_THROW(table.Construct(file.path().string()));
	EXPECT_TRUE(table.Lookup(triangle));
}

TEST(HashTableTests, IndependentlyConstructedTablesKeepSeparateContents) {
	TemporaryStlFile firstFile(
		"solid first\n outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\nendsolid first\n");
	TemporaryStlFile secondFile(
		"solid second\n outer loop\n  vertex 5 5 0\n  vertex 6 5 0\n  vertex 5 6 0\n endloop\nendsolid second\n");
	TemporaryStlFile emptyFile("solid empty\nendsolid empty\n");
	HashTable firstTable(65'536);
	HashTable secondTable(65'536);
	const Triangle firstTriangle = BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0);
	const Triangle secondTriangle = BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0);

	firstTable.Construct(firstFile.path().string());
	secondTable.Construct(secondFile.path().string());
	EXPECT_TRUE(firstTable.Lookup(firstTriangle));
	EXPECT_FALSE(firstTable.Lookup(secondTriangle));
	EXPECT_FALSE(secondTable.Lookup(firstTriangle));
	ASSERT_TRUE(secondTable.Lookup(secondTriangle));

	firstTable.Construct(emptyFile.path().string());
	EXPECT_FALSE(firstTable.Lookup(firstTriangle));
	EXPECT_TRUE(secondTable.Lookup(secondTriangle));
}

TEST(HashTableTests, CollisionsRetainOnlyPrimarySlot) {
	TemporaryStlFile file(
		"solid collisions\n"
		"  outer loop\n   vertex 0 0 0\n   vertex 1 0 0\n   vertex 0 1 0\n  endloop\n"
		"  outer loop\n   vertex 5 5 0\n   vertex 6 5 0\n   vertex 5 6 0\n  endloop\n"
		"endsolid collisions\n");

	HashTable table(1);
	table.Construct(file.path().string());
	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
}

TEST(HashTableTests, MalformedAndIncompleteFacetsDoNotMatchIntendedTriangle) {
	TemporaryStlFile malformed(
		"solid malformed\n  outer loop\n   vertex 0 0 0\n   vertex 1 0 0\n   not-a-vertex 0 1 0\n  endloop\nendsolid malformed\n");
	HashTable malformedTable(1'000'000);
	EXPECT_NO_THROW(malformedTable.Construct(malformed.path().string()));
	EXPECT_FALSE(malformedTable.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));

	TemporaryStlFile incomplete(
		"solid incomplete\n  outer loop\n   vertex 0 0 0\n   vertex 1 0 0\n  endloop\nendsolid incomplete\n");
	HashTable incompleteTable(1'000'000);
	EXPECT_NO_THROW(incompleteTable.Construct(incomplete.path().string()));
	EXPECT_FALSE(incompleteTable.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
}

// KNOWN DEFECT (characterization): HashTable reuses one Triangle across facets and GetTriangle only
// overwrites the vertices it reads, so an incomplete facet inherits stale vertices and is stored as a
// phantom triangle. The desired behavior is pinned by the DISABLED_ test below.
TEST(HashTableTests, IncompleteFacetCurrentlyStoresPhantomTriangleWithStaleVertex) {
	TemporaryStlFile file(
		"solid incomplete\n"
		" outer loop\n  vertex 1 0 0\n  vertex 2 0 0\n  vertex 3 0 0\n endloop\n"
		" outer loop\n  vertex 10 0 0\n  vertex 20 0 0\n endloop\n"
		"endsolid incomplete\n");
	HashTable table(65'536);
	table.Construct(file.path().string());

	EXPECT_TRUE(table.Lookup(BuildTriangle(1, 0, 0, 2, 0, 0, 3, 0, 0)));
	EXPECT_TRUE(table.Lookup(BuildTriangle(3, 0, 0, 10, 0, 0, 20, 0, 0)));
}

TEST(HashTableTests, DISABLED_IncompleteFacetMustNotProducePhantomTriangle) {
	TemporaryStlFile file(
		"solid incomplete\n"
		" outer loop\n  vertex 1 0 0\n  vertex 2 0 0\n  vertex 3 0 0\n endloop\n"
		" outer loop\n  vertex 10 0 0\n  vertex 20 0 0\n endloop\n"
		"endsolid incomplete\n");
	HashTable table(65'536);
	table.Construct(file.path().string());

	EXPECT_TRUE(table.Lookup(BuildTriangle(1, 0, 0, 2, 0, 0, 3, 0, 0)));
	EXPECT_FALSE(table.Lookup(BuildTriangle(3, 0, 0, 10, 0, 0, 20, 0, 0)));
}

TEST(HashTableTests, FollowingValidFacetRemainsLookupableAfterIncompleteFacet) {
	TemporaryStlFile file(
		"solid incomplete_then_valid\n"
		" outer loop\n  vertex 20 20 20\n  vertex 21 20 20\n endloop\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n"
		"endsolid incomplete_then_valid\n");
	HashTable table(1'000'000);
	const Triangle validTriangle = BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0);

	table.Construct(file.path().string());

	EXPECT_TRUE(table.Lookup(validTriangle));
}

TEST(HashTableTests, SupportsNegativeCoordinatesAndDegenerateTriangles) {
	TemporaryStlFile file(
		"solid edge\n"
		"  outer loop\n   vertex -3.5 -2.25 1.125\n   vertex -2.5 -2.25 1.125\n   vertex -3.5 -1.25 1.125\n  endloop\n"
		"  outer loop\n   vertex 0 0 0\n   vertex 0 0 0\n   vertex 0 0 0\n  endloop\n"
		"endsolid edge\n");

	HashTable table(1'000'000);
	table.Construct(file.path().string());
	EXPECT_TRUE(table.Lookup(BuildTriangle(-3.5, -2.25, 1.125, -2.5, -2.25, 1.125, -3.5, -1.25, 1.125)));
	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 0, 0, 0, 0, 0, 0)));
}

TEST(HashTableTests, LookupSupportsTrianglesWithTwoRepeatedVertices) {
	TemporaryStlFile file(
		"solid repeated_vertex\n"
		" outer loop\n"
		"  vertex 0 0 0\n"
		"  vertex 0 0 0\n"
		"  vertex 1 0 0\n"
		" endloop\n"
		"endsolid repeated_vertex\n");
	HashTable table(1'000'000);
	table.Construct(file.path().string());

	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 0, 0, 0, 1, 0, 0)));
	EXPECT_TRUE(table.Lookup(BuildTriangle(1, 0, 0, 0.0000001, 0, 0, 0, 0, 0)));
}

TEST(HashTableTests, ConstructsAndLooksUpNegativeScientificNotationVertices) {
	TemporaryStlFile file(
		"solid negative_scientific\n"
		" outer loop\n"
		"  vertex -1.000000e+00 -2.000000e+00 -3.000000e+00\n"
		"  vertex -1.500000e+00 -2.000000e+00 -3.000000e+00\n"
		"  vertex -1.000000e+00 -2.500000e+00 -3.000000e+00\n"
		" endloop\n"
		"endsolid negative_scientific\n");

	HashTable table(1'000'000);
	table.Construct(file.path().string());

	const Triangle exact = BuildTriangle(
		-1.0, -2.0, -3.0,
		-1.5, -2.0, -3.0,
		-1.0, -2.5, -3.0);
	const Triangle sameCell = BuildTriangle(
		-1.0000001, -2.0000001, -3.0000001,
		-1.5000001, -2.0000001, -3.0000001,
		-1.0000001, -2.5000001, -3.0000001);
	const std::array<Triangle, 3> adjacentCells = {{
		BuildTriangle(-1.0000006, -2.0, -3.0, -1.5, -2.0, -3.0, -1.0, -2.5, -3.0),
		BuildTriangle(-1.0, -2.0000006, -3.0, -1.5, -2.0, -3.0, -1.0, -2.5, -3.0),
		BuildTriangle(-1.0, -2.0, -3.0000006, -1.5, -2.0, -3.0, -1.0, -2.5, -3.0)
	}};

	EXPECT_TRUE(table.Lookup(exact));
	EXPECT_TRUE(table.Lookup(sameCell));
	for (const Triangle& adjacentCell : adjacentCells)
		EXPECT_FALSE(table.Lookup(adjacentCell));
}

TEST(HashTableTests, LoadsKnownTriangleAndCRLFFromWavyFixture) {
	HashTable table(1'000'000);
	table.Construct(WavySurfacePath().string());

	Triangle known = BuildTriangle(0, 0, 0, 1, 0, 0.6661729, 1, 1, 0.6646931);
	Triangle missing = BuildTriangle(9, 9, 9, 9, 9, 9.1, 9, 9.1, 9);
	EXPECT_TRUE(table.Lookup(known));
	EXPECT_FALSE(table.Lookup(missing));
}

TEST(HashTests, SixPermutationsRemainStableAcrossCoordinateGrid) {
	for (int x = -3; x <= 3; ++x) {
		for (int y = -2; y <= 2; ++y) {
			for (int z = -1; z <= 1; ++z) {
				const Point3 p1{ x * 0.125, y * 0.25, z * 0.5 };
				const Point3 p2{ x * 0.125 + 0.75, y * 0.25 - 0.5, z * 0.5 + 0.25 };
				const Point3 p3{ x * 0.125 - 0.25, y * 0.25 + 0.125, z * 0.5 - 0.75 };
				const std::uint32_t expected = hashTriangle(p1, p2, p3, 4096);
				EXPECT_EQ(expected, hashTriangle(p1, p3, p2, 4096));
				EXPECT_EQ(expected, hashTriangle(p2, p1, p3, 4096));
				EXPECT_EQ(expected, hashTriangle(p2, p3, p1, 4096));
				EXPECT_EQ(expected, hashTriangle(p3, p1, p2, 4096));
				EXPECT_EQ(expected, hashTriangle(p3, p2, p1, 4096));
				EXPECT_LT(expected, 4096u);
			}
		}
	}
}

TEST(HashTableTests, NegativeCoordinateLookupRejectsOutsideTolerance) {
	TemporaryStlFile file(
		"solid negative\n  outer loop\n   vertex -3.5 -2.25 1.125\n   vertex -2.5 -2.25 1.125\n   vertex -3.5 -1.25 1.125\n  endloop\nendsolid negative\n");

	HashTable table(1'000'000);
	table.Construct(file.path().string());
	const Triangle outside = BuildTriangle(
		-3.5, -2.25, 1.125,
		-2.5, -2.25, 1.125,
		-3.5, -1.25, 1.125 + EPSILON * 2.0);
	EXPECT_FALSE(table.Lookup(outside));
}

TEST(HashTableTests, NegativeCoordinatesWithinToleranceRemainLookupable) {
	TemporaryStlFile file(
		"solid negative_near\n"
		" outer loop\n"
		"  vertex -3.5 -2.25 1.125\n"
		"  vertex -2.5 -2.25 1.125\n"
		"  vertex -3.5 -1.25 1.125\n"
		" endloop\n"
		"endsolid negative_near\n");
	HashTable table(1'000'000);
	table.Construct(file.path().string());

	const Triangle nearby = BuildTriangle(
		-3.5, -2.25, 1.125 - EPSILON / 10.0,
		-2.5, -2.25, 1.125,
		-3.5, -1.25, 1.125);
	EXPECT_TRUE(table.Lookup(nearby));
}

TEST(HashTableTests, AcquiresCRLFSTLContent) {
	TemporaryStlFile file(
		"solid crlf\r\n"
		"  facet normal 0 0 1\r\n"
		"    outer loop\r\n"
		"      vertex 10.5 -4.25 2.125\r\n"
		"      vertex 11.5 -4.25 2.125\r\n"
		"      vertex 10.5 -3.25 2.125\r\n"
		"    endloop\r\n"
		"  endfacet\r\n"
		"endsolid crlf\r\n");

	HashTable table(1'024);
	table.Construct(file.path().string());
	EXPECT_TRUE(table.Lookup(BuildTriangle(10.5, -4.25, 2.125, 11.5, -4.25, 2.125, 10.5, -3.25, 2.125)));
}

TEST(Point3Tests, EqualityRejectsEachCoordinateMismatch) {
	const Point3 point{ 1.0, 2.0, 3.0 };
	const Point3 xMismatch{ 2.0, 2.0, 3.0 };
	const Point3 yMismatch{ 1.0, 3.0, 3.0 };
	const Point3 zMismatch{ 1.0, 2.0, 4.0 };
	EXPECT_FALSE(point == xMismatch);
	EXPECT_FALSE(point == yMismatch);
	EXPECT_FALSE(point == zMismatch);
}

TEST(Point3Tests, EqualityIsSymmetricWithinAndAcrossQuantizedCells) {
	const Point3 point{ 1.0, 2.0, 3.0 };
	const Point3 sameCell{ 1.0, 2.0, 3.0 + EPSILON * 0.25 };
	const Point3 adjacentCell{ 1.0, 2.0, 3.0 + EPSILON * 0.75 };
	EXPECT_TRUE(point == sameCell);
	EXPECT_TRUE(sameCell == point);
	EXPECT_FALSE(point == adjacentCell);
	EXPECT_FALSE(adjacentCell == point);
}

TEST(Point3Tests, QuantizedCellBoundariesAreConsistentAcrossAxesAndSigns) {
	const Point3 origin;
	const std::array<Point3, 6> sameCellPoints = {{
		{ EPSILON * 0.49, 0.0, 0.0 },
		{ -EPSILON * 0.49, 0.0, 0.0 },
		{ 0.0, EPSILON * 0.49, 0.0 },
		{ 0.0, -EPSILON * 0.49, 0.0 },
		{ 0.0, 0.0, EPSILON * 0.49 },
		{ 0.0, 0.0, -EPSILON * 0.49 }
	}};
	const std::array<Point3, 6> adjacentCellPoints = {{
		{ EPSILON * 0.51, 0.0, 0.0 },
		{ -EPSILON * 0.51, 0.0, 0.0 },
		{ 0.0, EPSILON * 0.51, 0.0 },
		{ 0.0, -EPSILON * 0.51, 0.0 },
		{ 0.0, 0.0, EPSILON * 0.51 },
		{ 0.0, 0.0, -EPSILON * 0.51 }
	}};
	for (const Point3& point : sameCellPoints)
		EXPECT_EQ(origin, point);
	for (const Point3& point : adjacentCellPoints)
		EXPECT_NE(origin, point);
}

TEST(Point3Tests, OrderingUsesXThenYThenZ) {
	const Point3 xBefore{ 0.0, 9.0, 9.0 };
	const Point3 xAfter{ 1.0, -9.0, -9.0 };
	const Point3 yBefore{ 1.0, 0.0, 9.0 };
	const Point3 yAfter{ 1.0, 1.0, -9.0 };
	const Point3 zBefore{ 1.0, 1.0, 0.0 };
	const Point3 zAfter{ 1.0, 1.0, 1.0 };
	EXPECT_LT(xBefore, xAfter);
	EXPECT_LT(yBefore, yAfter);
	EXPECT_LT(zBefore, zAfter);
}

TEST(TriangleTests, AllSixPermutationsNormalizeToSameTriangle) {
	Triangle triangle{ Point3{ 1, 2, 3 }, Point3{ 4, 5, 6 }, Point3{ 7, 8, 9 } };
	triangle.Normalize();
	const std::array<Triangle, 6> permutations = {{
		{ Point3{ 1, 2, 3 }, Point3{ 4, 5, 6 }, Point3{ 7, 8, 9 } },
		{ Point3{ 1, 2, 3 }, Point3{ 7, 8, 9 }, Point3{ 4, 5, 6 } },
		{ Point3{ 4, 5, 6 }, Point3{ 1, 2, 3 }, Point3{ 7, 8, 9 } },
		{ Point3{ 4, 5, 6 }, Point3{ 7, 8, 9 }, Point3{ 1, 2, 3 } },
		{ Point3{ 7, 8, 9 }, Point3{ 1, 2, 3 }, Point3{ 4, 5, 6 } },
		{ Point3{ 7, 8, 9 }, Point3{ 4, 5, 6 }, Point3{ 1, 2, 3 } }
	}};
	for (Triangle permutation : permutations) {
		permutation.Normalize();
		EXPECT_EQ(triangle, permutation);
	}
}

TEST(TriangleTests, DefaultTriangleDiffersFromNonOriginTriangle) {
	const Triangle defaultTriangle;
	const Triangle nonOrigin = BuildTriangle(1, 2, 3, 4, 5, 6, 7, 8, 9);
	EXPECT_FALSE(defaultTriangle == nonOrigin);
}

TEST(TriangleTests, NormalizationPreservesDuplicateVertices) {
	Triangle triangle{ Point3{ 2, 0, 0 }, Point3{ 1, 0, 0 }, Point3{ 1, 0, 0 } };
	triangle.Normalize();
	const Point3 repeated{ 1, 0, 0 };
	const Point3 distinct{ 2, 0, 0 };
	EXPECT_EQ(triangle[0], repeated);
	EXPECT_EQ(triangle[1], repeated);
	EXPECT_EQ(triangle[2], distinct);
}

TEST(TriangleParsingTests, IncompleteCoordinatesThrowSystemError) {
	EXPECT_THROW(ReadTriangle("vertex 1e 0 0\n"), std::system_error);
	EXPECT_THROW(ReadTriangle("vertex 1 2e 0\n"), std::system_error);
}

// Missing trailing coordinate makes GetTriangle pass first > last to std::from_chars (UB; aborts in Debug).
TEST(TriangleParsingTests, DISABLED_MissingTrailingCoordinateMustThrowSystemError) {
	EXPECT_THROW(ReadTriangle("vertex 1 2\n"), std::system_error);
}

TEST(TriangleParsingTests, RetainsParsedCoordinatesWhenLaterCoordinateFails) {
	TemporaryStlFile file("vertex 4 5 invalid\n");
	std::ifstream stlFile(file.path());
	Triangle triangle;

	EXPECT_THROW(GetTriangle(stlFile, triangle), std::system_error);
	EXPECT_DOUBLE_EQ(triangle[0].x, 4.0);
	EXPECT_DOUBLE_EQ(triangle[0].y, 5.0);
	EXPECT_DOUBLE_EQ(triangle[0].z, 0.0);
}

TEST(HashTests, QuantizesZeroAndNegativeHalfToleranceDeterministically) {
	EXPECT_EQ(quantize(0.0, 1e-6), 0);
	EXPECT_EQ(quantize(-0.0000005, 1e-6), -1);
	EXPECT_EQ(quantize(0.0000005, 1e-6), 1);
	EXPECT_EQ(quantize(-1.0000005, 1e-6), quantize(-1.000001, 1e-6));
}

TEST(HashTests, OneBucketAndSmallTableSizesStayInRange) {
	const Point3 a{ 1.25, -2.5, 3.75 };
	const Point3 b{ -4.0, 5.0, 6.0 };
	const Point3 c{ 7.0, 8.0, -9.0 };
	EXPECT_EQ(hashTriangle(a, b, c, 1), 0u);
	for (const std::uint32_t tableSize : { 2u, 3u, 7u, 64u })
		EXPECT_LT(hashTriangle(a, b, c, tableSize), tableSize);
}

TEST(HashTests, HashPointIsStableAndDistinguishesAxisChanges) {
	const Point3 base{ 1.0, 2.0, 3.0 };
	const Point3 xChanged{ 1.1, 2.0, 3.0 };
	const Point3 yChanged{ 1.0, 2.1, 3.0 };
	const Point3 zChanged{ 1.0, 2.0, 3.1 };
	const uint64_t baseHash = hashPoint(base, 1e-6);
	EXPECT_EQ(baseHash, hashPoint(base, 1e-6));
	EXPECT_NE(baseHash, hashPoint(xChanged, 1e-6));
	EXPECT_NE(baseHash, hashPoint(yChanged, 1e-6));
	EXPECT_NE(baseHash, hashPoint(zChanged, 1e-6));
}

TEST(HashTests, HashHandlesZeroNegativeAndPositiveCoordinates) {
	const Point3 origin;
	EXPECT_LT(hashTriangle(origin, origin, origin, 64), 64u);
	const Point3 a{ -1.25, 2.5, -3.75 };
	const Point3 b{ 4.0, -5.0, 6.0 };
	const Point3 c{ 7.0, 8.0, -9.0 };
	EXPECT_LT(hashTriangle(a, b, c, 31), 31u);
	EXPECT_EQ(hashTriangle(a, b, c, 31), hashTriangle(a, b, c, 31));
}

TEST(HashTests, Mix64IsDeterministicForZero) {
	EXPECT_EQ(mix64(0), mix64(0));
	EXPECT_NE(mix64(0), mix64(1));
}

TEST(HashTableTests, ZeroSizedTableWithNoFacetsIsSafe) {
	TemporaryStlFile empty("solid empty\nendsolid empty\n");
	HashTable table(0);
	EXPECT_NO_THROW(table.Construct(empty.path().string()));
}

TEST(HashTableTests, FacetWithoutOuterLoopDoesNotCreateTriangle) {
	TemporaryStlFile file(
		"solid no_loop\n"
		" facet normal 0 0 1\n"
		" endfacet\n"
		"endsolid no_loop\n");
	HashTable table(1'024);
	EXPECT_NO_THROW(table.Construct(file.path().string()));
	EXPECT_FALSE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
	EXPECT_FALSE(table.Lookup(Triangle{}));
}

TEST(HashTableTests, MultipleTrianglesInOneStlAreAllLookedUp) {
	TemporaryStlFile file(
		"solid multiple\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n"
		" outer loop\n  vertex 5 5 0\n  vertex 6 5 0\n  vertex 5 6 0\n endloop\n"
		"endsolid multiple\n");
	HashTable table(1'000'000);
	table.Construct(file.path().string());
	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
	EXPECT_TRUE(table.Lookup(BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0)));
}

TEST(HashTableTests, OneBucketCollisionDoesNotRetainSecondTriangle) {
	TemporaryStlFile file(
		"solid collision\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n"
		" outer loop\n  vertex 5 5 0\n  vertex 6 5 0\n  vertex 5 6 0\n endloop\n"
		"endsolid collision\n");
	HashTable table(1);
	table.Construct(file.path().string());
	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
	EXPECT_FALSE(table.Lookup(BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0)));
}

TEST(HashTableTests, OneBucketCollisionRetainsTheFirstTriangleInFileOrder) {
	TemporaryStlFile file(
		"solid reversed_collision\n"
		" outer loop\n  vertex 5 5 0\n  vertex 6 5 0\n  vertex 5 6 0\n endloop\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n"
		"endsolid reversed_collision\n");
	HashTable table(1);
	const Triangle firstTriangle = BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0);
	const Triangle secondTriangle = BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0);

	table.Construct(file.path().string());
	EXPECT_TRUE(table.Lookup(firstTriangle));
	EXPECT_FALSE(table.Lookup(secondTriangle));
}

TEST(HashTableTests, ReconstructingOneBucketTableReplacesPreviousCollisionOccupant) {
	TemporaryStlFile first(
		"solid first\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n"
		"endsolid first\n");
	TemporaryStlFile second(
		"solid second\n"
		" outer loop\n  vertex 5 5 0\n  vertex 6 5 0\n  vertex 5 6 0\n endloop\n"
		"endsolid second\n");
	HashTable table(1);
	const Triangle firstTriangle = BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0);
	const Triangle secondTriangle = BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0);

	table.Construct(first.path().string());
	ASSERT_TRUE(table.Lookup(firstTriangle));
	EXPECT_FALSE(table.Lookup(secondTriangle));

	table.Construct(second.path().string());
	EXPECT_FALSE(table.Lookup(firstTriangle));
	EXPECT_TRUE(table.Lookup(secondTriangle));
}

TEST(HashTableTests, DuplicateStlFacetsRemainLookupable) {
	TemporaryStlFile file(
		"solid duplicates\n"
		" outer loop\n  vertex 0 0 0\n  vertex 2 0 0\n  vertex 0 2 0\n endloop\n"
		" outer loop\n  vertex 0 2 0\n  vertex 0 0 0\n  vertex 2 0 0\n endloop\n"
		"endsolid duplicates\n");
	HashTable table(1'000'000);
	table.Construct(file.path().string());
	EXPECT_TRUE(table.Lookup(BuildTriangle(2, 0, 0, 0, 2, 0, 0, 0, 0)));
}

TEST(HashTableTests, DefaultTriangleIsRejectedInEmptyTable) {
	TemporaryStlFile empty("solid empty\nendsolid empty\n");
	HashTable table(1'024);
	table.Construct(empty.path().string());
	const Triangle defaultTriangle;
	EXPECT_FALSE(table.Lookup(defaultTriangle));
}

TEST(HashTableTests, WavyFixtureLookupSucceedsAfterQueryNormalization) {
	HashTable table(1'000'000);
	table.Construct(WavySurfacePath().string());
	const Triangle reordered = BuildTriangle(
		1.0, 1.0, 0.6646931,
		0.0, 0.0, 0.0,
		1.0, 0.0, 0.6661729);
	EXPECT_TRUE(table.Lookup(reordered));
}

TEST(HashTableTests, WavyFixtureReturnsFalseForAbsentTriangle) {
	HashTable table(1'000'000);
	table.Construct(WavySurfacePath().string());
	const Triangle missing = BuildTriangle(9, 9, 9, 9, 9, 9.1, 9, 9.1, 9);
	EXPECT_FALSE(table.Lookup(missing));
}

TEST(TriangleParsingTests, ParsesVerySmallFiniteCoordinates) {
	const Triangle triangle = ReadTriangle(
		"vertex 1e-300 -2e-300 3e-300\n"
		"vertex 4e-300 -5e-300 6e-300\n"
		"vertex 7e-300 -8e-300 9e-300\n");

	std::array<Point3, 3> points{ triangle[0], triangle[1], triangle[2] };
	std::sort(points.begin(), points.end(), [](const Point3& a, const Point3& b) {
		return a.x < b.x;
	});
	for (std::size_t i = 0; i < points.size(); ++i) {
		const double scale = static_cast<double>(i * 3);
		EXPECT_DOUBLE_EQ(points[i].x, (scale + 1.0) * 1e-300);
		EXPECT_DOUBLE_EQ(points[i].y, -(scale + 2.0) * 1e-300);
		EXPECT_DOUBLE_EQ(points[i].z, (scale + 3.0) * 1e-300);
	}
}

TEST(TriangleParsingTests, MissingCoordinatesThrowSystemError) {
	EXPECT_THROW(ReadTriangle("vertex \n"), std::system_error);
}

TEST(HashTests, NearbyCoordinatesInSameQuantizationCellHashIdentically) {
	const Point3 original{ 1.0, -2.0, 3.0 };
	const Point3 nearby{ 1.0 + EPSILON / 10.0, -2.0, 3.0 };
	EXPECT_EQ(hashPoint(original, EPSILON), hashPoint(nearby, EPSILON));
}

TEST(HashTests, PointAndTriangleEqualityAgreeWithDefaultHashQuantization) {
	const Point3 first{ 1.0000001, -2.0000001, 3.0000001 };
	const Point3 sameCell{ 1.0000004, -2.0000004, 3.0000004 };
	const Point3 adjacentCell{ 1.0000006, -2.0000006, 3.0000006 };
	EXPECT_EQ(first, sameCell);
	EXPECT_EQ(hashPoint(first, EPSILON), hashPoint(sameCell, EPSILON));
	EXPECT_NE(first, adjacentCell);

	const Triangle firstTriangle{ first, Point3{ 4.0, 0.0, 0.0 }, Point3{ 0.0, 5.0, 0.0 } };
	const Triangle sameCellTriangle{ sameCell, Point3{ 4.0, 0.0, 0.0 }, Point3{ 0.0, 5.0, 0.0 } };
	EXPECT_EQ(firstTriangle, sameCellTriangle);
	EXPECT_EQ(hashTriangle(firstTriangle[0], firstTriangle[1], firstTriangle[2]),
		hashTriangle(sameCellTriangle[0], sameCellTriangle[1], sameCellTriangle[2]));
}

TEST(HashTests, TriangleHashIsBoundedForSeveralTableSizes) {
	const Point3 a{ -13.75, 0.125, 22.5 };
	const Point3 b{ 4.5, -7.25, 8.0 };
	const Point3 c{ 9.125, 10.25, -11.5 };
	for (const std::uint32_t size : { 1u, 2u, 3u, 17u, 255u, 4096u, 1'000'000u })
		EXPECT_LT(hashTriangle(a, b, c, size), size);
}

TEST(HashTests, TriangleHashStaysInRangeNearMaximumTableSize) {
	const Point3 a{ -13.75, 0.125, 22.5 };
	const Point3 b{ 4.5, -7.25, 8.0 };
	const Point3 c{ 9.125, 10.25, -11.5 };
	for (const std::uint32_t size : { 0x80000000u, UINT32_MAX }) {
		const std::uint32_t hash = hashTriangle(a, b, c, size);
		EXPECT_LT(hash, size);
		EXPECT_EQ(hash, hashTriangle(a, b, c, size));
	}
}

TEST(HashTableTests, NonVertexStlLinesAreIgnored) {
	TemporaryStlFile file(
		"solid ignored\n"
		" facet normal 0 0 1\n"
		" endfacet\n"
		" outer loop\n"
		"  vertex 0 0 0\n"
		"  vertex 1 0 0\n"
		"  vertex 0 1 0\n"
		" endloop\n"
		"endsolid ignored\n");
	HashTable table(1'000'000);
	table.Construct(file.path().string());
	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
	EXPECT_FALSE(table.Lookup(BuildTriangle(99, 99, 99, 98, 99, 99, 99, 98, 99)));
}

TEST(HashTableTests, InterleavedNonVertexRecordPreventsIntendedTriangleLookup) {
	TemporaryStlFile file(
		"solid interleaved_records\n"
		" outer loop\n"
		"  vertex 0 0 0\n"
		"  facet normal 0 0 1\n"
		"  vertex 1 0 0\n"
		"  vertex 0 1 0\n"
		"  endloop\n"
		"endsolid interleaved_records\n");
	HashTable table(1'000'000);

	ASSERT_NO_THROW(table.Construct(file.path().string()));
	// Parsing stops at the interleaved record, leaving one real vertex plus two default origins;
	// the trailing vertex lines are ignored by the outer scan.
	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 0, 0, 0, 0, 0, 0)));
	EXPECT_FALSE(table.Lookup(BuildTriangle(0, 0, 0, 0, 0, 0, 1, 0, 0)));
	EXPECT_FALSE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
	EXPECT_FALSE(table.Lookup(BuildTriangle(99, 99, 99, 98, 99, 99, 99, 98, 99)));
}

TEST(HashTableTests, MalformedVertexRecordThrowsAfterPreservingParsedFacets) {
	TemporaryStlFile file(
		"solid malformed_vertex\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n"
		" outer loop\n  vertex invalid 2 2\n endloop\n"
		"endsolid malformed_vertex\n");
	HashTable table(1'000'000);

	EXPECT_THROW(table.Construct(file.path().string()), std::system_error);
	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
	EXPECT_FALSE(table.Lookup(BuildTriangle(2, 2, 2, 3, 2, 2, 2, 3, 2)));
}

TEST(HashTableTests, MalformedReconstructionLeavesOnlyItsSuccessfullyParsedPrefix) {
	TemporaryStlFile original(
		"solid original\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n"
		"endsolid original\n");
	TemporaryStlFile malformedReplacement(
		"solid replacement\n"
		" outer loop\n  vertex 5 5 0\n  vertex 6 5 0\n  vertex 5 6 0\n endloop\n"
		" outer loop\n  vertex invalid 7 7\n endloop\n"
		"endsolid replacement\n");
	HashTable table(1);
	const Triangle originalTriangle = BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0);
	const Triangle parsedReplacement = BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0);

	table.Construct(original.path().string());
	ASSERT_TRUE(table.Lookup(originalTriangle));

	EXPECT_THROW(table.Construct(malformedReplacement.path().string()), std::system_error);
	EXPECT_FALSE(table.Lookup(originalTriangle));
	EXPECT_TRUE(table.Lookup(parsedReplacement));
}

TEST(HashTableTests, MalformedLaterRecordDoesNotRemoveEarlierInsertedTriangle) {
	TemporaryStlFile file(
		"solid partial\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n"
		" outer loop\n  vertex 2 2 2\n  vertex 3 2 2\n  invalid 2 3 2\n endloop\n"
		"endsolid partial\n");
	HashTable table(1'000'000);
	EXPECT_NO_THROW(table.Construct(file.path().string()));
	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
}

TEST(HashTableTests, MalformedFacetRecordDoesNotCompleteATriangle) {
	TemporaryStlFile file(
		"solid malformed_facet\n"
		" outer loop\n"
		"  vertex 2 2 2\n"
		"  vertex 3 2 2\n"
		"  invalid 2 3 2\n"
		" endloop\n"
		"endsolid malformed_facet\n");
	HashTable table(1'000'000);
	EXPECT_NO_THROW(table.Construct(file.path().string()));
	EXPECT_FALSE(table.Lookup(BuildTriangle(2, 2, 2, 3, 2, 2, 2, 3, 2)));
}

TEST(HashTableTests, LookupUsesQuantizedEqualityAcrossCellBoundaries) {
	TemporaryStlFile file(
		"solid quantized_cells\n"
		" outer loop\n  vertex 0 0 0\n  vertex 0 1 0\n  vertex 1.0000001 0 0\n endloop\n"
		"endsolid quantized_cells\n");
	HashTable table(1'000'000);
	table.Construct(file.path().string());

	const Triangle sameCell = BuildTriangle(0, 0, 0, 0, 1, 0, 1.0000004, 0, 0);
	const Triangle adjacentCell = BuildTriangle(0, 0, 0, 0, 1, 0, 1.0000006, 0, 0);
	EXPECT_TRUE(table.Lookup(sameCell));
	EXPECT_FALSE(table.Lookup(adjacentCell));
}

TEST(HashTableTests, WithinQuantizedCellLookupWorksForEachVertexCoordinate) {
	TemporaryStlFile file(
		"solid tolerance_axes\n"
		" outer loop\n  vertex 0 0 0\n  vertex 0 1 0\n  vertex 1 0 0\n endloop\n"
		"endsolid tolerance_axes\n");
	HashTable table(1'000'000);
	table.Construct(file.path().string());

	const Triangle firstVertex = BuildTriangle(0, 0, EPSILON / 10.0, 0, 1, 0, 1, 0, 0);
	const Triangle secondVertex = BuildTriangle(0, 0, 0, 0, 1.0 + EPSILON / 10.0, 0, 1, 0, 0);
	const Triangle thirdVertex = BuildTriangle(0, 0, 0, 0, 1, 0, 1.0 + EPSILON / 10.0, 0, 0);
	EXPECT_TRUE(table.Lookup(firstVertex));
	EXPECT_TRUE(table.Lookup(secondVertex));
	EXPECT_TRUE(table.Lookup(thirdVertex));
}

TEST(HashTableTests, ConstructsAndLooksUpScientificNotationWithFlexibleWhitespace) {
	TemporaryStlFile file(
		"solid formatted\n\n"
		"\touter loop\n"
		"\t\tvertex 1.25e+1 -2.5e-1 3.0\n"
		"\t\tvertex 1.325e+1 -2.5e-1 3.0\n"
		"\t\tvertex 1.225e+1 7.5e-1 3.0\n"
		"\tendloop\n"
		"endsolid formatted\n");
	HashTable table(4'096);
	table.Construct(file.path().string());
	EXPECT_TRUE(table.Lookup(BuildTriangle(
		12.5, -0.25, 3.0,
		13.25, -0.25, 3.0,
		12.25, 0.75, 3.0)));
}

TEST(HashTableTests, ConstructsAndLooksUpStlWithoutFinalNewline) {
	TemporaryStlFile file(
		"solid no_final_newline\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n"
		"endsolid no_final_newline");
	HashTable table(1'000'000);
	table.Construct(file.path().string());
	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
}

TEST(Point3Tests, NanCoordinatesAreNotEqualOrOrdered) {
	const Point3 finite{ 1.0, 2.0, 3.0 };
	const Point3 nanX{ std::numeric_limits<double>::quiet_NaN(), 2.0, 3.0 };
	const Point3 nanY{ 1.0, std::numeric_limits<double>::quiet_NaN(), 3.0 };
	const Point3 nanZ{ 1.0, 2.0, std::numeric_limits<double>::quiet_NaN() };

	EXPECT_FALSE(finite == nanX);
	EXPECT_FALSE(finite == nanY);
	EXPECT_FALSE(finite == nanZ);
	EXPECT_FALSE(nanX < finite);
	EXPECT_FALSE(finite < nanX);
}

TEST(TriangleTests, NormalizeProducesDeterministicLexicographicVertices) {
	Triangle triangle;
	triangle[0] = Point3{ 3.0, -1.0, 2.0 };
	triangle[1] = Point3{ -1.0, 4.0, 5.0 };
	triangle[2] = Point3{ -1.0, 2.0, 9.0 };

	triangle.Normalize();

	EXPECT_EQ(triangle[0], (Point3{ -1.0, 2.0, 9.0 }));
	EXPECT_EQ(triangle[1], (Point3{ -1.0, 4.0, 5.0 }));
	EXPECT_EQ(triangle[2], (Point3{ 3.0, -1.0, 2.0 }));
}

TEST(TriangleParsingTests, IgnoresTrailingTextAfterTheThirdCoordinate) {
	const Triangle triangle = ReadTriangle(
		"vertex 1 2 3 trailing\n"
		"vertex 4 5 6suffix\n"
		"vertex 7 8 9e\n");

	EXPECT_DOUBLE_EQ(triangle[0].z, 3.0);
	EXPECT_DOUBLE_EQ(triangle[1].z, 6.0);
	EXPECT_DOUBLE_EQ(triangle[2].z, 9.0);
}

TEST(HashTests, QuantizationHandlesNegativeZeroAndExactToleranceBoundary) {
	EXPECT_EQ(quantize(-0.0, 1e-6), 0);
	EXPECT_EQ(quantize(-1e-6, 1e-6), -1);
	EXPECT_EQ(quantize(1e-6, 1e-6), 1);
	EXPECT_EQ(quantize(-1.5e-6, 1e-6), quantize(-1.5001e-6, 1e-6));
}

TEST(HashTests, Mix64HasStableIndependentLookupSeeds) {
	const std::uint64_t seed = mix64(0x123456789ABCDEF0ULL);
	EXPECT_EQ(seed, mix64(0x123456789ABCDEF0ULL));
	EXPECT_NE(seed, mix64(0x123456789ABCDEF1ULL));
	EXPECT_EQ(mix64(0), mix64(0));
}

TEST(HashTests, CustomToleranceSeparatesAndGroupsCoordinatesDeterministically) {
	const Point3 coarseA{ 1.0001, -2.0002, 3.0003 };
	const Point3 coarseB{ 1.00049, -2.00049, 3.00049 };
	const Point3 fineA{ 1.0000001, -2.0000002, 3.0000003 };
	const Point3 fineB{ 1.0000008, -2.0000009, 3.0000008 };

	EXPECT_EQ(hashPoint(coarseA, 1e-3), hashPoint(coarseB, 1e-3));
	EXPECT_NE(hashPoint(fineA, 1e-6), hashPoint(fineB, 1e-6));
}

TEST(HashTests, CustomToleranceTriangleHashPreservesSameCellAndPermutationInvariants) {
	constexpr double tolerance = 1e-2;
	constexpr std::uint32_t tableSize = 4093;
	const Point3 a{ 1.001, -2.001, 3.001 };
	const Point3 b{ 4.001, 5.001, -6.001 };
	const Point3 c{ -7.001, 8.001, 9.001 };
	const Point3 sameCellA{ 1.002, -2.002, 3.002 };
	const Point3 sameCellB{ 4.002, 5.002, -6.002 };
	const Point3 sameCellC{ -7.002, 8.002, 9.002 };

	const std::uint32_t expected = hashTriangle(a, b, c, tableSize, tolerance);
	EXPECT_EQ(expected, hashTriangle(b, c, a, tableSize, tolerance));
	EXPECT_EQ(expected, hashTriangle(c, a, b, tableSize, tolerance));
	EXPECT_EQ(expected, hashTriangle(sameCellA, sameCellB, sameCellC, tableSize, tolerance));
	EXPECT_LT(expected, tableSize);
}

TEST(HashTests, ZeroTableSizeAndRepeatedPointsHaveStableHashes) {
	const Point3 origin;
	EXPECT_EQ(hashTriangle(origin, origin, origin, 0), 0u);

	const Point3 repeated{ 4.0, 5.0, 6.0 };
	EXPECT_EQ(hashTriangle(repeated, repeated, repeated, 4096),
		hashTriangle(repeated, repeated, repeated, 4096));
	EXPECT_LT(hashTriangle(repeated, repeated, repeated, 4096), 4096u);
}

TEST(HashTableTests, ExactNegativeToleranceBoundaryMatchesSameQuantizedCell) {
	TemporaryStlFile file(
		"solid negative_boundary\n"
		" outer loop\n  vertex -1.000000e+00 -2.000000e+00 -3.000000e+00\n"
		"  vertex -1.500000e+00 -2.000000e+00 -3.000000e+00\n"
		"  vertex -1.000000e+00 -2.500000e+00 -3.000000e+00\n endloop\n"
		"endsolid negative_boundary\n");
	HashTable table(4'096);
	table.Construct(file.path().string());

	const Triangle exactNegativeBoundary = BuildTriangle(
		-1.0000004, -2.0000004, -3.0000004,
		-1.5000004, -2.0000004, -3.0000004,
		-1.0000004, -2.5000004, -3.0000004);
	const Triangle outsideNegativeBoundary = BuildTriangle(
		-1.0000006, -2.0000004, -3.0000004,
		-1.5000004, -2.0000004, -3.0000004,
		-1.0000004, -2.5000004, -3.0000004);

	EXPECT_TRUE(table.Lookup(exactNegativeBoundary));
	EXPECT_FALSE(table.Lookup(outsideNegativeBoundary));
}

TEST(HashTableTests, MalformedFirstReconstructionClearsPreviousContents) {
	TemporaryStlFile original(
		"solid original\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n"
		"endsolid original\n");
	TemporaryStlFile malformedReplacement(
		"solid malformed_replacement\n"
		" outer loop\n  vertex invalid 5 5\n endloop\n"
		"endsolid malformed_replacement\n");
	HashTable table(1'000'000);
	const Triangle originalTriangle = BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0);

	table.Construct(original.path().string());
	ASSERT_TRUE(table.Lookup(originalTriangle));

	EXPECT_THROW(table.Construct(malformedReplacement.path().string()), std::system_error);
	EXPECT_FALSE(table.Lookup(originalTriangle));
	EXPECT_FALSE(table.Lookup(BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0)));
}

TEST(HashTableTests, NearAndOutsideToleranceRemainDistinctAcrossAllAxes) {
	TemporaryStlFile file(
		"solid axes\n"
		" outer loop\n  vertex 10 20 30\n  vertex 11 20 30\n  vertex 10 21 30\n endloop\n"
		"endsolid axes\n");
	HashTable table(1'000'000);
	table.Construct(file.path().string());

	const Triangle inside = BuildTriangle(
		10.0 - EPSILON / 10.0, 20.0, 30.0,
		11.0, 20.0, 30.0,
		10.0, 21.0, 30.0);
	const Triangle outside = BuildTriangle(
		10.0 - EPSILON * 2.0, 20.0, 30.0,
		11.0, 20.0, 30.0,
		10.0, 21.0, 30.0);
	EXPECT_TRUE(table.Lookup(inside));
	EXPECT_FALSE(table.Lookup(outside));
}

TEST(ParseResultTests, SuccessfulConversionPreservesPointerAndErrorCode) {
	const std::string input = "12.5suffix";
	double value = 0.0;
	const std::from_chars_result conversion = std::from_chars(input.data(), input.data() + input.size(), value);
	const ParseResult result(conversion);

	EXPECT_DOUBLE_EQ(value, 12.5);
	EXPECT_EQ(result.ptr, input.data() + 4);
	EXPECT_EQ(result.ec, std::errc{});
}

TEST(ParseResultTests, ConversionFailuresPreserveTheirErrorCodes) {
	for (const std::string input : { std::string("invalid"), std::string("1e9999") }) {
		double value = 0.0;
		const std::from_chars_result conversion = std::from_chars(input.data(), input.data() + input.size(), value);
		ASSERT_NE(conversion.ec, std::errc{});
		try {
			const ParseResult result(conversion);
			FAIL() << "Expected system_error for " << input;
		}
		catch (const std::system_error& error) {
			EXPECT_EQ(error.code(), std::make_error_code(conversion.ec));
		}
	}
}

TEST(TriangleTests, NormalizeIsIdempotentAndDoesNotDiscardCoordinates) {
	Triangle triangle{ Point3{ 4, 5, 6 }, Point3{ -1, 2, 3 }, Point3{ 0, -2, 8 } };
	triangle.Normalize();
	const Triangle expected{ Point3{ -1, 2, 3 }, Point3{ 0, -2, 8 }, Point3{ 4, 5, 6 } };
	const auto expectExactCoordinates = [](const Triangle& actual, const Triangle& expectedTriangle) {
		for (std::size_t index = 0; index < actual.size(); ++index) {
			EXPECT_DOUBLE_EQ(actual[index].x, expectedTriangle[index].x);
			EXPECT_DOUBLE_EQ(actual[index].y, expectedTriangle[index].y);
			EXPECT_DOUBLE_EQ(actual[index].z, expectedTriangle[index].z);
		}
	};
	expectExactCoordinates(triangle, expected);
	triangle.Normalize();
	expectExactCoordinates(triangle, expected);
}

TEST(TriangleParsingTests, LongVertexLinesUseEachLinesOwnBounds) {
	const Triangle triangle = ReadTriangle(
		"vertex 3.0000000000000000 4.0000000000000000 5.0000000000000000\n"
		"vertex -1.2500000000000000 -2.5000000000000000 -3.7500000000000000\n"
		"vertex 0.1250000000000000 0.2500000000000000 0.5000000000000000\n");

	EXPECT_DOUBLE_EQ(triangle[0].x, -1.25);
	EXPECT_DOUBLE_EQ(triangle[0].y, -2.5);
	EXPECT_DOUBLE_EQ(triangle[0].z, -3.75);
	EXPECT_DOUBLE_EQ(triangle[1].x, 0.125);
	EXPECT_DOUBLE_EQ(triangle[1].y, 0.25);
	EXPECT_DOUBLE_EQ(triangle[1].z, 0.5);
	EXPECT_DOUBLE_EQ(triangle[2].x, 3.0);
	EXPECT_DOUBLE_EQ(triangle[2].y, 4.0);
	EXPECT_DOUBLE_EQ(triangle[2].z, 5.0);
}

TEST(TriangleParsingTests, ConsecutiveTrianglesDoNotConsumeEachOthersVertices) {
	// Each facet must be closed by a non-vertex line (normally endloop); that line is consumed.
	TemporaryStlFile file(
		"vertex 2 0 0\nvertex 0 0 0\nvertex 1 0 0\nendloop\n"
		"vertex 5 0 0\nvertex 3 0 0\nvertex 4 0 0\nendloop\n");
	std::ifstream stream(file.path());
	ASSERT_TRUE(stream.is_open());
	Triangle first;
	Triangle second;
	GetTriangle(stream, first);
	GetTriangle(stream, second);

	EXPECT_EQ(first, BuildTriangle(0, 0, 0, 1, 0, 0, 2, 0, 0));
	EXPECT_EQ(second, BuildTriangle(3, 0, 0, 4, 0, 0, 5, 0, 0));
}

TEST(TriangleParsingTests, LastVertexMayEndAtEndOfFile) {
	const Triangle triangle = ReadTriangle("vertex 2 0 0\nvertex 0 0 0\nvertex 1 0 0");
	EXPECT_EQ(triangle, BuildTriangle(0, 0, 0, 1, 0, 0, 2, 0, 0));
}

TEST(HashTests, StructuredPointAndTriangleInputsDistributeAcrossBuckets) {
	constexpr std::size_t sampleCount = 65'536;
	constexpr std::size_t bucketCount = 4'096;

	const auto expectDistribution = [](const auto& bucketFor) {
		std::array<std::uint32_t, bucketCount> occupancy{};
		for (std::size_t index = 0; index < sampleCount; ++index)
			++occupancy[bucketFor(index)];

		const auto emptyBuckets = std::count(occupancy.begin(), occupancy.end(), 0u);
		const auto maximumOccupancy = *std::max_element(occupancy.begin(), occupancy.end());
		EXPECT_EQ(emptyBuckets, 0);
		EXPECT_LE(maximumOccupancy, 64u);
	};

	expectDistribution([](std::size_t index) {
		const double coordinate = static_cast<double>(index % 1'000'000) * 1e-6;
		const Point3 point{ coordinate, -coordinate * 0.75, coordinate * 1.25 };
		return static_cast<std::size_t>(hashPoint(point, EPSILON) % bucketCount);
	});
	expectDistribution([](std::size_t index) {
		const double coordinate = static_cast<double>(index % 1'000'000) * 1e-6;
		const Point3 a{ coordinate, coordinate * 0.25, -coordinate * 0.5 };
		const Point3 b{ coordinate + 1.0, -coordinate * 0.75, coordinate * 1.25 };
		const Point3 c{ -coordinate, coordinate * 0.5, coordinate + 2.0 };
		return static_cast<std::size_t>(hashTriangle(a, b, c, static_cast<std::uint32_t>(bucketCount)));
	});
}

// ---------------------------------------------------------------------------------------------
// Compile-time contracts of the public types.
// ---------------------------------------------------------------------------------------------

static_assert(sizeof(Point3) == 3 * sizeof(double));
static_assert(sizeof(Triangle) == 3 * sizeof(Point3));
static_assert(std::is_aggregate_v<Point3>);
static_assert(std::is_aggregate_v<Triangle>);
static_assert(std::is_trivially_copyable_v<Point3>);
static_assert(std::is_trivially_copyable_v<Triangle>);
static_assert(!std::is_copy_constructible_v<HashTable>);
static_assert(!std::is_move_constructible_v<HashTable>);
static_assert(!std::is_copy_assignable_v<HashTable>);
static_assert(!std::is_move_assignable_v<HashTable>);
static_assert(std::is_constructible_v<HashTable, std::uint32_t>);
static_assert(!std::is_convertible_v<std::uint32_t, HashTable>);
static_assert(static_cast<std::size_t>(VERTEX_LEN) == std::string_view(VERTEX_STR).size());
static_assert(TRIANGLE_VERTEX_COUNT == 3);
static_assert(EPSILON == 1e-6);

namespace {

bool SamePointBits(const Point3& a, const Point3& b) {
	return std::memcmp(&a, &b, sizeof(Point3)) == 0;
}

std::vector<Point3> QuantizationGrid() {
	// Quantized cells (tolerance 1e-6): -1, 0, 1 and 1, so the grid has ties and distinct cells.
	const std::array<double, 4> values{ -1e-6, 0.4e-6, 0.6e-6, 1e-6 };
	std::vector<Point3> points;
	for (const double x : values)
		for (const double y : values)
			for (const double z : values)
				points.push_back(Point3{ x, y, z });
	return points;
}

struct OracleComparison {
	std::size_t hits = 0;
	std::size_t occupiedSlots = 0;
};

// Builds a table from `stored`, replays every probe against both the table and the independent
// oracle, and reports how many probes were hits.
OracleComparison CompareTableAgainstOracle(std::uint32_t tableSize,
	const std::vector<Triangle>& stored, const std::vector<Triangle>& probes) {
	TemporaryStlFile file(BuildStl(stored));
	HashTable table(tableSize);
	table.Construct(file.path().string());

	OracleTable oracle(tableSize);
	for (const Triangle& triangle : stored)
		oracle.Insert(triangle);

	OracleComparison comparison;
	comparison.occupiedSlots = oracle.OccupiedSlots();
	for (const Triangle& probe : probes) {
		const bool expected = oracle.Contains(probe);
		EXPECT_EQ(table.Lookup(probe), expected);
		if (expected)
			++comparison.hits;
	}
	return comparison;
}

Triangle PerturbCoordinate(Triangle triangle, std::size_t coordinate, double delta) {
	Point3& point = triangle[coordinate / 3];
	switch (coordinate % 3) {
	case 0: point.x += delta; break;
	case 1: point.y += delta; break;
	default: point.z += delta; break;
	}
	triangle.Normalize();
	return triangle;
}

} // namespace

// ---------------------------------------------------------------------------------------------
// GetTriangle: stream contract of the record-oriented parser.
// ---------------------------------------------------------------------------------------------

TEST(TriangleParsingTests, ConsumesTerminatorLineAndLeavesStreamAtNextRecord) {
	StlStream input(
		"vertex 2 0 0\nvertex 0 0 0\nvertex 1 0 0\nendloop\nendfacet\n");
	Triangle triangle;

	GetTriangle(input.stream(), triangle);

	EXPECT_EQ(triangle, BuildTriangle(0, 0, 0, 1, 0, 0, 2, 0, 0));
	EXPECT_EQ(input.NextLine(), "endfacet");
}

TEST(TriangleParsingTests, ConsumesWhateverNonVertexLineEndsTheVertexRun) {
	StlStream input("vertex 1 0 0\nvertex 2 0 0\nvertex 3 0 0\nanything at all\nendfacet\n");
	Triangle triangle;

	GetTriangle(input.stream(), triangle);

	EXPECT_EQ(input.NextLine(), "endfacet");
}

TEST(TriangleParsingTests, ConsecutiveFacetBlocksParseIndependently) {
	StlStream input(
		"outer loop\nvertex 2 0 0\nvertex 0 0 0\nvertex 1 0 0\nendloop\n"
		"outer loop\nvertex 5 0 0\nvertex 3 0 0\nvertex 4 0 0\nendloop\n");
	Triangle first;
	Triangle second;

	EXPECT_EQ(input.NextLine(), "outer loop");
	GetTriangle(input.stream(), first);
	EXPECT_EQ(input.NextLine(), "outer loop");
	GetTriangle(input.stream(), second);

	EXPECT_EQ(first, BuildTriangle(0, 0, 0, 1, 0, 0, 2, 0, 0));
	EXPECT_EQ(second, BuildTriangle(3, 0, 0, 4, 0, 0, 5, 0, 0));
}

TEST(TriangleParsingTests, LeadingWhitespaceAndBlankLinesBetweenRecordsAreSkipped) {
	const Triangle triangle = ReadTriangle(
		"\n\n   \t vertex 7 8 9\n\n\t  vertex 1 2 3\n    \n   vertex 4 5 6\n  endloop\n");
	EXPECT_EQ(triangle, BuildTriangle(1, 2, 3, 4, 5, 6, 7, 8, 9));
}

TEST(TriangleParsingTests, TabsMayBeUsedAsTheSingleSeparator) {
	const Triangle triangle = ReadTriangle(
		"vertex\t1\t2\t3\nvertex\t4\t5\t6\nvertex\t7\t8\t9\nendloop\n");
	EXPECT_EQ(triangle, BuildTriangle(1, 2, 3, 4, 5, 6, 7, 8, 9));
}

TEST(TriangleParsingTests, CrLfLineEndingsAreAccepted) {
	const Triangle triangle = ReadTriangle(
		"vertex 1 2 3\r\nvertex 4 5 6\r\nvertex 7 8 9\r\nendloop\r\n");
	EXPECT_EQ(triangle, BuildTriangle(1, 2, 3, 4, 5, 6, 7, 8, 9));
}

TEST(TriangleParsingTests, EmptyStreamLeavesTriangleUnchanged) {
	StlStream input("");
	Triangle triangle = BuildTriangle(1, 2, 3, 4, 5, 6, 7, 8, 9);

	EXPECT_NO_THROW(GetTriangle(input.stream(), triangle));

	EXPECT_EQ(triangle, BuildTriangle(1, 2, 3, 4, 5, 6, 7, 8, 9));
	EXPECT_TRUE(input.stream().eof());
}

TEST(TriangleParsingTests, ZeroVertexRecordsOnlyConsumeTheTerminatorAndNormalize) {
	StlStream input("endloop\nendfacet\n");
	Triangle triangle{ Point3{ 3, 0, 0 }, Point3{ 1, 0, 0 }, Point3{ 2, 0, 0 } };

	GetTriangle(input.stream(), triangle);

	EXPECT_EQ(triangle, BuildTriangle(1, 0, 0, 2, 0, 0, 3, 0, 0));
	EXPECT_EQ(input.NextLine(), "endfacet");
}

TEST(TriangleParsingTests, MissingTrailingVerticesKeepStaleSlotValuesFromPreviousFacet) {
	StlStream input("vertex 1 2 3\nendloop\n");
	Triangle triangle{ Point3{ 7, 7, 7 }, Point3{ 8, 8, 8 }, Point3{ 9, 9, 9 } };

	GetTriangle(input.stream(), triangle);

	// Slot 0 is overwritten; slots 1 and 2 are inherited from the caller's triangle.
	EXPECT_EQ(triangle, BuildTriangle(1, 2, 3, 8, 8, 8, 9, 9, 9));
}

TEST(TriangleParsingTests, FacetParsedIntoReusedTriangleOverwritesAllThreeSlots) {
	StlStream input("vertex 1 2 3\nvertex 4 5 6\nvertex 7 8 9\nendloop\n");
	Triangle triangle{ Point3{ 70, 70, 70 }, Point3{ 80, 80, 80 }, Point3{ 90, 90, 90 } };

	GetTriangle(input.stream(), triangle);

	EXPECT_EQ(triangle, BuildTriangle(1, 2, 3, 4, 5, 6, 7, 8, 9));
}

TEST(TriangleParsingTests, ErrorCodesDistinguishMalformedFromOutOfRangeNumbers) {
	const auto errorCodeFor = [](const std::string& contents) {
		try {
			ReadTriangle(contents);
		}
		catch (const std::system_error& error) {
			return error.code();
		}
		return std::error_code();
	};

	EXPECT_EQ(errorCodeFor("vertex abc 0 0\n"), std::make_error_code(std::errc::invalid_argument));
	EXPECT_EQ(errorCodeFor("vertex 0 abc 0\n"), std::make_error_code(std::errc::invalid_argument));
	EXPECT_EQ(errorCodeFor("vertex 0 0 abc\n"), std::make_error_code(std::errc::invalid_argument));
	EXPECT_EQ(errorCodeFor("vertex 1e9999 0 0\n"), std::make_error_code(std::errc::result_out_of_range));
	EXPECT_EQ(errorCodeFor("vertex 0 -1e9999 0\n"), std::make_error_code(std::errc::result_out_of_range));
}

TEST(TriangleParsingTests, ExceptionLeavesStreamAfterTheOffendingLine) {
	StlStream input("vertex 1 2 3\nvertex bad 0 0\nvertex 4 5 6\n");
	Triangle triangle;

	EXPECT_THROW(GetTriangle(input.stream(), triangle), std::system_error);
	EXPECT_EQ(input.NextLine(), "vertex 4 5 6");
}

TEST(TriangleParsingTests, CoordinatesRoundTripBitExactlyThroughShortestFormat) {
	const std::vector<double> values{
		0.1, 1.0 / 3.0, -123456.789012345, 1e12, -1e12, 123456789.123456789,
		5e-324, std::numeric_limits<double>::min(), -0.0, 0.0 };

	for (const double value : values) {
		const Point3 expected{ value, -value, value / 3.0 };
		const Triangle parsed = ReadTriangle(VertexRecord(expected) + "endloop\n");

		const bool found = std::any_of(parsed.begin(), parsed.end(),
			[&](const Point3& point) { return SamePointBits(point, expected); });
		EXPECT_TRUE(found) << "value " << FormatDouble(value);
	}
}

TEST(TriangleParsingTests, NegativeZeroKeepsItsSignBit) {
	const Triangle parsed = ReadTriangle("vertex -0 -0.0 -0e0\nendloop\n");
	const bool found = std::any_of(parsed.begin(), parsed.end(), [](const Point3& point) {
		return std::signbit(point.x) && std::signbit(point.y) && std::signbit(point.z);
	});
	EXPECT_TRUE(found);
}

// Characterization of current parser limitations. These pin today's behavior so that any change to
// the parser is a conscious one.

TEST(TriangleParsingTests, DoubleSpaceSeparatorsAreRejected) {
	EXPECT_THROW(ReadTriangle("vertex  1 2 3\nendloop\n"), std::system_error);
	EXPECT_THROW(ReadTriangle("vertex 1  2 3\nendloop\n"), std::system_error);
	EXPECT_THROW(ReadTriangle("vertex 1 2   3\nendloop\n"), std::system_error);
}

TEST(TriangleParsingTests, LeadingPlusSignIsRejected) {
	EXPECT_THROW(ReadTriangle("vertex +1 2 3\nendloop\n"), std::system_error);
	EXPECT_NO_THROW(ReadTriangle("vertex 1 2 3e+0\nendloop\n"));
}

TEST(TriangleParsingTests, KeywordsAreCaseSensitive) {
	const Triangle triangle = ReadTriangle("VERTEX 1 2 3\nVertex 4 5 6\nendloop\n");
	EXPECT_EQ(triangle, Triangle{});
}

TEST(TriangleParsingTests, AnyRecordStartingWithVertexIsTreatedAsAVertex) {
	// "vertexfoo" starts with "vertex", so its first character is skipped as the separator.
	EXPECT_THROW(ReadTriangle("vertexfoo 1 2 3\nendloop\n"), std::system_error);
	// A well-formed prefix with an unusual separator character is accepted.
	const Triangle triangle = ReadTriangle("vertex,1,2,3\nendloop\n");
	EXPECT_EQ(triangle, BuildTriangle(1, 2, 3, 0, 0, 0, 0, 0, 0));
}

// DANGEROUS (disabled): more than three consecutive vertex records make GetTriangle index past the
// end of the Triangle. Run explicitly with --gtest_also_run_disabled_tests to demonstrate it; in a
// Debug build the MSVC STL verification aborts the process.
TEST(TriangleParsingTests, DISABLED_MoreThanThreeConsecutiveVertexRecordsMustNotWriteOutOfBounds) {
	const std::string contents =
		"vertex 1 0 0\nvertex 2 0 0\nvertex 3 0 0\nvertex 4 0 0\nvertex 5 0 0\nendloop\n";
	EXPECT_NO_THROW(ReadTriangle(contents));
}

// ---------------------------------------------------------------------------------------------
// Point3 / Triangle value semantics.
// ---------------------------------------------------------------------------------------------

TEST(Point3Tests, OrderingIsAStrictWeakOrderingOverQuantizationGrid) {
	const std::vector<Point3> points = QuantizationGrid();

	for (const Point3& a : points) {
		EXPECT_FALSE(a < a);
		EXPECT_TRUE(a == a);
		for (const Point3& b : points) {
			const int relations = (a < b ? 1 : 0) + (b < a ? 1 : 0) + (a == b ? 1 : 0);
			ASSERT_EQ(relations, 1);
			ASSERT_EQ(a == b, b == a);
			for (const Point3& c : points) {
				if (a < b && b < c)
					ASSERT_TRUE(a < c);
				if (a == b && b == c)
					ASSERT_TRUE(a == c);
			}
		}
	}
}

TEST(Point3Tests, EqualityAgreesWithHashPointOverQuantizationGrid) {
	const std::vector<Point3> points = QuantizationGrid();
	for (const Point3& a : points)
		for (const Point3& b : points)
			ASSERT_EQ(a == b, hashPoint(a, EPSILON) == hashPoint(b, EPSILON));
}

TEST(Point3Tests, SortingShuffledPointsGivesTheSameCellSequence) {
	std::vector<Point3> points = QuantizationGrid();
	std::vector<Point3> expected = points;
	std::sort(expected.begin(), expected.end());

	std::mt19937 random(7);
	for (int round = 0; round < 5; ++round) {
		std::shuffle(points.begin(), points.end(), random);
		std::sort(points.begin(), points.end());
		for (std::size_t index = 0; index < points.size(); ++index)
			ASSERT_EQ(points[index], expected[index]);
	}
}

TEST(TriangleTests, EqualityIsPositionalUntilNormalized) {
	const Point3 a{ 0, 0, 0 };
	const Point3 b{ 1, 0, 0 };
	const Point3 c{ 0, 1, 0 };
	Triangle abc{ a, b, c };
	Triangle bac{ b, a, c };

	EXPECT_FALSE(abc == bac);
	abc.Normalize();
	bac.Normalize();
	EXPECT_EQ(abc, bac);
}

TEST(TriangleTests, NormalizeOfTiedVerticesKeepsAllCoordinates) {
	// Both vertices fall in the same quantized cell; either order is a valid normalization.
	Triangle triangle{ Point3{ 1.0000004, 0, 0 }, Point3{ 1.0, 0, 0 }, Point3{ 0, 0, 0 } };
	triangle.Normalize();

	std::array<double, 3> actualX{ triangle[0].x, triangle[1].x, triangle[2].x };
	std::sort(actualX.begin(), actualX.end());
	EXPECT_DOUBLE_EQ(actualX[0], 0.0);
	EXPECT_DOUBLE_EQ(actualX[1], 1.0);
	EXPECT_DOUBLE_EQ(actualX[2], 1.0000004);
	for (const Point3& point : triangle) {
		EXPECT_DOUBLE_EQ(point.y, 0.0);
		EXPECT_DOUBLE_EQ(point.z, 0.0);
	}
}

TEST(TriangleTests, ConstantsMatchTheStlKeywords) {
	EXPECT_STREQ(VERTEX_STR, "vertex");
	EXPECT_STREQ(OUTER_LOOP_STR, "outer loop");
	EXPECT_EQ(WHITESPACE_LEN, 1);
	EXPECT_EQ(static_cast<std::size_t>(VERTEX_LEN), std::strlen(VERTEX_STR));
}

TEST(IsAlmostEqualTests, UsesQuantizedCellsAndIsSymmetric) {
	EXPECT_TRUE(IsAlmostEqual(0.0, -0.0));
	EXPECT_TRUE(IsAlmostEqual(1.0, 1.0 + 0.4e-6));
	EXPECT_TRUE(IsAlmostEqual(1.0 + 0.4e-6, 1.0));
	EXPECT_FALSE(IsAlmostEqual(1.0, 1.0 + 0.6e-6));
	EXPECT_FALSE(IsAlmostEqual(1.0 + 0.6e-6, 1.0));
	EXPECT_TRUE(IsAlmostEqual(-1.0, -1.0 - 0.4e-6));
	EXPECT_FALSE(IsAlmostEqual(-1.0, -1.0 - 0.6e-6));
	EXPECT_FALSE(IsAlmostEqual(1.0, -1.0));
}

// ---------------------------------------------------------------------------------------------
// Hash functions.
// ---------------------------------------------------------------------------------------------

TEST(HashTests, Mix64MatchesSplitMix64ReferenceOutputs) {
	// First two outputs of SplitMix64 seeded with 0 (reference implementation by S. Vigna).
	EXPECT_EQ(mix64(0), 0xE220A8397B1DCDAFULL);
	EXPECT_EQ(mix64(0x9E3779B97F4A7C15ULL), 0x6E789E6AA1B965F4ULL);
}

TEST(HashTests, HashPointAndTriangleMatchReferenceVectors) {
	const Point3 a{ 1.25, -2.5, 3.75 };
	const Point3 b{ -4.0, 5.0, 6.0 };
	const Point3 c{ 7.0, 8.0, -9.0 };

	EXPECT_EQ(hashPoint(a, 1e-6), 5'797'839'087'491'914'956ULL);
	EXPECT_EQ(hashTriangle(a, b, c, 1'000'000), 340'200u);
	EXPECT_EQ(hashTriangle(a, b, c, 4'096), 1'393u);
	EXPECT_EQ(hashTriangle(a, b, c, 1'000'000, 1e-6, false), 430'691u);
}

TEST(HashTests, Mix64HasStrongAvalanche) {
	const std::uint64_t bases[] = { 0ULL, 1ULL, ~0ULL, 0x0123456789ABCDEFULL };
	std::size_t flippedBits = 0;
	std::size_t samples = 0;
	for (const std::uint64_t base : bases) {
		for (unsigned bit = 0; bit < 64; ++bit) {
			flippedBits += static_cast<std::size_t>(
				std::popcount(mix64(base) ^ mix64(base ^ (1ULL << bit))));
			++samples;
		}
	}

	const double average = static_cast<double>(flippedBits) / static_cast<double>(samples);
	EXPECT_GT(average, 29.0);
	EXPECT_LT(average, 35.0);
}

TEST(HashTests, DefaultArgumentsMatchExplicitDefaults) {
	const Point3 a{ 1.5, -2.5, 3.5 };
	const Point3 b{ -4.5, 5.5, 6.5 };
	const Point3 c{ 7.5, 8.5, -9.5 };
	EXPECT_EQ(hashTriangle(a, b, c), hashTriangle(a, b, c, 1'000'000, 1e-6, true));
	EXPECT_EQ(hashTriangle(a, b, c, 4093), hashTriangle(a, b, c, 4093, 1e-6, true));
	EXPECT_LT(hashTriangle(a, b, c), 1'000'000u);
}

TEST(HashTests, HashPointDistinguishesEveryAxisPermutation) {
	const double values[3] = { 1.0, 2.0, 3.0 };
	int permutation[3] = { 0, 1, 2 };
	std::vector<std::uint64_t> hashes;
	do {
		hashes.push_back(hashPoint(
			Point3{ values[permutation[0]], values[permutation[1]], values[permutation[2]] }, EPSILON));
	} while (std::next_permutation(std::begin(permutation), std::end(permutation)));

	std::sort(hashes.begin(), hashes.end());
	EXPECT_EQ(std::adjacent_find(hashes.begin(), hashes.end()), hashes.end());
	EXPECT_EQ(hashes.size(), 6u);
}

TEST(HashTests, TriangleHashDependsOnEveryVertex) {
	const Point3 a{ 1, 2, 3 };
	const Point3 b{ 4, 5, 6 };
	const Point3 c{ 7, 8, 9 };
	const Point3 moved{ 7, 8, 10 };
	const std::uint32_t reference = hashTriangle(a, b, c);
	EXPECT_NE(reference, hashTriangle(moved, b, c));
	EXPECT_NE(reference, hashTriangle(a, moved, c));
	EXPECT_NE(reference, hashTriangle(a, b, moved));
}

TEST(HashTests, RangeReductionIsConsistentAcrossTableSizes) {
	// floor(key * 2N / 2^64) is always 2 * floor(key * N / 2^64) or that plus one.
	for (const Triangle& triangle : RandomGridTriangles(200, 11)) {
		for (const std::uint32_t size : { 1'000u, 4'093u, 65'536u, 1'000'000u, 2'000'000u }) {
			const std::uint32_t single = hashTriangle(triangle[0], triangle[1], triangle[2], size);
			const std::uint32_t doubled = hashTriangle(triangle[0], triangle[1], triangle[2], 2 * size);
			ASSERT_TRUE(doubled == 2 * single || doubled == 2 * single + 1)
				<< "size " << size << " single " << single << " doubled " << doubled;
		}
	}
}

TEST(HashTests, RandomTrianglesFillBucketsEvenly) {
	constexpr std::uint32_t bucketCount = 1'024;
	constexpr std::size_t sampleCount = 100'000;
	std::vector<std::uint32_t> occupancy(bucketCount, 0);
	for (const Triangle& triangle : RandomGridTriangles(sampleCount, 3))
		++occupancy[hashTriangle(triangle[0], triangle[1], triangle[2], bucketCount)];

	// Expected occupancy is ~97.7 per bucket (sigma ~ 9.9); the bounds are >5 sigma wide.
	EXPECT_GT(*std::min_element(occupancy.begin(), occupancy.end()), 45u);
	EXPECT_LT(*std::max_element(occupancy.begin(), occupancy.end()), 150u);
}

// ---------------------------------------------------------------------------------------------
// HashTable: model-based checks against an independent oracle.
// ---------------------------------------------------------------------------------------------

TEST(HashTableModelTests, RandomTrianglesMatchOracleIncludingCollisions) {
	for (const std::uint32_t seed : { 1u, 2u, 3u }) {
		const std::vector<Triangle> stored = RandomGridTriangles(2'000, seed);
		std::vector<Triangle> probes = stored;
		const std::vector<Triangle> absent = RandomGridTriangles(2'000, seed + 1000);
		probes.insert(probes.end(), absent.begin(), absent.end());

		const OracleComparison result = CompareTableAgainstOracle(4'093, stored, probes);

		// 2000 facets in 4093 slots must collide, so some stored facets are legitimately missing.
		EXPECT_LT(result.occupiedSlots, stored.size()) << "seed " << seed;
		EXPECT_GE(result.hits, result.occupiedSlots) << "seed " << seed;
		EXPECT_LT(result.hits, stored.size() + 1) << "seed " << seed;
	}
}

TEST(HashTableModelTests, SparseTableRetainsEveryRandomTriangle) {
	const std::vector<Triangle> stored = RandomGridTriangles(200, 5);
	const OracleComparison result = CompareTableAgainstOracle(1'000'003, stored, stored);
	EXPECT_EQ(result.occupiedSlots, stored.size());
	EXPECT_EQ(result.hits, stored.size());
}

TEST(HashTableModelTests, InCellPerturbationsHitAndOutOfCellPerturbationsMiss) {
	constexpr std::uint32_t tableSize = 65'536;
	const std::vector<Triangle> stored = RandomGridTriangles(300, 21);
	TemporaryStlFile file(BuildStl(stored));
	HashTable table(tableSize);
	table.Construct(file.path().string());
	OracleTable oracle(tableSize);
	for (const Triangle& triangle : stored)
		oracle.Insert(triangle);

	for (const Triangle& triangle : stored) {
		const bool retained = oracle.Contains(triangle);
		for (std::size_t coordinate = 0; coordinate < 9; ++coordinate) {
			for (const double delta : { 0.3 * EPSILON, -0.3 * EPSILON })
				ASSERT_EQ(table.Lookup(PerturbCoordinate(triangle, coordinate, delta)), retained);

			// Grid coordinates sit on a quantized cell center, so +0.7 epsilon is the next cell and
			// can never equal any stored vertex.
			ASSERT_FALSE(table.Lookup(PerturbCoordinate(triangle, coordinate, 0.7 * EPSILON)));
			ASSERT_FALSE(table.Lookup(PerturbCoordinate(triangle, coordinate, -0.7 * EPSILON)));
		}
	}
}

TEST(HashTableModelTests, EveryVertexPermutationOfAStoredTriangleIsFoundAfterNormalization) {
	const std::vector<Triangle> stored = RandomGridTriangles(100, 31);
	TemporaryStlFile file(BuildStl(stored));
	HashTable table(1'000'003);
	table.Construct(file.path().string());

	for (const Triangle& triangle : stored) {
		std::array<int, 3> order{ 0, 1, 2 };
		do {
			Triangle permuted{ triangle[order[0]], triangle[order[1]], triangle[order[2]] };
			permuted.Normalize();
			ASSERT_TRUE(table.Lookup(permuted));
		} while (std::next_permutation(order.begin(), order.end()));
	}
}

TEST(HashTableModelTests, FixtureLookupsMatchIndependentParserAndOracle) {
	const std::filesystem::path fixture = WavySurfacePath();
	const std::vector<Triangle> facets = ParseFacetsIndependently(fixture);
	ASSERT_EQ(facets.size(), 100'000u);

	constexpr std::uint32_t tableSize = 1'000'000;
	HashTable table(tableSize);
	table.Construct(fixture.string());
	OracleTable oracle(tableSize);
	for (const Triangle& facet : facets)
		oracle.Insert(facet);

	std::size_t hits = 0;
	for (const Triangle& facet : facets) {
		const bool expected = oracle.Contains(facet);
		ASSERT_EQ(table.Lookup(facet), expected);
		hits += expected ? 1 : 0;
	}

	// The direct-mapped table is not collision free: 100k facets in 1M slots displace ~5%.
	EXPECT_EQ(hits, oracle.OccupiedSlots());
	EXPECT_LT(hits, facets.size());
	EXPECT_GT(hits, facets.size() * 9 / 10);
}

// KNOWN DEFECT (disabled): a table whose class comment promises collision-free lookups loses
// roughly 5% of the facets of the shipped fixture to slot collisions.
TEST(HashTableModelTests, DISABLED_EveryFixtureFacetMustBeFound) {
	const std::filesystem::path fixture = WavySurfacePath();
	HashTable table(1'000'000);
	table.Construct(fixture.string());
	std::size_t missing = 0;
	for (const Triangle& facet : ParseFacetsIndependently(fixture))
		missing += table.Lookup(facet) ? 0 : 1;
	EXPECT_EQ(missing, 0u);
}

TEST(HashTableModelTests, ConcurrentConstLookupsAreConsistent) {
	constexpr std::uint32_t tableSize = 8'191;
	const std::vector<Triangle> stored = RandomGridTriangles(500, 41);
	TemporaryStlFile file(BuildStl(stored));
	HashTable table(tableSize);
	table.Construct(file.path().string());
	OracleTable oracle(tableSize);
	for (const Triangle& triangle : stored)
		oracle.Insert(triangle);
	std::vector<char> expected;
	for (const Triangle& triangle : stored)
		expected.push_back(oracle.Contains(triangle) ? 1 : 0);

	std::atomic<int> mismatches{ 0 };
	std::vector<std::thread> workers;
	for (int worker = 0; worker < 4; ++worker) {
		workers.emplace_back([&]() {
			for (int round = 0; round < 20; ++round)
				for (std::size_t index = 0; index < stored.size(); ++index)
					if (table.Lookup(stored[index]) != (expected[index] != 0))
						++mismatches;
		});
	}
	for (std::thread& worker : workers)
		worker.join();

	EXPECT_EQ(mismatches.load(), 0);
}

// ---------------------------------------------------------------------------------------------
// HashTable: STL structure handling.
// ---------------------------------------------------------------------------------------------

TEST(HashTableTests, RealisticMultiFacetStlWithNormalsIsFullyLookupable) {
	const std::vector<Triangle> stored = RandomGridTriangles(60, 51);
	const OracleComparison result = CompareTableAgainstOracle(1'000'003, stored, stored);
	EXPECT_EQ(result.hits, result.occupiedSlots);
	EXPECT_GE(result.hits, 58u);
}

TEST(HashTableTests, OuterLoopRecordMayCarryTrailingText) {
	TemporaryStlFile file(
		"solid trailing\n outer loop extra words\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n");
	HashTable table(65'536);
	table.Construct(file.path().string());
	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
}

TEST(HashTableTests, Utf8ByteOrderMarkBeforeSolidLineIsHarmless) {
	TemporaryStlFile file(
		"\xEF\xBB\xBFsolid bom\n outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\nendsolid bom\n");
	HashTable table(65'536);
	table.Construct(file.path().string());
	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
}

TEST(HashTableTests, VertexRecordsOutsideAnOuterLoopAreIgnored) {
	TemporaryStlFile file("solid loose\n vertex 0 0 0\n vertex 1 0 0\n vertex 0 1 0\nendsolid loose\n");
	HashTable table(65'536);
	table.Construct(file.path().string());
	EXPECT_FALSE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
	EXPECT_FALSE(table.Lookup(Triangle{}));
}

TEST(HashTableTests, UppercaseKeywordsAreNotRecognized) {
	TemporaryStlFile file(
		"SOLID upper\n OUTER LOOP\n  VERTEX 0 0 0\n  VERTEX 1 0 0\n  VERTEX 0 1 0\n ENDLOOP\nENDSOLID upper\n");
	HashTable table(65'536);
	EXPECT_NO_THROW(table.Construct(file.path().string()));
	EXPECT_FALSE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
}

TEST(HashTableTests, BinaryGarbageIsIgnoredWithoutStoringAnything) {
	std::string garbage;
	std::mt19937 random(99);
	for (int index = 0; index < 8'192; ++index)
		garbage.push_back(static_cast<char>(0x80 | (random() & 0x7F)));
	garbage += std::string("\0\0\0\0", 4);
	TemporaryStlFile file(garbage);
	HashTable table(65'536);

	EXPECT_NO_THROW(table.Construct(file.path().string()));
	EXPECT_FALSE(table.Lookup(Triangle{}));
	EXPECT_FALSE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
}

TEST(HashTableTests, EmptyPathAndMissingDirectoryThrowInvalidArgument) {
	HashTable table(1'024);
	EXPECT_THROW(table.Construct(""), std::invalid_argument);
	EXPECT_THROW(table.Construct("definitely-missing-directory\\missing.stl"), std::invalid_argument);
}

TEST(HashTableTests, PathsContainingSpacesAreSupported) {
	TemporaryStlDirectory directory;
	const std::filesystem::path path = directory.path() / "file with spaces.stl";
	{
		std::ofstream file(path);
		file << "solid spaced\n outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n";
	}

	HashTable table(65'536);
	EXPECT_NO_THROW(table.Construct(path.string()));
	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));

	std::error_code error;
	std::filesystem::remove(path, error);
}

// Characterization of parser/table interplay for malformed facets. Each test pins the current
// behavior; the DISABLED_ counterparts describe the behavior a release should have.

TEST(HashTableTests, MissingEndloopSwallowsTheFollowingOuterLoopAndLosesThatFacet) {
	TemporaryStlFile file(
		"solid missing_endloop\n"
		" outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n"
		" outer loop\n  vertex 5 5 0\n  vertex 6 5 0\n  vertex 5 6 0\n endloop\n"
		"endsolid missing_endloop\n");
	HashTable table(65'536);
	table.Construct(file.path().string());

	EXPECT_TRUE(table.Lookup(BuildTriangle(0, 0, 0, 1, 0, 0, 0, 1, 0)));
	EXPECT_FALSE(table.Lookup(BuildTriangle(5, 5, 0, 6, 5, 0, 5, 6, 0)));
}

TEST(HashTableTests, FacetWithoutVerticesCurrentlyStoresDegenerateOriginTriangle) {
	TemporaryStlFile emptyFacet("solid empty_facet\n outer loop\n endloop\nendsolid empty_facet\n");
	HashTable emptyFacetTable(65'536);
	emptyFacetTable.Construct(emptyFacet.path().string());
	EXPECT_TRUE(emptyFacetTable.Lookup(Triangle{}));

	TemporaryStlFile truncated("solid truncated\n outer loop\n");
	HashTable truncatedTable(65'536);
	truncatedTable.Construct(truncated.path().string());
	EXPECT_TRUE(truncatedTable.Lookup(Triangle{}));
}

TEST(HashTableTests, DISABLED_FacetWithoutVerticesMustNotStoreAnyTriangle) {
	TemporaryStlFile emptyFacet("solid empty_facet\n outer loop\n endloop\nendsolid empty_facet\n");
	HashTable table(65'536);
	table.Construct(emptyFacet.path().string());
	EXPECT_FALSE(table.Lookup(Triangle{}));
}

TEST(HashTableTests, StaleVertexPhantomAlsoAppliesToFacetsWithOneVertex) {
	TemporaryStlFile file(
		"solid one_vertex\n"
		" outer loop\n  vertex 1 0 0\n  vertex 2 0 0\n  vertex 3 0 0\n endloop\n"
		" outer loop\n  vertex 50 0 0\n endloop\n"
		"endsolid one_vertex\n");
	HashTable table(65'536);
	table.Construct(file.path().string());

	// Slots 1 and 2 are inherited from the previous facet after it was normalized to (1,2,3).
	EXPECT_TRUE(table.Lookup(BuildTriangle(50, 0, 0, 2, 0, 0, 3, 0, 0)));
}

// DANGEROUS (disabled): Lookup() on a table that was never constructed indexes an empty vector.
TEST(HashTableTests, DISABLED_LookupOnUnconstructedTableMustReturnFalse) {
	HashTable table(1'024);
	EXPECT_FALSE(table.Lookup(Triangle{}));
}

// DANGEROUS (disabled): a zero-entry table indexes slot 0 of an empty vector for any facet.
TEST(HashTableTests, DISABLED_ZeroSizedTableWithFacetsMustNotCrash) {
	TemporaryStlFile file(
		"solid zero\n outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\n");
	HashTable table(0);
	EXPECT_NO_THROW(table.Construct(file.path().string()));
}

// ---------------------------------------------------------------------------------------------
// Console application.
// ---------------------------------------------------------------------------------------------

TEST(ConsoleTests, SuccessfulRunPrintsTheThreeReportLinesInOrder) {
	TemporaryStlFile file(
		"solid format\n outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\nendsolid format\n");
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", file.path().string(), "{{0,0,0}{1,0,0}{0,1,0}}" });

	EXPECT_EQ(result.exitCode, EXIT_SUCCESS);
	EXPECT_TRUE(std::regex_match(result.standardOutput, std::regex(
		"Hash table construction: [0-9]+ ms\\nGiven triangle exists\\.\\nTriangle lookup: [0-9]+ ns\\n")))
		<< result.standardOutput;
}

TEST(ConsoleTests, MissingTriangleRunPrintsNotExistsInTheSameFormat) {
	TemporaryStlFile file(
		"solid format\n outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\nendsolid format\n");
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", file.path().string(), "{{9,9,9}{8,9,9}{9,8,9}}" });

	EXPECT_EQ(result.exitCode, EXIT_SUCCESS);
	EXPECT_TRUE(std::regex_match(result.standardOutput, std::regex(
		"Hash table construction: [0-9]+ ms\\nGiven triangle NOT exists\\.\\nTriangle lookup: [0-9]+ ns\\n")))
		<< result.standardOutput;
}

TEST(ConsoleTests, FindsKnownFixtureTriangleWithUnorderedQueryVertices) {
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", WavySurfacePath().string(),
		"{{1,1,0.6646931}{0,0,0}{1,0,0.6661729}}" });

	EXPECT_EQ(result.exitCode, EXIT_SUCCESS);
	EXPECT_NE(result.standardOutput.find("Given triangle exists."), std::string::npos);
	EXPECT_TRUE(result.standardError.empty());
}

TEST(ConsoleTests, CrLfStlFilesAreSupported) {
	TemporaryStlFile file(
		"solid crlf\r\n outer loop\r\n  vertex 0 0 0\r\n  vertex 1 0 0\r\n  vertex 0 1 0\r\n endloop\r\nendsolid crlf\r\n");
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", file.path().string(), "{{0,0,0}{1,0,0}{0,1,0}}" });

	EXPECT_EQ(result.exitCode, EXIT_SUCCESS);
	EXPECT_NE(result.standardOutput.find("Given triangle exists."), std::string::npos);
}

TEST(ConsoleTests, AcceptsBracedCoordinateDelimitersAndIgnoresTrailingText) {
	TemporaryStlFile file(
		"solid delimiters\n outer loop\n  vertex 0 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\nendsolid delimiters\n");

	for (const char* query : { "{{0,0,0} {1,0,0} {0,1,0}}",
		"{{ 0 , 0 , 0 } { 1 , 0 , 0 } { 0 , 1 , 0 }}",
		"((0,0,0)(1,0,0)(0,1,0))", "[[0;0;0][1;0;0][0;1;0]]",
		"{{0,0,0}{1,0,0}{0,1,0}} 99 99" }) {
		const ConsoleResult result = RunConsole({
			"GeometricHashTable.exe", file.path().string(), query });
		EXPECT_EQ(result.exitCode, EXIT_SUCCESS) << query;
		EXPECT_NE(result.standardOutput.find("Given triangle exists."), std::string::npos) << query;
	}
}

TEST(ConsoleTests, OutOfRangeQueryNumberCurrentlyProducesLookupReport) {
	TemporaryStlFile file("solid empty\nendsolid empty\n");
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", file.path().string(), "{{1e999,0,0}{1,0,0}{0,1,0}}" });

	EXPECT_EQ(result.exitCode, EXIT_SUCCESS);
	EXPECT_TRUE(result.standardError.empty());
	EXPECT_NE(result.standardOutput.find("Hash table construction:"), std::string::npos);
	EXPECT_NE(result.standardOutput.find("Given triangle NOT exists."), std::string::npos);
	EXPECT_NE(result.standardOutput.find("Triangle lookup:"), std::string::npos);
}

TEST(ConsoleTests, MalformedStlNumberReportsExceptionAndFails) {
	TemporaryStlFile file(
		"solid bad\n outer loop\n  vertex invalid 0 0\n  vertex 1 0 0\n  vertex 0 1 0\n endloop\nendsolid bad\n");
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", file.path().string(), "{{0,0,0}{1,0,0}{0,1,0}}" });

	EXPECT_EQ(result.exitCode, EXIT_FAILURE);
	EXPECT_NE(result.standardError.find("Exception:"), std::string::npos);
	EXPECT_TRUE(result.standardOutput.empty());
}

TEST(ConsoleTests, QueryMatchingParserPhantomTriangleReportsExists) {
	// Characterization: the console cannot tell a phantom (stale-vertex) triangle from a real one.
	TemporaryStlFile file(
		"solid phantom\n"
		" outer loop\n  vertex 1 0 0\n  vertex 2 0 0\n  vertex 3 0 0\n endloop\n"
		" outer loop\n  vertex 10 0 0\n  vertex 20 0 0\n endloop\n"
		"endsolid phantom\n");
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", file.path().string(), "{{3,0,0}{10,0,0}{20,0,0}}" });

	EXPECT_EQ(result.exitCode, EXIT_SUCCESS);
	EXPECT_NE(result.standardOutput.find("Given triangle exists."), std::string::npos);
}

TEST(ConsoleTests, EmptyTriangleArgumentShowsUsageAndFails) {
	TemporaryStlFile file("solid empty\nendsolid empty\n");
	const ConsoleResult result = RunConsole({ "GeometricHashTable.exe", file.path().string(), "" });

	EXPECT_EQ(result.exitCode, EXIT_FAILURE);
	EXPECT_NE(result.standardOutput.find("Usage:"), std::string::npos);
	EXPECT_TRUE(result.standardError.empty());
}

TEST(ConsoleTests, TruncatedTriangleArgumentCurrentlyProducesLookupReport) {
	TemporaryStlFile file("solid empty\nendsolid empty\n");
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", file.path().string(), "{{0,0,0}{1,0,0}" });

	EXPECT_EQ(result.exitCode, EXIT_SUCCESS);
	EXPECT_NE(result.standardOutput.find("Given triangle NOT exists."), std::string::npos);
	EXPECT_TRUE(result.standardError.empty());
}

TEST(ConsoleTests, DISABLED_TruncatedTriangleArgumentMustFailGracefully) {
	TemporaryStlFile file("solid empty\nendsolid empty\n");
	const ConsoleResult result = RunConsole({
		"GeometricHashTable.exe", file.path().string(), "{{0,0,0}{1,0,0}" });

	EXPECT_EQ(result.exitCode, EXIT_FAILURE);
	EXPECT_TRUE(result.standardOutput.empty());
}
