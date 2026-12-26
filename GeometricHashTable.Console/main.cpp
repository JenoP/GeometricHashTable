#include <iostream>
#include <chrono>
#include <filesystem>
#include <fstream>

#include "Triangle.h"
#include "HashTable.h"


namespace Chrono = std::chrono;

using Clock = Chrono::steady_clock;
using MilliSec = Chrono::milliseconds;
using NanoSec = Chrono::nanoseconds;

using namespace Geometry;


static constexpr auto CMD_LINE_USAGE =
"Usage: GeometricHashTable.exe <geometric stl file> <triangle>\n\n"
"Example:\n"
"  GeometricHashTable.exe wavy_surface_100000.stl "
"{{0.000000e+00,0.000000e+00,0.000000e+00}"
"{1.000000e+00,1.000000e+00,6.646931e-01}"
"{0.000000e+00,1.000000e+00,0.000000e+00}}";


static constexpr auto HASH_TABLE_CAPACITY = 1'000'000; // 1 Million.


bool AreValidInputs(const std::string& stlFilePath,
	const std::string& triangleStr)
{
	return !stlFilePath.empty() &&
		std::filesystem::is_regular_file(stlFilePath) &&
		!triangleStr.empty();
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
			std::cout << CMD_LINE_USAGE << '\n';
			return EXIT_FAILURE;
		}

		std::ios_base::sync_with_stdio(false);
		std::cin.tie(nullptr);

		HashTable hashTable(HASH_TABLE_CAPACITY);

		auto start = Clock::now();
		hashTable.Build(stlFilePath);
		auto buildMs = ElapsedTime<MilliSec>(start, Clock::now());

		const auto triangle = ParseTriangle(triangleStr);

		start = Clock::now();
		auto found = hashTable.Lookup(triangle);
		auto lookupNs = ElapsedTime<NanoSec>(start, Clock::now());

		std::cout << "Hash table build time: " << buildMs << " ms." << '\n';
		std::cout << "Given triangle " << (found ? "" : "not ") << "found." << '\n';
		std::cout << "Triangle lookup time: " << lookupNs << " ns." << '\n';

		return EXIT_SUCCESS;
	}
	catch (const std::exception& ex)
	{
		std::cerr << "Exception: " << ex.what() << '\n';
	}
	catch (...)
	{
		std::cerr << "Unknown exception." << '\n';
	}

	return EXIT_FAILURE;
}