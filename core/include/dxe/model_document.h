#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "dxe/math.h"
#include "dxe/result.h"

namespace dxe
{

// 読み込んだモデルの中身。DX ライブラリには依存しない。
//
// 座標は DX ライブラリと同じ左手系 (Y が上、Z が奥) にそろえてある。元のファイルは右手系なので、
// 読み込むときに Z を反転する。面の頂点の順番は元のまま (右手系で反時計回りが表) で、
// 書き出すときに DX ライブラリへ右手系の並びだと伝える。

constexpr int kNone = -1;

struct Node
{
	std::string name;
	int parent = kNone;
	Vec3 translation;
	Quat rotation;
	Vec3 scale{1, 1, 1};
	bool visible = true;

	bool operator==(const Node&) const = default;
};

// 値は DX ライブラリの DX_DRAWMODE_* と同じ。
enum class TextureFilter : std::uint8_t
{
	kNearest = 0,
	kLinear = 1,
	kAnisotropic = 2,
};

struct Texture
{
	std::string name;
	// 元のファイルに書かれていたパス。
	std::string source_path;
	// 実際に見つかった画像。見つからなければ空。
	std::filesystem::path file;
	// ファイルに埋め込まれていた画像。なければ null。
	std::shared_ptr<const std::vector<std::uint8_t>> embedded;
	bool wrap_u = true;
	bool wrap_v = true;
	// 法線マップではなく、白黒の高さの画像。DX ライブラリが法線に直す。
	bool height_map = false;
	TextureFilter filter = TextureFilter::kLinear;
	Vec2 uv_scale{1, 1};
	// 透明度だけを持つ白黒の画像 (DX ライブラリの「アルファ用の画像」)。無ければ空。
	// これがあると、DX ライブラリはテクスチャを半透明として扱う。
	std::string alpha_source_path;
	std::filesystem::path alpha_file;

	bool available() const { return embedded != nullptr || !file.empty(); }
	bool has_alpha_image() const { return !alpha_source_path.empty(); }
	bool operator==(const Texture&) const = default;
};

// アルファ用の画像を、1 枚の画像として扱うための写し。
Texture AlphaImageOf(const Texture& texture);

enum class TextureSlot
{
	kDiffuse,
	kSpecular,
	kNormal,
	kEmissive,
	// DX ライブラリの標準の描き方では使われない。自作のシェーダーから使うときのため。
	kRoughness,
	kMetallic,
};
constexpr int kTextureSlotCount = 6;

enum class ToonSlot
{
	// 明るさを色に直す、横長のグラデーションの画像。
	kDiffuseRamp,
	kSpecularRamp,
	kSphereMap,
};
constexpr int kToonSlotCount = 3;

// DX ライブラリの描画のしかた。書き出すときに番号へ直す。
enum class BlendMode : std::uint8_t
{
	kNone,
	kAlpha,
	kAdd,
	kSubtract,
	kMultiply,
};

enum class LayerBlend : std::uint8_t
{
	kReplace,
	kMultiply,
	kAdd,
};

// トゥーンのときだけ使う。画像は ModelDocument::textures の番号。
struct Toon
{
	bool enabled = false;
	// どちらも ToonSlot を添字にする。
	std::array<int, kToonSlotCount> textures{kNone, kNone, kNone};
	std::array<LayerBlend, kToonSlotCount> blends{LayerBlend::kMultiply, LayerBlend::kAdd,
	                                              LayerBlend::kAdd};
	// 輪郭線の幅。モデルの座標での幅と、画面のドット単位での幅を足したものになる。
	float outline_width = 0.0f;
	float outline_dots = 0.0f;
	Vec4 outline_color{0, 0, 0, 1};

	bool operator==(const Toon&) const = default;
};

struct Material
{
	std::string name;
	Vec4 diffuse{1, 1, 1, 1};
	Vec4 ambient{0.25f, 0.25f, 0.25f, 0};
	Vec4 specular;
	Vec4 emissive;
	float power = 0.0f;
	bool double_sided = false;
	// TextureSlot を添字にした、ModelDocument::textures の番号。
	std::array<int, kTextureSlotCount> textures{kNone, kNone, kNone, kNone, kNone, kNone};
	// DX ライブラリがモデルを読むときの既定と同じ。kNone だと、画像のアルファがあっても透けない。
	BlendMode blend = BlendMode::kAlpha;
	// 0 から 255。
	int blend_strength = 255;
	Toon toon;

