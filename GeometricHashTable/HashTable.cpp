#include <algorithm>
#include <fstream>
#include <string>
#include <charconv>

#include "Triangle.h"
#include "Hash.h"
#include "HashTable.h"


static constexpr auto OUTER_LOOP_STR = "outer loop";


HashTable::HashTable(const uint32_t maxEntries)
	: m_maxEntries(maxEntries) { }

static inline uint32_t Hash(const Triangle& triangle, const uint32_t maxEntries)
{
	return hashTriangle(triangle[0], triangle[1], triangle[2], maxEntries);
}

void HashTable::Construct(const std::string_view& stlFileStr)
{
	std::ifstream stlFileStream;
	_Initialize(stlFileStr, stlFileStream);

	std::string line;

	while (std::getline(stlFileStream >> std::ws, line))
	{
		if (line.starts_with(OUTER_LOOP_STR))
		{
			_ConstructTriangle(stlFileStream);
		}
	}
}

void HashTable::_Initialize(const std::string_view& stlFileStr, std::ifstream& stlFileStream)
{
	// Disable buffering to reduce memory overhead.
	stlFileStream.rdbuf()->pubsetbuf(nullptr, 0);

	stlFileStream.open(stlFileStr.data());
	if (!stlFileStream.is_open())
	{
		throw std::invalid_argument("Unable to open given STL file.");
	}
	 
	if (m_Triangles.size())
	{
		m_Triangles.clear();
	}

	m_Triangles.resize(m_maxEntries);
}

void HashTable::_ConstructTriangle(std::ifstream& stlFileStream)
{
	Triangle triangle;
	std::string line;

	for (auto& vertex : triangle)
	{
		if (std::getline(stlFileStream >> std::ws, line))
		{
			GetVertex(line, vertex);
		}
	}

	auto& slot = m_Triangles[Hash(triangle, m_maxEntries)];
	if (!slot)
	{
		slot = triangle.GetNormalizedTriangle();
	}
}

bool HashTable::Lookup(const Triangle& triangle) const
{
	const auto& otherTriangle = m_Triangles[Hash(triangle, m_maxEntries)];
	return otherTriangle && *otherTriangle == triangle;
}
