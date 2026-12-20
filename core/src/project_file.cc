#include "dxe/project_file.h"

#include <cstring>
#include <fstream>
#include <type_traits>

#include "dxe/import.h"
#include "dxe/text.h"
#include "import_internal.h"

namespace dxe
{

namespace
{

constexpr char kMagic[8] = {'D', 'X', 'E', 'P', 'R', 'O', 'J', '\0'};
// 項目を足すときは上げて、読む側で if (archive.version >= n) と分ける。
// 2: テクスチャのアルファ用の画像。
constexpr std::uint32_t kVersion = 2;

// すき間の無い、そのまま並べて書ける型。
template <class T>
constexpr bool kIsPlain = (std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) || std::is_enum_v<T> || std::is_same_v<T, Vec2> ||
                          std::is_same_v<T, Vec3> || std::is_same_v<T, Vec4> ||
                          std::is_same_v<T, Quat> || std::is_same_v<T, Mat4> ||
                          std::is_same_v<T, VertexWeight> || std::is_same_v<T, ShapeDelta>;

// 書くときと読むときで、項目の並びを 1 か所 (下の Fields) にまとめる。
class Writer
{
public:
	static constexpr bool kReading = false;
	std::uint32_t version = kVersion;

	void Bytes(void* data, std::size_t size)
	{
		const auto* begin = static_cast<const std::uint8_t*>(data);
		out.insert(out.end(), begin, begin + size);
	}
	std::size_t Count(std::size_t count, std::size_t)
	{
		auto value = static_cast<std::uint64_t>(count);
		Bytes(&value, sizeof(value));
		return count;
	}

	std::vector<std::uint8_t> out;
};

class Reader
{
public:
	static constexpr bool kReading = true;
	std::uint32_t version = kVersion;

	explicit Reader(const std::vector<std::uint8_t>& in) : in_(in) {}

	void Bytes(void* data, std::size_t size)
	{
		if (failed || size > in_.size() - position_)
		{
			failed = true;
			std::memset(data, 0, size);
			return;
		}
		std::memcpy(data, in_.data() + position_, size);
		position_ += size;
	}
	// 壊れたファイルで大きな領域を取らないように、残りに入る数かを先に確かめる。
	std::size_t Count(std::size_t, std::size_t item_size)
	{
		std::uint64_t value = 0;
		Bytes(&value, sizeof(value));
		if (failed || value > (in_.size() - position_) / item_size)
		{
			failed = true;
			return 0;
		}
		return static_cast<std::size_t>(value);
	}

