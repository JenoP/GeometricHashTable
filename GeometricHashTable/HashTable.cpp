#include <algorithm>
#include <fstream>
#include <string>
#include <charconv>

#include "Triangle.h"
#include "Hash.h"
#include "HashTable.h"


using namespace Geometry;


HashTable::HashTable(const uint32_t maxEntries)
	: m_maxEntries(maxEntries) { }

void HashTable::Construct(const std::string& stlFileStr)
{
	std::ifstream stlFile;
	_Initialize(stlFileStr, stlFile);

	_ConstructTriangle(stlFile);
}

void HashTable::_Initialize(const std::string& stlFileStr, std::ifstream& stlFile)
{
	// Disable buffering to reduce memory overhead.
	stlFile.rdbuf()->pubsetbuf(nullptr, 0);

	stlFile.open(stlFileStr);
	if (!stlFile.is_open())
	{
		throw std::invalid_argument("Unable to open given STL file.");
	}
	 
	m_Triangles.clear();
	m_Triangles.resize(m_maxEntries);
}

static inline uint32_t Hash(const Triangle& triangle, const uint32_t maxEntries)
{
	return hashTriangle(triangle[0], triangle[1], triangle[2], maxEntries);
}

void HashTable::_ConstructTriangle(std::ifstream& stlFile)
{
	std::string stlLine;
	Triangle triangle;

	while (std::getline(stlFile >> std::ws, stlLine))
	{
		if (stlLine.starts_with(OUTER_LOOP))
		{
			GetTriangle(stlFile, triangle);

			auto& slot = m_Triangles[Hash(triangle, m_maxEntries)];
			if (!slot)
			{
				slot = triangle.Normalized();
			}
		}
	}
}

bool HashTable::Lookup(const Triangle& supplied) const
{
	const auto& stored = m_Triangles[Hash(supplied, m_maxEntries)];
	return stored && *stored == supplied;
}