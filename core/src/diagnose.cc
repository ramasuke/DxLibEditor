#include "dxe/diagnose.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include "dxe/skeleton.h"
#include "dxe/text.h"
#include "dxe/texture_files.h"

namespace dxe
{

namespace
{

// DX ライブラリの標準のカメラは 1 を 1 cm くらいに見ると扱いやすい。人の大きさを 160 として、
// アリより小さいか、高い山より大きいものだけを知らせる。
constexpr float kTooSmall = 1.0f;
constexpr float kTooLarge = 100000.0f;

bool IsAbsolutePath(const std::string& path)
{
	return Utf8ToPath(path).is_absolute() || path.starts_with('/');
}

std::string Format(const char* format, float a, float b, float c)
{
	char buffer[256];
	std::snprintf(buffer, sizeof(buffer), format, a, b, c);
	return buffer;
}

class Checker
{
public:
	explicit Checker(const ModelDocument& document) : document_(document) {}

	std::vector<Issue> Check()
	{
		CheckTextures();
		CheckMaterials();
		CheckAmbient();
		CheckMeshes();
		CheckClips();
		CheckPhysics();
		CheckSize();
		return std::move(issues_);
	}

private:
	void Add(IssueKind kind, Severity severity, int index, std::string message)
	{
		issues_.push_back({kind, severity, index, std::move(message)});
	}

	void CheckTextures()
	{
		std::set<int> used;
		for (const Material& material : document_.materials)
		{
			used.insert(material.textures.begin(), material.textures.end());
		}
		used.erase(kNone);
		for (const int index : used)
		{
			const Texture& texture = document_.textures[index];
			const std::string name =
			    texture.source_path.empty() ? texture.name : texture.source_path;
			if (!texture.available())
			{
				Add(IssueKind::kMissingTexture, Severity::kWarning, index,
				    "テクスチャが見つかりません: " + name);
				continue;
			}
			if (texture.has_alpha_image() && texture.alpha_file.empty())
			{
				Add(IssueKind::kMissingAlphaImage, Severity::kWarning, index,
				    "アルファ用の画像が見つかりません: " + texture.alpha_source_path);
			}
			const ImageSupport support = GetImageSupport(texture);
			if (support == ImageSupport::kUnsupported)
			{
				Add(IssueKind::kUnsupportedImage, Severity::kWarning, index,
				    "DX "
				    "ライブラリが開けない形式の画像なので、書き出すときに外しま"
				    "す (PNG "
				    "などに直してください): " +
				        name);
			}
			else if (support == ImageSupport::kConvertible)
			{
				Add(IssueKind::kUnsupportedImage, Severity::kInfo, index,
				    "DX ライブラリが開けない形式の画像なので、書き出すときに "
				    "PNG へ直します: " +
				        name);
			}
			if (IsAbsolutePath(texture.source_path))
			{
				Add(IssueKind::kAbsoluteTexturePath, Severity::kInfo, index,
				    "絶対パスで書かれています "
				    "(書き出すときに相対パスへ直します): " +
				        name);
			}
		}
	}

	void CheckMaterials()
	{
		for (std::size_t i = 0; i < document_.materials.size(); ++i)
		{
			const Material& material = document_.materials[i];
			const Vec4& e = material.emissive;
			if (material.texture(TextureSlot::kEmissive) == kNone &&
			    std::max({e.x, e.y, e.z}) > 0.0f)
			{
				Add(IssueKind::kGreyEmissive, Severity::kInfo, static_cast<int>(i),
				    "自己発光の色が付いていて、影の部分も明るくなります: " + material.name);
			}
		}
	}

	void CheckAmbient()
	{
		const auto count = std::ranges::count_if(
		    document_.materials, [](const Material& m) { return m.has_black_ambient(); });
		if (count > 0 && document_.triangle_count() > 0)
		{
			Add(IssueKind::kBlackAmbient, Severity::kInfo, kNone,
			    "アンビエントが黒いので、光の当たらない面が真っ黒になります "
			    "(マテリアル " +
			        std::to_string(count) + " 個)");
		}
	}

	void CheckMeshes()
	{
		for (std::size_t i = 0; i < document_.meshes.size(); ++i)
		{
			const Mesh& mesh = document_.meshes[i];
			const int index = static_cast<int>(i);
			if (mesh.normals.empty())
			{
				Add(IssueKind::kNoNormals, Severity::kWarning, index,
				    "法線がありません (「法線を作り直す」を使ってください): " + mesh.name);
			}
			const bool textured = std::ranges::any_of(
			    mesh.materials,
			    [this](int material)
			    {
				    const auto& textures = document_.materials[material].textures;
				    return std::ranges::any_of(textures, [](int t) { return t != kNone; });
			    });
			if (textured && mesh.uvs[0].empty())
			{
				Add(IssueKind::kNoUv, Severity::kWarning, index,
				    "UV が無いのでテクスチャを貼れません: " + mesh.name);
			}
			const int over = CountVerticesOverBoneLimit(mesh, kMaxBonesPerVertex);
			if (over > 0)
			{
				Add(IssueKind::kTooManyBones, Severity::kInfo, index,
				    "骨が 9 本以上付いた頂点が " + std::to_string(over) +
				        " 個あります (書き出すときに 8 本へ減らします): " + mesh.name);
			}
			const int count = CountUnnormalizedVertices(mesh);
			if (count > 0)
			{
				Add(IssueKind::kWeightSum, Severity::kWarning, index,
				    "ウェイトの合計が 1 でない頂点が " + std::to_string(count) +
				        " 個あります: " + mesh.name);
			}
		}
	}

