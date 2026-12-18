#include <algorithm>
#include <fstream>
#include <string>
#include <charconv>

#include "Triangle.h"
#include "Hash.h"
#include "HashTable.h"


using namespace Geometry;


HashTable::HashTable(uint32_t tableCapacity)
	: m_tableCapacity(tableCapacity) { }

void HashTable::Construct(const std::string& stlFilePath)
{
	std::ifstream stlFile;
	_Initialize(stlFilePath, stlFile);

	_LoadTriangles(stlFile);
}

void HashTable::_Initialize(const std::string& stlFilePath, std::ifstream& stlFile)
{
	// Disable buffering to reduce memory overhead.
	stlFile.rdbuf()->pubsetbuf(nullptr, 0);

	stlFile.open(stlFilePath);
	if (!stlFile.is_open())
	{
		throw std::invalid_argument("Unable to open given STL file.");
	}
	 
	m_Triangles.clear();
	m_Triangles.resize(m_tableCapacity);
}

uint32_t Hash(const Triangle& triangle, uint32_t tableCapacity)
{
	return hashTriangle(triangle[0], triangle[1], triangle[2],
		tableCapacity);
}

void HashTable::_LoadTriangles(std::ifstream& stlFile)
{
	std::string stlLine;
	Triangle triangle;

	while (std::getline(stlFile >> std::ws, stlLine))
	{
		if (stlLine.starts_with(OUTER_LOOP_STR))
		{
			GetTriangle(stlFile, triangle);

			auto& slot = m_Triangles[Hash(triangle, m_tableCapacity)];
			if (!slot)
			{
				slot = triangle;
			}
		}
	}
}

bool HashTable::Lookup(const Triangle& supplied) const
{
	const auto& stored = m_Triangles[Hash(supplied, m_tableCapacity)];
	return stored && *stored == supplied;
}