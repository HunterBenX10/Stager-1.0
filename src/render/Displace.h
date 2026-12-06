#pragma once
// Height / Vector displacement: the mesh is subdivided and its new vertices moved by the map, on the CPU,
// before it goes to the GPU. The result is real geometry, so the silhouette, shadows, ray tracing and skinning
// all see the displaced shape (Marmoset's Displacement: Height / Vector).
#include <cstdint>
#include <vector>

struct Scene;
struct Vertex;

struct DisplacedMesh {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<uint32_t> partStart, partCount;   // per MeshPart: its range in `indices`
};

// A key that changes whenever anything the displaced mesh depends on changes (0: nothing is displaced).
uint64_t displacementKey(const Scene& scene, int meshIndex);
// Builds the displaced mesh. False: no part of the mesh uses Height / Vector displacement.
bool buildDisplacedMesh(const Scene& scene, int meshIndex, DisplacedMesh& out);
// Most triangles a displaced mesh may have (the subdivision is lowered to fit).
constexpr size_t kMaxDisplacedTriangles = 3000000;
