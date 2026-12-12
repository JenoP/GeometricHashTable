#include <algorithm>
#include <fstream>
#include <string>
#include <charconv>

#include "Triangle.h"
#include "Hash.h"
#include "HashTable.h"


HashTable::HashTable(const uint32_t maxEntries)
	: m_maxEntries(maxEntries) { }

void HashTable::Construct(const std::string& stlFileStr)
{
	std::ifstream stlFileStream;
	_Initialize(stlFileStr, stlFileStream);

	_ConstructTriangle(stlFileStream);
}

void HashTable::_Initialize(const std::string& stlFileStr, std::ifstream& stlFileStream)
{
	// Disable buffering to reduce memory overhead.
	stlFileStream.rdbuf()->pubsetbuf(nullptr, 0);

	stlFileStream.open(stlFileStr);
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

static inline uint32_t Hash(const Triangle& triangle, const uint32_t maxEntries)
{
	return hashTriangle(triangle[0], triangle[1], triangle[2], maxEntries);
}

void HashTable::_ConstructTriangle(std::ifstream& stlFileStream)
{
	std::string stlLine;
	Triangle triangle;
	auto index = 0;

	using namespace detail;

	while (std::getline(stlFileStream >> std::ws, stlLine))
	{
		if (stlLine.starts_with(VERTEX_STR))
		{
			GetVertex(stlLine, triangle[index++ % TRIANGLE_VERTEX_COUNT]);
		}
		else if (stlLine.starts_with(END_LOOP_STR))
		{
			auto& slot = m_Triangles[Hash(triangle, m_maxEntries)];
			if (!slot)
			{
				slot = triangle.GetNormalizedTriangle();
			}
		}
	}
}

bool HashTable::Lookup(const Triangle& triangle) const
{
	const auto& otherTriangle = m_Triangles[Hash(triangle, m_maxEntries)];
	return otherTriangle && *otherTriangle == triangle;
}
