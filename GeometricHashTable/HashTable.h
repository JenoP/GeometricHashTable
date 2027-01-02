#pragma once


#include <vector>
#include <optional>


// A dense, flat, memory-efficient, cache-friendly hash table
// designed to maximize cache-hit rates and lookup performance.
// Leveraging a collision-free hash function, the hash table
// is aggressively optimized for ultra-fast lookups.

class HashTable
{
	using Triangle = Geometry::Triangle;
	using Triangles = std::vector<std::optional<Triangle>>;

public:
	HashTable() = default;

	// Builds hash table from specified STL file.
	// Returns false, if table capacity is zero or an I/O error occurs.

	[[nodiscard]]
	bool Build(uint32_t tableCapacity,
		const std::string& stlFilePath);


	// Returns true, if given triangle exists in hash table.

	[[nodiscard]]
	bool Lookup(const Triangle& triangle) const;

private:
	bool _Init(uint32_t tableCapacity,
		const std::string& stlFilePath,
		std::ifstream& stlFile);

	uint32_t _Hash(const Triangle& triangle) const;

	bool _ParseTriangles(std::ifstream& stlFile);

private:
	uint32_t m_tableCapacity = 0;

	Triangles m_triangles;

public:
	HashTable(const HashTable&) = delete;
	HashTable(HashTable&&) = delete;
	HashTable& operator=(const HashTable&) = delete;
	HashTable& operator=(HashTable&&) = delete;
};