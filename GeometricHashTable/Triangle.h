#pragma once


#include <array>


namespace Geometry
{
	static constexpr double EPSILON = 1e-6; // This value aligns with Hashing algorithm.
	static constexpr auto TRIANGLE_VERTEX_COUNT = 3;

	static constexpr auto VERTEX_STR = "vertex";
	static constexpr auto VERTEX_LEN = 6; // Length of string "vertex".
	static constexpr auto OUTER_LOOP_STR = "outer loop";
	static constexpr auto WHITESPACE_LEN = 1; // Length of whitespace character.
		
	inline int64_t Quantize(double val, double tolerance = EPSILON)
	{
		// Quantize a coordinate so nearly-equal doubles hash identically.

		return std::llround(val / tolerance);
	}

	inline bool AreAlmostEqual(const double a, const double b)
	{
		return Quantize(a) == Quantize(b);
	}

	struct ParseResult : public std::from_chars_result
	{
		using Base = std::from_chars_result;
		using Base::Base;

		ParseResult(const std::from_chars_result& result)
			: Base(result)
		{
			if (result.ec != std::errc())
			{
				throw std::system_error(std::make_error_code(result.ec));
			}
		}
	};

	struct Point3
	{
		double x = 0.0, y = 0.0, z = 0.0;

		bool operator==(const Point3& other) const
		{
			return AreAlmostEqual(x, other.x) &&
				AreAlmostEqual(y, other.y) &&
				AreAlmostEqual(z, other.z);
		}

		bool operator<(const Point3& other) const
		{
			return std::tuple{ Quantize(x),
				Quantize(y),
				Quantize(z) }
				<
				std::tuple{ Quantize(other.x),
				Quantize(other.y),
				Quantize(other.z) };
		}
	};

	struct Triangle : public std::array<Point3, TRIANGLE_VERTEX_COUNT>
	{
		void Normalize()
		{
			std::sort(begin(), end());
		}
	};

	inline void ParseTriangle(std::ifstream& stlFile, Triangle& triangle)
	{
		std::string stlLine;
		unsigned index = 0;
		
		ParseResult result;
		const char* end;

		while (std::getline(stlFile >> std::ws, stlLine) &&
			   stlLine.starts_with(VERTEX_STR))
		{
			auto& vertex = triangle[index++];

			result.ptr = stlLine.data() + VERTEX_LEN;
			end = stlLine.data() + stlLine.size();

			for (auto* point : { &vertex.x, &vertex.y, &vertex.z })
			{
				result = std::from_chars(result.ptr + WHITESPACE_LEN,
					end, *point);
			}
		}

		triangle.Normalize();
	}
}