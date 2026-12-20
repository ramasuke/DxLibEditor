#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "dxe/model_document.h"

namespace dxe
{

// 形を編集するためのメッシュ。面は多角形のまま持つ。Mesh から作り、編集が終わったら Mesh に戻す。
//
// 頂点には骨のウェイトとシェイプの動きが、面の角には法線・UV・頂点カラーが付いていて、
// 切ったり増やしたりするときは、間の値を計算して引き継ぐ。

struct EditVertex
{
	Vec3 position;
	// EditMesh::bones の番号と重み。
	std::vector<std::pair<int, float>> weights;
	// EditMesh::shape_names ごとの動き。空なら全部 0。
	std::vector<Vec3> shapes;
	float outline = 1.0f;
	bool selected = false;
	bool hidden = false;
	// 読み込んだときの位置。ここから動いていなければ、元の法線を残す。
	Vec3 original;
};

struct EditCorner
{
	std::uint32_t vertex = 0;
	Vec3 normal;
	std::array<Vec2, kMaxUvSets> uv;
	Vec4 color{1, 1, 1, 1};
	// UV の画面で選んでいる。
	bool uv_selected = false;
};

struct EditFace
{
	std::vector<EditCorner> corners;
	// Mesh::materials の添字。
	std::uint32_t material = 0;
	bool selected = false;
	bool hidden = false;
	// 元のファイルの法線が入っていて、形も変わっていない。
	bool has_original_normals = false;
};

// 2 つの頂点の番号を、向きによらない 1 つの値にしたもの。
using EdgeKey = std::uint64_t;
constexpr EdgeKey MakeEdge(std::uint32_t a, std::uint32_t b)
{
	return a < b ? static_cast<EdgeKey>(a) << 32 | b : static_cast<EdgeKey>(b) << 32 | a;
}
constexpr std::uint32_t EdgeA(EdgeKey key) { return static_cast<std::uint32_t>(key >> 32); }
constexpr std::uint32_t EdgeB(EdgeKey key) { return static_cast<std::uint32_t>(key); }

struct EdgeFlags
{
	bool sharp = false;
	bool seam = false;
	bool empty() const { return !sharp && !seam; }
};

enum class SelectMode
{
	kVertex,
	kEdge,
	kFace,
};

struct EditBone
{
	int node = kNone;
	Mat4 inverse_bind;
};

struct EditMesh
{
	std::string name;
	int node = kNone;
	std::vector<int> materials;
	std::vector<EditBone> bones;
	std::vector<std::string> shape_names;
	// 形を直しているシェイプ。kNone でなければ、頂点の position はそのシェイプをかけた形で、
	// EditVertex::shapes の active_shape 番目には、差の代わりに基本の形での位置が入っている。
	// 位置で持つので、頂点を動かしても基本の形は変わらず、そのシェイプだけが変わる。
	int active_shape = kNone;
	std::array<bool, kMaxUvSets> has_uv{};
	bool has_color = false;
	bool has_outline = false;

	std::vector<EditVertex> vertices;
	std::vector<EditFace> faces;
	// 面に付いていない辺。押し出して面にするまでの途中の形に使い、Mesh には残らない。
	std::unordered_set<EdgeKey> wires;
	std::unordered_map<EdgeKey, EdgeFlags> marks;
	std::unordered_set<EdgeKey> selected_edges;

	const EdgeFlags& flags(EdgeKey edge) const;
	// つぶれた面を捨て、使われていない頂点を消して、番号を詰める。
	// keep_loose なら、面に付いていない頂点を残す。
	void Compact(bool keep_loose);
};

// 辺を使っている面の角。面の corner 番目から次の角までが、その辺。
struct FaceCorner
{
	std::uint32_t face = 0;
	std::uint32_t corner = 0;
};

// つながりの表。形を変えたら作り直す。
struct Topology
{
	explicit Topology(const EditMesh& mesh);

	std::unordered_map<EdgeKey, std::vector<FaceCorner>> edges;
	std::vector<std::vector<EdgeKey>> vertex_edges;
	std::vector<std::vector<FaceCorner>> vertex_faces;
};

EditMesh ToEditMesh(const Mesh& mesh);
// 法線を計算し直してから、三角形に分ける。
Mesh ToMesh(const EditMesh& mesh);

// 形を直すシェイプを変える。kNone なら基本の形。法線は計算し直さない。
void SetActiveShape(EditMesh& mesh, int shape);
// 動きの無いシェイプを足す。返すのは番号。
int AddEditShape(EditMesh& mesh, const std::string& name);

// 面の向き。大きさは 1。つぶれた面なら 0。
Vec3 FaceNormal(const EditMesh& mesh, const EditFace& face);
Vec3 FaceCenter(const EditMesh& mesh, const EditFace& face);
// 形が変わったところの法線を、シャープの印で分けながら計算し直す。
void RecalculateNormals(EditMesh& mesh);
// 多角形を三角形に分ける。返すのは face.corners の添字が 3 つずつ。
std::vector<std::array<std::uint32_t, 3>> Triangulate(const EditMesh& mesh, const EditFace& face);

EditVertex Mix(const EditVertex& a, const EditVertex& b, float t);
// 頂点の番号は a のもの。
EditCorner Mix(const EditCorner& a, const EditCorner& b, float t);

// 今の選び方の種類に合わせて、頂点・辺・面の選択をそろえる。
void FlushSelection(EditMesh& mesh, SelectMode mode);
void SelectAll(EditMesh& mesh, bool selected);
bool HasSelection(const EditMesh& mesh);

}  // namespace dxe