	// 光の当たらない面が真っ黒になるくらい、アンビエントが暗い。
	bool has_black_ambient() const
	{
		return ambient.x < 0.02f && ambient.y < 0.02f && ambient.z < 0.02f;
	}
	int texture(TextureSlot slot) const { return textures[static_cast<int>(slot)]; }
	int& texture(TextureSlot slot) { return textures[static_cast<int>(slot)]; }
	bool operator==(const Material&) const = default;
};

struct VertexWeight
{
	std::uint32_t vertex = 0;
	float weight = 0.0f;

	bool operator==(const VertexWeight&) const = default;
};

struct SkinBone
{
	int node = kNone;
	// メッシュの座標をボーンの座標に直す行列。
	Mat4 inverse_bind;
	std::vector<VertexWeight> weights;

	bool operator==(const SkinBone&) const = default;
};

struct ShapeDelta
{
	std::uint32_t vertex = 0;
	Vec3 position;
	Vec3 normal;

	bool operator==(const ShapeDelta&) const = default;
};

struct Shape
{
	std::string name;
	bool has_normals = false;
	std::vector<ShapeDelta> deltas;

	bool operator==(const Shape&) const = default;
};

constexpr int kMaxUvSets = 2;

// 編集のために覚えておく辺の印。.mv1 には入らない (法線と UV の形では残る)。
struct EdgeMark
{
	// 頂点の番号。a < b。
	std::uint32_t a = 0;
	std::uint32_t b = 0;
	// 法線をここで分ける。
	bool sharp = false;
	// UV を展開するときの切れ目。
	bool seam = false;

	bool operator==(const EdgeMark&) const = default;
};

struct Mesh
{
	std::string name;
	int node = kNone;
	std::vector<Vec3> positions;

	// 三角形の角ごとの値。3 つで 1 枚の三角形。normals・uvs・colors は、
	// ないときは空、あるときは indices と同じ数。
	std::vector<std::uint32_t> indices;
	std::vector<Vec3> normals;
	std::array<std::vector<Vec2>, kMaxUvSets> uvs;
	std::vector<Vec4> colors;

	// ModelDocument::materials の番号。
	std::vector<int> materials;
	// 三角形ごとの、上の materials の添字。
	std::vector<std::uint32_t> triangle_materials;
	// 三角形ごとの、元の多角形の番号。同じ多角形の三角形は続けて並ぶ。
	// 空なら、三角形がそのまま 1 枚の面。
	std::vector<std::uint32_t> polygons;
	std::vector<EdgeMark> edge_marks;
	// トゥーンの輪郭線の、頂点ごとの太さの倍率。空なら全部 1。.mv1 には、出すか (0 より大きい)
	// 出さないか (0) だけが残る。
	std::vector<float> outline_scales;

	std::vector<SkinBone> skin;
	std::vector<Shape> shapes;

	std::size_t triangle_count() const { return indices.size() / 3; }
	bool operator==(const Mesh&) const = default;
};

// 次のキーまでの動き方。
enum class Interpolation : std::uint8_t
{
	kLinear,
	// 次のキーまで動かない。
	kConstant,
	// 下の 2 つの点を通るベジェ曲線で、ゆっくり動き始めたり止まったりする。
	kBezier,
};

struct Easing
{
	Interpolation mode = Interpolation::kLinear;
	// 横が時間、縦が進みぐあい。どちらも、このキーが 0 で次のキーが 1。
	Vec2 out{0.42f, 0.0f};
	Vec2 in{0.58f, 1.0f};

	bool operator==(const Easing&) const = default;
};

template <class T>
struct Key
{
	// フレーム単位 (Clip::fps で割ると秒)。
	float time = 0.0f;
	T value{};
	Easing easing;

	bool operator==(const Key&) const = default;
};

struct NodeTrack
{
	int node = kNone;
	std::vector<Key<Vec3>> translation;
	std::vector<Key<Quat>> rotation;
	std::vector<Key<Vec3>> scale;

	bool empty() const { return translation.empty() && rotation.empty() && scale.empty(); }
	bool operator==(const NodeTrack&) const = default;
};

struct ShapeTrack
{
	int mesh = kNone;
	int shape = kNone;
	// 0 から 1。
	std::vector<Key<float>> weight;

