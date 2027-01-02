#include <algorithm>
#include <fstream>
#include <string>
#include <charconv>

#include "Triangle.h"
#include "Hash.h"
#include "HashTable.h"


using namespace Geometry;


bool HashTable::Build(uint32_t tableCapacity,
	const std::string& stlFilePath)
{
	std::ifstream stlFile;

	auto success = _Init(tableCapacity, stlFilePath, stlFile) &&
		_ParseTriangles(stlFile);

	if (!success)
	{
		m_triangles.clear();
	}
	
	return success;
}

bool HashTable::_Init(uint32_t tableCapacity,
	const std::string& stlFilePath,
	std::ifstream& stlFile)
{
	stlFile.open(stlFilePath);
	if (!stlFile.is_open() || tableCapacity == 0)
	{
		return false;
	}
	
	m_tableCapacity = tableCapacity;

	m_triangles.clear();
	m_triangles.resize(m_tableCapacity);

	return true;
}

uint32_t HashTable::_Hash(const Triangle& triangle) const
{
	return HashTriangle(triangle[0], triangle[1], triangle[2],
		m_tableCapacity);
}

bool HashTable::_ParseTriangles(std::ifstream& stlFile)
{
	std::string stlLine;
	Triangle triangle;

	while (std::getline(stlFile >> std::ws, stlLine))
	{
		if (stlLine.starts_with(OUTER_LOOP_STR))
		{
			ParseTriangle(stlFile, triangle);

			auto& slot = m_triangles[_Hash(triangle)];
			if (!slot)
			{
				slot = triangle;
			}
		}
	}

	return stlFile.eof();
}

bool HashTable::Lookup(const Triangle& supplied) const
{
	auto found = false;
	if (m_triangles.size() == 0)
	{
		return found;
	}

	const auto index = _Hash(supplied);
	if (index < m_triangles.size())
	{
		const auto& stored = m_triangles[index];
		found = stored && *stored == supplied;
	}

	return found;
}