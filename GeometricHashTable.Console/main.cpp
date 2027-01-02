#include <iostream>
#include <chrono>
#include <filesystem>
#include <fstream>

#include "Triangle.h"
#include "HashTable.h"


namespace Chrono = std::chrono;

using Clock = Chrono::steady_clock;
using MilliSeconds = Chrono::milliseconds;
using NanoSeconds = Chrono::nanoseconds;

using namespace Geometry;


static constexpr auto CMD_LINE_USAGE =
"Usage: GeometricHashTable.exe <geometric stl file> <triangle>\n\n"
"Example:\n"
"  GeometricHashTable.exe wavy_surface_100000.stl "
"{{0.000000e+00,0.000000e+00,0.000000e+00}"
"{1.000000e+00,1.000000e+00,6.646931e-01}"
"{0.000000e+00,1.000000e+00,0.000000e+00}}";


static constexpr auto MAX_HASH_TABLE_CAPACITY = 1'000'000; // 1 Million.


bool AreValidInputs(const std::string& stlFilePath,
	const std::string& triangleStr)
{
	return !stlFilePath.empty() &&
		std::filesystem::is_regular_file(stlFilePath) &&
		!triangleStr.empty();
}

int ReportError(std::string_view msg)
{
	std::cerr << msg << '\n';
	return EXIT_FAILURE;
}

// Creates a triangle from the specified command-line input.
// Example:
// "{{0.000e+00,0.000e+00,0.000e+00}"
//  "{1.000e+00,1.000e+00,6.646931e-01}"
//  "{0.000e+00,1.000e+00,0.000e+00}}"

Triangle ParseTriangle(const std::string& triangleStr)
{
	std::stringstream strStream(triangleStr);
	
	Triangle triangle;
	unsigned index = 0;

	char ch;
	strStream >> ch; // Skip very first '{'.
	
	while (index < TRIANGLE_VERTEX_COUNT)
	{
		auto& vertex = triangle[index++];

		for (auto* point : { &vertex.x, &vertex.y, &vertex.z })
		{
			if (!(strStream >> ch >> *point))
			{
				throw std::invalid_argument("Invalid triangle input.");
			}
		}

		strStream >> ch;
	}

	triangle.Normalize();

	return triangle;
}

template<typename DurationType, typename Time>
auto ElapsedTime(const Time& start, const Time& end)
{
	return Chrono::duration_cast<DurationType>(end - start).count();
}

int RunApp(const std::string& stlFilePath,
	const std::string& triangleStr)
{
	HashTable hashTable;

	auto start = Clock::now();

	if (!hashTable.Build(MAX_HASH_TABLE_CAPACITY, stlFilePath))
	{
		return ReportError("Failed to build Hash table.");
	}

	auto buildMs = ElapsedTime<MilliSeconds>(start, Clock::now());

	const auto triangle = ParseTriangle(triangleStr);

	start = Clock::now();
	auto found = hashTable.Lookup(triangle);
	auto lookupNs = ElapsedTime<NanoSeconds>(start, Clock::now());

	std::cout << "Hash table build time: " << buildMs << " ms." << '\n';
	std::cout << "Given triangle " << (found ? "" : "not ") << "found." << '\n';
	std::cout << "Triangle lookup time: " << lookupNs << " ns." << '\n';

	return EXIT_SUCCESS;
}


int main(int argc, char* argv[])
{
	std::string stlFilePath;
	std::string triangleStr;

	try
	{
		if (argc == 3)
		{
			stlFilePath = argv[1];
			triangleStr = argv[2];
		}

		if (!AreValidInputs(stlFilePath, triangleStr))
		{
			return ReportError(CMD_LINE_USAGE);
		}

		std::ios_base::sync_with_stdio(false);
		std::cin.tie(nullptr);

		return RunApp(stlFilePath, triangleStr);
	}
	catch (const std::exception& ex)
	{
		return ReportError(std::string("Exception: ") + ex.what());
	}
	catch (...)
	{
		return ReportError("Unknown exception.");
	}

	return EXIT_FAILURE;
}