	bool operator==(const ShapeTrack&) const = default;
};

struct Clip
{
	std::string name;
	float fps = 30.0f;
	// フレーム単位。キーは 0 から length までに入る。
	float length = 0.0f;
	std::vector<NodeTrack> tracks;
	std::vector<ShapeTrack> shape_tracks;
	// DX ライブラリに伝える印。くり返し用・ほかの動きに足す用。
	bool loop = false;
	bool additive = false;

	bool operator==(const Clip&) const = default;
};

// 物理の形と動き方。番号は DX ライブラリ (MMD) と同じ。
enum class BodyShape : std::uint8_t
{
	kSphere = 0,
	kBox = 1,
	kCapsule = 2,
};
enum class BodyMotion : std::uint8_t
{
	// 骨に付いて動く。
	kFollowBone = 0,
	kPhysics = 1,
	// 物理で動くが、位置は骨に合わせる。
	kPhysicsAligned = 2,
};

struct RigidBody
{
	std::string name;
	int node = kNone;
	BodyShape shape = BodyShape::kCapsule;
	BodyMotion motion = BodyMotion::kFollowBone;
	// 球は x が半径。カプセルは x が半径で y が長さ。箱は中心からの長さ。
	Vec3 size{5, 10, 5};
	// 骨からの位置と向き (ラジアン)。
	Vec3 position;
	Vec3 rotation;
	float mass = 1.0f;
	float linear_damping = 0.5f;
	float angular_damping = 0.5f;
	float restitution = 0.0f;
	float friction = 0.5f;
	// 0 から 15。
	int group = 0;
	// ぶつかるグループをビットで持つ。
	std::uint16_t collides_with = 0xffff;

	bool operator==(const RigidBody&) const = default;
};

struct Joint
{
	std::string name;
	// ModelDocument::rigid_bodies の番号。
	int body_a = kNone;
	int body_b = kNone;
	// モデル全体の座標。向きはラジアン。
	Vec3 position;
	Vec3 rotation;
	Vec3 move_min;
	Vec3 move_max;
	Vec3 turn_min;
	Vec3 turn_max;
	Vec3 move_spring;
	Vec3 turn_spring;

	bool operator==(const Joint&) const = default;
};

struct ModelDocument
{
	std::string name;
	std::filesystem::path source;
	// 元のファイルに「Z が上」と書かれていた。
	bool z_up = false;
	// 親が必ず子より前に来る、深さ優先の順。DX ライブラリのフレーム番号と一致する。
	std::vector<Node> nodes;
	std::vector<Mesh> meshes;
	std::vector<Material> materials;
	std::vector<Texture> textures;
	std::vector<Clip> clips;
	std::vector<RigidBody> rigid_bodies;
	std::vector<Joint> joints;

	std::size_t triangle_count() const;
	std::size_t vertex_count() const;

	bool operator==(const ModelDocument&) const = default;
};

// 番号がすべて範囲の中にあり、配列の長さがそろっているか。だめなら理由を返す。
Result<void> CheckConsistency(const ModelDocument& document);

// 各ノードの、モデル全体の座標への行列。
std::vector<Mat4> ComputeWorldMatrices(const ModelDocument& document);

struct Bounds
{
	Vec3 min;
	Vec3 max;
	bool valid = false;

	Vec3 size() const { return max - min; }
	Vec3 center() const { return (min + max) * 0.5f; }
};

// 初期姿勢での大きさ。
Bounds ComputeBounds(const ModelDocument& document);
// 画面に出す「71 x 165 x 39.6」の形。
std::string FormatSize(const Vec3& size);

// 1 つの頂点に付く骨が max_bones より多いとき、影響の小さいものから外して、
// 残りの合計を元と同じにする。減らした頂点の数を返す。
int LimitBonesPerVertex(Mesh& mesh, int max_bones);
int CountVerticesOverBoneLimit(const Mesh& mesh, int max_bones);

// DX ライブラリがシェーダーで動かせる、1 頂点あたりの骨の数。
constexpr int kMaxBonesPerVertex = 8;

// ノードを深さ優先の順に並べ直し、番号を使うところをすべて直す。
void SortNodesDepthFirst(ModelDocument& document);
// メッシュの番号を、付いているノードの順 (同じノードなら元の順) に並べたもの。
// DX ライブラリの中での並びと同じ。
std::vector<int> MeshesInFrameOrder(const ModelDocument& document);

}  // namespace dxe
