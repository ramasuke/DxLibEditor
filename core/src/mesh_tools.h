#pragma once

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "dxe/edit_mesh.h"

namespace dxe
{

// 形の編集の操作どうしで使い回す部品。

template <class Range, class Value>
bool Contains(const Range& range, const Value& value)
{
	return std::ranges::find(range, value) != std::ranges::end(range);
}

// つながったものを 1 つの組にまとめる。組の代表は、一番若い番号。
class DisjointSets
{
public:
	explicit DisjointSets(std::size_t count);
	std::uint32_t Find(std::uint32_t i);
	void Join(std::uint32_t a, std::uint32_t b);

private:
	std::vector<std::uint32_t> parent_;
};

std::uint32_t AddVertex(EditMesh& mesh, EditVertex vertex);
std::uint32_t CopyVertex(EditMesh& mesh, std::uint32_t source);
// corner が角の数を超えたら、始めに戻る。
std::uint32_t VertexAt(const EditFace& face, std::size_t corner);
void ClearSelection(EditMesh& mesh);
// 近くにある頂点どうしを組にして、頂点ごとに、組の代表の番号を返す。
std::vector<std::uint32_t> NearbyVertices(const EditMesh& mesh, float distance, bool selected_only);
std::vector<std::uint32_t> SelectedFaces(const EditMesh& mesh);

// 辺の途中に足す頂点。t は EdgeA から EdgeB への割合で、小さい順に並べる。
struct EdgeInsert
{
	float t = 0.5f;
	std::uint32_t vertex = 0;
};
using EdgeInserts = std::unordered_map<EdgeKey, std::vector<EdgeInsert>>;
void InsertOnEdges(EditMesh& mesh, const EdgeInserts& inserts);
// pieces の面のうち a と b の両方を持つものを、その間で 2 つに分ける。
// 分けてできた面は pieces に足す。
bool ConnectInFaces(EditMesh& mesh,
                    std::vector<std::uint32_t>& pieces,
                    std::uint32_t a,
                    std::uint32_t b);

struct DirectedEdge
{
	EditCorner from;
	std::uint32_t to = 0;
	std::uint32_t face = 0;
};
// 面のまとまりの、まわりの辺。向きは面と同じ。
std::vector<DirectedEdge> RegionOutline(const EditMesh& mesh,
                                        const std::vector<std::uint32_t>& faces);
std::vector<std::vector<EditCorner>> TraceLoops(const std::vector<DirectedEdge>& edges);

// base から a へ s、b へ t だけ進んだ所の値。
EditCorner MixTwo(const EditCorner& base,
                  const EditCorner& a,
                  float s,
                  const EditCorner& b,
                  float t);

}  // namespace dxe