	bool failed = false;

private:
	const std::vector<std::uint8_t>& in_;
	std::size_t position_ = 0;
};

template <class A, class... Ts>
void All(A& archive, Ts&... values);

template <class A, class T>
    requires kIsPlain<T>
void Fields(A& archive, T& value)
{
	archive.Bytes(&value, sizeof(T));
}

// 壊れたファイルの 0 と 1 以外の値を、そのまま bool にしない。
template <class A>
void Fields(A& archive, bool& value)
{
	std::uint8_t byte = value ? 1 : 0;
	archive.Bytes(&byte, 1);
	value = byte != 0;
}

template <class A>
void Fields(A& archive, std::string& text)
{
	text.resize(archive.Count(text.size(), 1));
	archive.Bytes(text.data(), text.size());
}

template <class A, class T>
void Fields(A& archive, std::vector<T>& items)
{
	const std::size_t count = archive.Count(items.size(), kIsPlain<T> ? sizeof(T) : 1);
	if constexpr (kIsPlain<T>)
	{
		items.resize(count);
		archive.Bytes(items.data(), count * sizeof(T));
	}
	else
	{
		if constexpr (A::kReading)
		{
			items.clear();
			for (std::size_t i = 0; i < count && !archive.failed; ++i)
			{
				Fields(archive, items.emplace_back());
			}
		}
		else
		{
			for (T& item : items)
			{
				Fields(archive, item);
			}
		}
	}
}

template <class A, class T, std::size_t N>
void Fields(A& archive, std::array<T, N>& items)
{
	for (T& item : items)
	{
		Fields(archive, item);
	}
}

template <class A>
void Fields(A& archive, std::filesystem::path& path)
{
	std::string text = PathToUtf8(path);
	Fields(archive, text);
	if constexpr (A::kReading)
	{
		path = Utf8ToPath(text);
	}
}

template <class A>
void Fields(A& archive, Node& v)
{
	All(archive, v.name, v.parent, v.translation, v.rotation, v.scale, v.visible);
}

template <class A>
void Fields(A& archive, Texture& v)
{
	std::vector<std::uint8_t> embedded;
	if constexpr (!A::kReading)
	{
		embedded = v.embedded != nullptr ? *v.embedded : std::vector<std::uint8_t>();
	}
	All(archive, v.name, v.source_path, v.file, embedded, v.wrap_u, v.wrap_v, v.height_map,
	    v.filter, v.uv_scale);
	if (archive.version >= 2)
	{
		All(archive, v.alpha_source_path, v.alpha_file);
	}
	if constexpr (A::kReading)
	{
		v.embedded = embedded.empty() ? nullptr
		                              : std::make_shared<const std::vector<std::uint8_t>>(
		                                    std::move(embedded));
	}
}

template <class A>
void Fields(A& archive, Toon& v)
{
	All(archive, v.enabled, v.textures, v.blends, v.outline_width, v.outline_dots, v.outline_color);
}

template <class A>
void Fields(A& archive, Material& v)
{
	All(archive, v.name, v.diffuse, v.ambient, v.specular, v.emissive, v.power, v.double_sided,
	    v.textures, v.blend, v.blend_strength, v.toon);
}

template <class A>
void Fields(A& archive, SkinBone& v)
{
	All(archive, v.node, v.inverse_bind, v.weights);
}

template <class A>
void Fields(A& archive, Shape& v)
{
	All(archive, v.name, v.has_normals, v.deltas);
}

template <class A>
void Fields(A& archive, EdgeMark& v)
{
	All(archive, v.a, v.b, v.sharp, v.seam);
}

template <class A>
void Fields(A& archive, Mesh& v)
{
	All(archive, v.name, v.node, v.positions, v.indices, v.normals, v.uvs, v.colors, v.materials,
	    v.triangle_materials, v.polygons, v.edge_marks, v.outline_scales, v.skin, v.shapes);
}

template <class A>
void Fields(A& archive, Easing& v)
{
	All(archive, v.mode, v.out, v.in);
}

template <class A, class T>
void Fields(A& archive, Key<T>& v)
{
	All(archive, v.time, v.value, v.easing);
}

template <class A>
void Fields(A& archive, NodeTrack& v)
{
	All(archive, v.node, v.translation, v.rotation, v.scale);
}

template <class A>
void Fields(A& archive, ShapeTrack& v)
{
	All(archive, v.mesh, v.shape, v.weight);
}

template <class A>
void Fields(A& archive, Clip& v)
{
	All(archive, v.name, v.fps, v.length, v.tracks, v.shape_tracks, v.loop, v.additive);
}

template <class A>
void Fields(A& archive, RigidBody& v)
{
	All(archive, v.name, v.node, v.shape, v.motion, v.size, v.position, v.rotation, v.mass,
	    v.linear_damping, v.angular_damping, v.restitution, v.friction, v.group, v.collides_with);
}

template <class A>
void Fields(A& archive, Joint& v)
{
	All(archive, v.name, v.body_a, v.body_b, v.position, v.rotation, v.move_min, v.move_max,
	    v.turn_min, v.turn_max, v.move_spring, v.turn_spring);
}

template <class A>
void Fields(A& archive, ModelDocument& v)
{
	All(archive, v.name, v.z_up, v.nodes, v.meshes, v.materials, v.textures, v.clips,
	    v.rigid_bodies, v.joints);
}

template <class A, class... Ts>
void All(A& archive, Ts&... values)
{
	(Fields(archive, values), ...);
}

}  // namespace

bool IsProject(const std::filesystem::path& path)
{
	return ToLowerAscii(PathToUtf8(path.extension())) == ".dxe";
}

Result<Project> LoadProject(const std::filesystem::path& path)
{
	const auto bytes = ReadFile(path);
	if (!bytes)
	{
		return Error{bytes.error()};
	}
	const Error broken{"プロジェクトのファイルが壊れています: " + PathToUtf8(path)};
	Reader reader(*bytes);
	char magic[sizeof(kMagic)];
	reader.Bytes(magic, sizeof(magic));
	reader.Bytes(&reader.version, sizeof(reader.version));
	if (reader.failed || std::memcmp(magic, kMagic, sizeof(kMagic)) != 0)
	{
		return Error{"DxLibEditor のプロジェクトではありません: " + PathToUtf8(path)};
	}
	if (reader.version > kVersion)
	{
		return Error{"新しい版の DxLibEditor で保存されたプロジェクトです: " + PathToUtf8(path)};
	}
	std::string recipe;
	Project project;
	Fields(reader, recipe);
	Fields(reader, project.document);
	if (reader.failed)
	{
		return broken;
	}
	auto parsed = RecipeFromJson(recipe);
	const auto checked = CheckConsistency(project.document);
	if (!parsed || !checked)
	{
		return broken;
	}
	project.recipe = std::move(*parsed);
	project.document.source = path;

	// 画像は、プロジェクトごと別の場所へ移しても見つかるようにする。
	std::error_code error;
	for (Texture& texture : project.document.textures)
	{
		const auto beside = path.parent_path() / texture.file;
		if (!texture.file.empty() && std::filesystem::is_regular_file(beside, error))
		{
			texture.file = beside.lexically_normal();
		}
		else
		{
			texture.file = FindTextureFile(path, {PathToUtf8(texture.file), texture.source_path});
		}
	}
	return project;
}

Result<void> SaveProject(const Project& project, const std::filesystem::path& path)
{
	Writer writer;
	writer.Bytes(const_cast<char*>(kMagic), sizeof(kMagic));
	writer.Bytes(&writer.version, sizeof(writer.version));
	std::string recipe = RecipeToJson(project.recipe);
	Fields(writer, recipe);
	ModelDocument document = project.document;
	for (Texture& texture : document.textures)
	{
		if (!texture.file.empty())
		{
			texture.file = Utf8ToPath(RelativeRecipePath(texture.file, path.parent_path()));
		}
	}
	Fields(writer, document);

	// 途中で失敗しても元のファイルが残るように、別名で書いてから入れかえる。
	const Error failed{"プロジェクトを保存できませんでした: " + PathToUtf8(path)};
	std::filesystem::path temporary = path;
	temporary += ".tmp";
	{
		std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
		out.write(reinterpret_cast<const char*>(writer.out.data()),
		          static_cast<std::streamsize>(writer.out.size()));
		out.flush();
		if (!out)
		{
			return failed;
		}
	}
	std::error_code error;
	std::filesystem::rename(temporary, path, error);
	if (error)
	{
		return failed;
	}
	return {};
}

}  // namespace dxe
