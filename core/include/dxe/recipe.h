#pragma once

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "dxe/model_document.h"
#include "dxe/result.h"
#include "dxe/save_options.h"

namespace dxe
{

// モデルにかける直しの一覧。元のファイルは変えずに「モデル名.dxe.json」に残すので、
// モデルを作り直して同じ名前で書き出しても、同じ直しがもう一度かかる。
// 画像のパスは、このファイルのあるフォルダからの相対パス。

// 値のある項目だけを書きかえる。
struct MaterialEdit
{
	std::optional<Vec4> diffuse;
	std::optional<Vec4> ambient;
	std::optional<Vec4> specular;
	std::optional<Vec4> emissive;
	std::optional<float> power;
	std::optional<bool> double_sided;
	// TextureSlot を添字にした画像のパス。空の文字列なら外す。
	std::array<std::optional<std::string>, kTextureSlotCount> textures;
	std::optional<BlendMode> blend;
	std::optional<int> blend_strength;
	// 中の画像の番号は使わず、下のパスで決める。
	std::optional<Toon> toon;
	std::array<std::optional<std::string>, kToonSlotCount> toon_textures;

	bool empty() const { return *this == MaterialEdit{}; }
	bool operator==(const MaterialEdit&) const = default;
};

// 画像の張り方。
struct TextureOptions
{
	bool wrap_u = true;
	bool wrap_v = true;
	bool height_map = false;
	TextureFilter filter = TextureFilter::kLinear;
	Vec2 uv_scale{1, 1};
	// アルファ用の画像のパス。空なら使わない。
	std::string alpha;

	bool operator==(const TextureOptions&) const = default;
};
TextureOptions OptionsOf(const Texture& texture);

// 元のクリップから切り出す 1 つ分。範囲はフレーム単位で、無ければ端まで。
struct ClipEdit
{
	std::string name;
	std::optional<float> start;
	std::optional<float> end;
	bool loop = false;
	bool additive = false;

	bool operator==(const ClipEdit&) const = default;
};

struct Recipe
{
	float scale = 1.0f;
	// X → Y → Z の順に回す角度 (度)。
	Vec3 rotation;
	bool rebuild_normals = false;
	float smoothing_angle = 60.0f;
	bool normalize_weights = true;
	// 自己発光の色だけがあって画像が無いマテリアルの、自己発光を消す。
	bool clear_emissive = false;
	// 黒いアンビエントを、ディフューズと同じ色にする。
	bool fill_ambient = false;

	// キーは、下の MaterialKeys・TextureKeys・ClipKeys が返す名前。
	std::map<std::string, MaterialEdit> materials;
	std::map<std::string, std::string> textures;
	std::map<std::string, TextureOptions> texture_options;
	// 空の一覧なら、そのクリップを消す。
	std::map<std::string, std::vector<ClipEdit>> clips;

	SaveOptions save;
	// 書き出し先。このファイルのあるフォルダからの相対パスで、空なら「モデル名.mv1」。
	std::string output;
	// 画像をコピーするフォルダ。空なら「モデル名_textures」。
	std::string texture_folder;

	bool operator==(const Recipe&) const = default;
};

// モデルの中で重ならない名前。同じ名前があれば 2 つ目から「名前#2」のようにする。
std::vector<std::string> MaterialKeys(const ModelDocument& document);
std::vector<std::string> TextureKeys(const ModelDocument& document);
std::vector<std::string> ClipKeys(const ModelDocument& document);

// モデルの隣に置く、直しのファイルの名前。.mv1 だけは「モデル名.mv1.dxe.json」。
std::filesystem::path RecipePathFor(const std::filesystem::path& model_path);
// recipe_path は直しのファイルの場所 (まだ無くてもよい)。
std::filesystem::path OutputPathFor(const std::filesystem::path& model_path,
                                    const Recipe& recipe,
                                    const std::filesystem::path& recipe_path);
Result<Recipe> LoadRecipe(const std::filesystem::path& path);
Result<void> SaveRecipe(const Recipe& recipe, const std::filesystem::path& path);
std::string RecipeToJson(const Recipe& recipe);
Result<Recipe> RecipeFromJson(const std::string& text);

struct AppliedRecipe
{
	ModelDocument document;
	// 相手が見つからなかった直しなど。
	std::vector<std::string> warnings;
};

// directory は、Recipe の中の画像のパスの起点。
AppliedRecipe ApplyRecipe(const ModelDocument& original,
                          const Recipe& recipe,
                          const std::filesystem::path& directory);

// Recipe に書く、directory からの相対パス。ドライブが違うときは絶対パスになる。
std::string RelativeRecipePath(const std::filesystem::path& file,
                               const std::filesystem::path& directory);

// 拡大率をノードに持たせず、座標と移動量にかける。どの骨も拡大率は元のままになる。
// Recipe::scale のほか、元のモデルの単位を変えるとき (Blender の 1 m を 100 にする) にも使う。
void ScaleModel(ModelDocument& document, float scale);

// start から end までを切り出し、0 フレームから始まるように詰める。
Clip TrimClip(const Clip& clip, float start, float end);

}  // namespace dxe
