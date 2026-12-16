#include <iostream>
#include <chrono>
#include <filesystem>
#include <fstream>

#include "Triangle.h"
#include "HashTable.h"


using namespace std;
using namespace Geometry;

using Clock = std::chrono::steady_clock;
using MilliSec = std::chrono::milliseconds;
using NanoSec = std::chrono::nanoseconds;


static constexpr auto CMD_LINE_USAGE =
"Usage: GeometricHashTable.exe <geometric stl file> <triangle>\n\n"
"Example:\n"
"  GeometricHashTable.exe wavy_surface_100000.stl "
"{{0.000000e+00,0.000000e+00,0.000000e+00}"
"{1.000000e+00,1.000000e+00,6.646931e-01}"
"{0.000000e+00,1.000000e+00,0.000000e+00}}";


static constexpr auto MAX_TRIANGLES = 1'000'000; // 1 Million.


static inline bool IsDigitOrMinus(char c)
{
	// Treat minus sign ('-') as part of a signed number.

	return isdigit(c) || c == '-';
}

// Creates a triangle from the specified command-line input.
// Example:
// "{{0.000e+00,0.000e+00,0.000e+00}"
//  "{1.000e+00,1.000e+00,6.646931e-01}"
//  "{0.000e+00,1.000e+00,0.000e+00}}"

static inline Triangle GetTriangle(const std::string& triangleStr)
{
	Triangle triangle;

	ParseResult result;
	result.ptr = triangleStr.data();

	unsigned index = 0;
	const auto end = triangleStr.data() + triangleStr.size();

	while (index < TRIANGLE_VERTEX_COUNT)
	{
		auto& vertex = triangle[index++];

		for (auto* point : { &vertex.x, &vertex.y, &vertex.z })
		{
			while (!IsDigitOrMinus(*result.ptr))
			{
				result.ptr++;
			}

			result = std::from_chars(result.ptr, end, *point);
		}
	}

	triangle.Normalize();

	return triangle;
}

template<typename Duration, typename Start, typename Stop>
static inline auto ElapsedTime(const Start& start, const Stop& end)
{
	return std::chrono::duration_cast<Duration>(end - start).count();
}


int main(int argc, char* argv[])
{
	try
	{
		std::ios_base::sync_with_stdio(false);
		std::cin.tie(nullptr);

		const auto stlFileStr = (argc == 3 ? argv[1] : "");
		const auto triangleStr = (argc == 3 ? argv[2] : "");

		if (argc != 3 || !std::filesystem::exists(stlFileStr) ||
			triangleStr == "")
		{
			std::cout << CMD_LINE_USAGE << '\n';
			return EXIT_FAILURE;
		}

		HashTable hashTable(MAX_TRIANGLES);

		auto start = Clock::now();
		hashTable.Construct(stlFileStr);
		auto constructionMs = ElapsedTime<MilliSec>(start, Clock::now());

		const auto triangle = GetTriangle(triangleStr);

		start = Clock::now();
		auto triangleExists = hashTable.Lookup(triangle);
		auto lookupNs = ElapsedTime<NanoSec>(start, Clock::now());

		std::cout << "Hash table construction: " << constructionMs << " MILLIsec" << '\n';
		std::cout << "Given triangle " << (triangleExists ? "" : "NOT ") << "exists." << '\n';
		std::cout << "Triangle lookup: " << lookupNs << " NANOsec" << '\n';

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