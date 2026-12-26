#pragma once


#include <vector>
#include <optional>


using Triangle = Geometry::Triangle;


// Dense, flat, memory efficient, cache friendly, super fast Hash table targeting higher Cache-hit rates.
// Having given that Hash function is collision-free, implementation is heavily optimized for Lookups.

class HashTable
{
public:
	explicit HashTable(uint32_t tableCapacity);

	void Build(const std::string& stlFilePath);

	[[nodiscard]]
	bool Lookup(const Triangle& triangle) const;

private:
	void _Initialize(const std::string& stlFilePath,
		std::ifstream& stlFile);

	void _LoadTriangles(std::ifstream& stlFile);

private:
	const uint32_t m_tableCapacity = 0;

	std::vector<std::optional<Triangle>> m_Triangles;

public:
	HashTable(const HashTable&) = delete;
	HashTable(HashTable&&) = delete;
	HashTable& operator=(const HashTable&) = delete;
	HashTable& operator=(HashTable&&) = delete;
};