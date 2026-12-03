#pragma once


#include <array>


namespace detail
{
	static constexpr double EPSILON = 1e-6;

	static constexpr auto VERTEX_STR = "vertex";
	static constexpr auto VERTEX_LEN = 6; // Length of string "vertex".
	static constexpr auto WHITESPACE_LEN = 1; // Length of whitespace character.

	inline bool IsAlmostEqual(const double a, const double b)
	{
		// This way of rounding/normalization aligns with Hashing algorithm.

		return std::llround(a / EPSILON) == std::llround(b / EPSILON);
	}

	struct ParseResult : public std::from_chars_result
	{
		using Base = std::from_chars_result;
		using Base::Base;

		ParseResult(const std::from_chars_result& res)
			: Base(res)
		{
			if (res.ec != std::errc())
			{
				throw std::runtime_error(std::make_error_code(res.ec).message());
			}
		}
	};
}


struct Point3 
{
	double x = 0.0, y = 0.0, z = 0.0;

	bool operator==(const Point3& other) const
	{
		using namespace detail;

		return IsAlmostEqual(x, other.x) &&
			IsAlmostEqual(y, other.y) &&
			IsAlmostEqual(z, other.z);
	}

	bool operator<(const Point3& other) const
	{
		using namespace detail;

		if (!IsAlmostEqual(x, other.x))
		{
			return x < other.x;
		}

		if (!IsAlmostEqual(y, other.y))
		{
			return y < other.y;
		}

		if (!IsAlmostEqual(z, other.z))
		{
			return z < other.z;
		}

		return false;
	}
};

struct Triangle : public std::array<Point3, 3>
{
	using Base = std::array<Point3, 3>;
	using Base::Base;

	Triangle(const Point3& p1, const Point3& p2, const Point3& p3)
		: Base(p1, p2, p3)
	{
		std::sort(this->begin(), this->end());
	}

	Triangle& GetNormalizedTriangle()
	{
		std::sort(this->begin(), this->end());

		return *this;
	}
};

inline void GetVertex(const std::string_view& vertexStr, Point3& vertex)
{
	using namespace detail;

	if (!vertexStr.starts_with(VERTEX_STR))
	{
		throw std::invalid_argument("vertex not found.");
	}

	const auto end = vertexStr.data() + vertexStr.size();

	ParseResult res = std::from_chars(vertexStr.data() + VERTEX_LEN + WHITESPACE_LEN,
		end, vertex.x);

	for (auto* val : { &vertex.y, &vertex.z })
	{
		res = std::from_chars(res.ptr + WHITESPACE_LEN, end, *val);
	}
}