#include <iostream>
#include <chrono>
#include <filesystem>

#include "Triangle.h"
#include "HashTable.h"


static constexpr auto MAX_TRIANGLES = 1'000'000; // 1 Million

static constexpr auto CMD_LINE_USAGE_STR1 = "Usage => GeometricHashTable.exe <Geometric STL file> <Triangle to lookup>";
static constexpr auto CMD_LINE_USAGE_STR2 = "GeometricHashTable.exe wavy_surface_100000.stl {{0.000000e+00,0.000000e+00,0.000000e+00}{1.000000e+00,1.000000e+00,6.646931e-01}{0.000000e+00,1.000000e+00,0.000000e+00}}";

static constexpr auto BRACE_LEN = 1; // Length of '{' or '}' character.
static constexpr auto COMMA_LEN = 1; // Length of ',' character.


static inline void PrintUsage()
{
	std::cout << "Invalid input arguments. " << CMD_LINE_USAGE_STR1 << '\n' << '\n';

	std::cout << "Example => " << "\"" << CMD_LINE_USAGE_STR2 << "\"" << '\n';
}

// Parse and construct triangle from command line input.

// Example command line input below that represents a triangle.
// "{{0.000000e+00,0.000000e+00,0.000000e+00}{1.000000e+00,1.000000e+00,6.646931e-01}{0.000000e+00,1.000000e+00,0.000000e+00}}"

static Triangle GetTriangle(const std::string_view& triangleStr)
{
	detail::ParseResult res;
	const auto& start = res.ptr;
	const auto end = triangleStr.data() + triangleStr.size();

	Triangle triangle;
	res = std::from_chars(triangleStr.data() + 2 * BRACE_LEN, end, triangle[0].x);

	for (auto* val : { &triangle[0].y, &triangle[0].z })
	{
		res = std::from_chars(res.ptr + COMMA_LEN, end, *val);
	}

	res = std::from_chars(start + 2 * BRACE_LEN, end, triangle[1].x);

	for (auto* val : { &triangle[1].y, &triangle[1].z })
	{
		res = std::from_chars(res.ptr + COMMA_LEN, end, *val);
	}

	res = std::from_chars(start + 2 * BRACE_LEN, end, triangle[2].x);

	for (auto* val : { &triangle[2].y, &triangle[2].z })
	{
		res = std::from_chars(res.ptr + COMMA_LEN, end, *val);
	}

	return triangle.GetNormalizedTriangle();
}

static inline bool AreValidInputArgs(const std::string& stlFileStr)
{
	return std::filesystem::exists(stlFileStr);
}

template <typename T>
static inline auto GetElapsedTime(const auto& start, const auto& end)
{
	return std::chrono::duration_cast<T>(end - start).count();
}


int main(int argc, char* argv[])
{
	try
	{
		std::ios_base::sync_with_stdio(false);
		std::cin.tie(nullptr);

		const auto& stlFileStr = argv[1];

		if (argc != 3 || !AreValidInputArgs(stlFileStr))
		{
			PrintUsage();
			return EXIT_FAILURE;
		}

		HashTable hashTable(MAX_TRIANGLES);

		using namespace std;

		auto start = chrono::steady_clock::now();
		hashTable.Construct(stlFileStr);
		auto end = chrono::steady_clock::now();

		auto elapsed = GetElapsedTime<chrono::milliseconds>(start, end);
		std::cout << "Hash table construction time: " << elapsed << " MILLIsec" << '\n';

		const auto triangle = GetTriangle(argv[2]);

		start = chrono::steady_clock::now();
		auto triangleExists = hashTable.Lookup(triangle);
		end = chrono::steady_clock::now();

		std::cout << "Given triangle " << (triangleExists ? "" : "NOT ") << "exists." << '\n';

		elapsed = GetElapsedTime<chrono::nanoseconds>(start, end);
		std::cout << "Triangle lookup time: " << elapsed << " NANOsec" << '\n';

		return EXIT_SUCCESS;
	}
	catch (const std::exception& ex)
	{
		std::cerr << "Exception occurred -- " << ex.what() << '\n';
	}
	catch (...)
	{
		std::cerr << "Unknown exception occurred." << '\n';
	}

	return EXIT_FAILURE;
}