	void CheckClips()
	{
		constexpr int kNamesToShow = 3;
		int count = 0;
		std::string names;
		for (const Clip& clip : document_.clips)
		{
			if (IsStillClip(clip) && ++count <= kNamesToShow)
			{
				names += (names.empty() ? "" : "、") + clip.name;
			}
		}
		if (count > kNamesToShow)
		{
			names += " ほか " + std::to_string(count - kNamesToShow) + " 個";
		}
		if (count > 0)
		{
			Add(IssueKind::kStillClips, Severity::kWarning, kNone,
			    "動きが入っていないアニメーションです (最初から最後まで同じ姿勢): " + names);
		}
	}

	// DX ライブラリの物理は骨の行列をそのまま使うので、拡大の付いた骨では剛体が飛んでいく。
	void CheckPhysics()
	{
		if (document_.rigid_bodies.empty())
		{
			return;
		}
		const std::vector<Vec3> scales = WorldScales(document_);
		const auto scaled = [&scales](const RigidBody& body)
		{
			if (body.node < 0 || body.node >= static_cast<int>(scales.size()))
			{
				return false;
			}
			const Vec3 s = scales[body.node];
			return std::abs(s.x - 1.0f) > 1e-3f || std::abs(s.y - 1.0f) > 1e-3f ||
			       std::abs(s.z - 1.0f) > 1e-3f;
		};
		if (std::ranges::any_of(document_.rigid_bodies, scaled))
		{
			Add(IssueKind::kScaledPhysicsBones, Severity::kWarning, kNone,
			    "物理の剛体が、拡大の付いた骨に付いています。DX ライブラリの物理では、剛体が飛んでいきます");
		}
	}

	void CheckSize()
	{
		if (document_.z_up)
		{
			Add(IssueKind::kZUp, Severity::kWarning, kNone,
			    "Z が上のモデルです。寝て見えるときは X を 90 "
			    "度回してください");
		}
		const Bounds bounds = ComputeBounds(document_);
		const Vec3 size = bounds.size();
		const float longest = std::max({size.x, size.y, size.z});
		if (bounds.valid && (longest < kTooSmall || longest > kTooLarge))
		{
			Add(IssueKind::kUnusualSize, Severity::kWarning, kNone,
			    Format(longest < kTooSmall ? "とても小さいモデルです (%g x %g x %g)"
			                               : "とても大きいモデルです (%g x %g x %g)",
			           size.x, size.y, size.z));
		}
	}

	const ModelDocument& document_;
	std::vector<Issue> issues_;
};

constexpr float kStillTolerance = 1e-4f;

bool Near(float a, float b) { return std::abs(a - b) <= kStillTolerance * (1.0f + std::abs(a)); }
bool Near(const Vec3& a, const Vec3& b)
{
	return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z);
}
bool Near(const Quat& a, const Quat& b)
{
	// q と -q は同じ向き。
	const float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
	return std::abs(dot) >= 1.0f - 1e-7f;
}

template <class T>
bool IsStill(const std::vector<Key<T>>& keys)
{
	return std::ranges::all_of(keys,
	                           [&keys](const Key<T>& k) { return Near(keys[0].value, k.value); });
}

}  // namespace

bool IsStillClip(const Clip& clip)
{
	if (clip.length < 1.0f || (clip.tracks.empty() && clip.shape_tracks.empty()))
	{
		return false;
	}
	return std::ranges::all_of(clip.tracks,
	                           [](const NodeTrack& t) {
		                           return IsStill(t.translation) && IsStill(t.rotation) &&
		                                  IsStill(t.scale);
	                           }) &&
	       std::ranges::all_of(clip.shape_tracks,
	                           [](const ShapeTrack& t) { return IsStill(t.weight); });
}

int CountUnnormalizedVertices(const Mesh& mesh)
{
	std::vector<float> total(mesh.positions.size(), 0.0f);
	for (const SkinBone& bone : mesh.skin)
	{
		for (const VertexWeight& w : bone.weights)
		{
			total[w.vertex] += w.weight;
		}
	}
	return static_cast<int>(std::ranges::count_if(
	    total, [](float sum) { return sum > 0.0f && std::abs(sum - 1.0f) > 0.01f; }));
}

std::vector<Issue> Diagnose(const ModelDocument& document) { return Checker(document).Check(); }

}  // namespace dxe
