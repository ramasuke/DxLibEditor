#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "cgltf.h"
#include "dxe/import.h"
#include "dxe/text.h"
#include "import_internal.h"

namespace dxe
{

namespace
{

// glTF の時刻は秒だけで、フレームレートの情報が無い。
constexpr float kFps = 30.0f;

struct DataDeleter
{
	void operator()(cgltf_data* data) const { cgltf_free(data); }
};

// 日本語のパスを開けるように、自分で読む。
cgltf_result ReadExternalFile(const cgltf_memory_options*,
                              const cgltf_file_options*,
                              const char* path,
                              cgltf_size* size,
                              void** data)
{
	const auto bytes = ReadFile(Utf8ToPath(path));
	if (!bytes)
	{
		return cgltf_result_file_not_found;
	}
	// cgltf は *size が 0 でなければ、その長さだけを使う。
	const cgltf_size wanted = *size != 0 ? *size : bytes->size();
	if (wanted > bytes->size())
	{
		return cgltf_result_data_too_short;
	}
	*data = std::malloc(std::max<cgltf_size>(wanted, 1));
	if (*data == nullptr)
	{
		return cgltf_result_out_of_memory;
	}
	std::memcpy(*data, bytes->data(), wanted);
	*size = wanted;
	return cgltf_result_success;
}

void ReleaseExternalFile(const cgltf_memory_options*, const cgltf_file_options*, void* data)
{
	std::free(data);
}

std::string ToString(const char* s) { return s == nullptr ? std::string() : std::string(s); }

// glTF の行列は列優先の列ベクトルなので、並びはそのまま行ベクトルの行列になる。
Mat4 ToMat4(const float* m)
{
	Mat4 out;
	for (int r = 0; r < 4; ++r)
	{
		for (int c = 0; c < 4; ++c)
		{
			out.m[r][c] = m[r * 4 + c];
		}
	}
	return out;
}

class GltfReader
{
public:
	GltfReader(const cgltf_data& data,
	           const cgltf_options& options,
	           const std::filesystem::path& path)
	    : data_(data), options_(options), path_(path)
	{
	}

	ModelDocument Read()
	{
		AddTextures();
		AddMaterials();
		AddNodes();
		mesh_of_node_.assign(data_.nodes_count, kNone);
		for (cgltf_size i = 0; i < data_.nodes_count; ++i)
		{
			if (data_.nodes[i].mesh != nullptr)
			{
				AddMesh(static_cast<int>(i), data_.nodes[i]);
			}
		}
		for (cgltf_size i = 0; i < data_.animations_count; ++i)
		{
			AddClip(data_.animations[i], i);
		}
		return std::move(document_);
	}

private:
	std::shared_ptr<const std::vector<std::uint8_t>> ReadEmbedded(const cgltf_image& image) const
	{
		if (image.buffer_view != nullptr)
		{
			const std::uint8_t* bytes = cgltf_buffer_view_data(image.buffer_view);
			if (bytes != nullptr)
			{
				return std::make_shared<const std::vector<std::uint8_t>>(
				    bytes, bytes + image.buffer_view->size);
			}
		}
		const std::string uri = ToString(image.uri);
		const std::size_t comma = uri.find(',');
		if (uri.rfind("data:", 0) != 0 || comma == std::string::npos)
		{
			return nullptr;
		}
		const char* base64 = image.uri + comma + 1;
		const std::size_t length = std::strlen(base64);
		std::size_t size = length / 4 * 3;
		for (std::size_t i = length; i > 0 && base64[i - 1] == '='; --i)
		{
			--size;
		}
		void* decoded = nullptr;
		if (cgltf_load_buffer_base64(&options_, size, base64, &decoded) != cgltf_result_success)
		{
			return nullptr;
		}
		const auto* bytes = static_cast<const std::uint8_t*>(decoded);
		auto out = std::make_shared<const std::vector<std::uint8_t>>(bytes, bytes + size);
		std::free(decoded);
		return out;
	}

	void AddTextures()
	{
		for (cgltf_size i = 0; i < data_.textures_count; ++i)
		{
			const cgltf_texture& source = data_.textures[i];
			Texture texture;
			texture.name = ToString(source.name);
			if (source.image != nullptr)
			{
				const cgltf_image& image = *source.image;
				texture.embedded = ReadEmbedded(image);
				if (texture.name.empty())
				{
					texture.name = ToString(image.name);
				}
				if (texture.embedded == nullptr && image.uri != nullptr)
				{
					std::string uri = ToString(image.uri);
					uri.resize(cgltf_decode_uri(uri.data()));
					texture.source_path = uri;
					texture.file = FindTextureFile(path_, {uri});
				}
			}
			if (texture.name.empty())
			{
				texture.name = texture.source_path.empty()
				                   ? "texture" + std::to_string(i)
				                   : PathToUtf8(Utf8ToPath(texture.source_path).stem());
			}
			if (source.sampler != nullptr)
			{
				texture.wrap_u = source.sampler->wrap_s != cgltf_wrap_mode_clamp_to_edge;
				texture.wrap_v = source.sampler->wrap_t != cgltf_wrap_mode_clamp_to_edge;
			}
			document_.textures.push_back(std::move(texture));
		}
	}

	int TextureOf(const cgltf_texture_view& view) const
	{
		return view.texture == nullptr
		           ? kNone
		           : static_cast<int>(cgltf_texture_index(&data_, view.texture));
	}

	void AddMaterials()
	{
		for (cgltf_size i = 0; i < data_.materials_count; ++i)
		{
			const cgltf_material& source = data_.materials[i];
			Material material;
			material.name =
			    source.name != nullptr ? ToString(source.name) : "material" + std::to_string(i);
			float roughness = 1.0f;
			if (source.has_pbr_metallic_roughness)
			{
				const cgltf_pbr_metallic_roughness& pbr = source.pbr_metallic_roughness;
				material.diffuse = {pbr.base_color_factor[0], pbr.base_color_factor[1],
				                    pbr.base_color_factor[2], 1.0f};
				if (source.alpha_mode == cgltf_alpha_mode_blend)
				{
					material.diffuse.w = pbr.base_color_factor[3];
				}
				material.texture(TextureSlot::kDiffuse) = TextureOf(pbr.base_color_texture);
				// 粗さはテクスチャ側にあることが多いので、そのときは平均的な値とみなす。
				roughness =
				    pbr.metallic_roughness_texture.texture != nullptr ? 0.7f : pbr.roughness_factor;
			}
			const float shine = (1.0f - roughness) * 0.5f;
			material.specular = {shine, shine, shine, 0.0f};
			const float alpha = std::max(roughness * roughness, 0.05f);
			material.power = std::clamp(2.0f / (alpha * alpha) - 2.0f, 0.0f, 128.0f);
			material.emissive = {source.emissive_factor[0], source.emissive_factor[1],
			                     source.emissive_factor[2], 0.0f};
			material.texture(TextureSlot::kNormal) = TextureOf(source.normal_texture);
			material.texture(TextureSlot::kEmissive) = TextureOf(source.emissive_texture);
			material.double_sided = source.double_sided;
			// OPAQUE の画像のアルファは使わない決まりなので、透けない描き方にする。
			material.blend = source.alpha_mode == cgltf_alpha_mode_opaque ? BlendMode::kNone
			                                                              : BlendMode::kAlpha;
			document_.materials.push_back(std::move(material));
		}
	}

	void AddNodes()
	{
		for (cgltf_size i = 0; i < data_.nodes_count; ++i)
		{
			const cgltf_node& source = data_.nodes[i];
			Node node;
			node.name = source.name != nullptr ? ToString(source.name) : "node" + std::to_string(i);
			node.parent = source.parent == nullptr
			                  ? kNone
			                  : static_cast<int>(cgltf_node_index(&data_, source.parent));
			if (source.has_matrix)
			{
				const Transform transform = Decompose(ToMat4(source.matrix));
				node.translation = transform.translation;
				node.rotation = transform.rotation;
				node.scale = transform.scale;
			}
			else
			{
				const float* t = source.translation;
				const float* r = source.rotation;
				const float* s = source.scale;
				if (source.has_translation)
				{
					node.translation = {t[0], t[1], t[2]};
				}
				if (source.has_rotation)
				{
					node.rotation = Normalize(Quat{r[0], r[1], r[2], r[3]});
				}
				if (source.has_scale)
				{
					node.scale = {s[0], s[1], s[2]};
				}
			}
			node.translation = FlipZ(node.translation);
			node.rotation = FlipZ(node.rotation);
			document_.nodes.push_back(std::move(node));
		}
	}

	static std::vector<Vec3> ReadVec3(const cgltf_accessor& accessor)
	{
		std::vector<Vec3> out(accessor.count);
		for (cgltf_size i = 0; i < accessor.count; ++i)
		{
			cgltf_accessor_read_float(&accessor, i, &out[i].x, 3);
		}
		return out;
	}

	static std::vector<Vec4> ReadVec4(const cgltf_accessor& accessor)
	{
		std::vector<Vec4> out(accessor.count, Vec4{0, 0, 0, 1});
		for (cgltf_size i = 0; i < accessor.count; ++i)
		{
			cgltf_accessor_read_float(&accessor, i, &out[i].x, cgltf_num_components(accessor.type));
		}
		return out;
	}

	void AddMesh(int node_index, const cgltf_node& node)
	{
		Mesh mesh;
		mesh.name = node.mesh->name != nullptr ? ToString(node.mesh->name) : ToString(node.name);
		mesh.node = node_index;
		if (node.skin != nullptr)
		{
			for (cgltf_size j = 0; j < node.skin->joints_count; ++j)
			{
				SkinBone bone;
				bone.node = static_cast<int>(cgltf_node_index(&data_, node.skin->joints[j]));
				if (node.skin->inverse_bind_matrices != nullptr)
				{
					float m[16];
					cgltf_accessor_read_float(node.skin->inverse_bind_matrices, j, m, 16);
					bone.inverse_bind = FlipZ(ToMat4(m));
				}
				mesh.skin.push_back(std::move(bone));
			}
		}
		for (cgltf_size t = 0; t < node.mesh->target_names_count; ++t)
		{
			mesh.shapes.push_back({ToString(node.mesh->target_names[t])});
		}
		for (cgltf_size p = 0; p < node.mesh->primitives_count; ++p)
		{
			AddPrimitive(mesh, node.mesh->primitives[p]);
		}
		std::erase_if(mesh.skin, [](const SkinBone& bone) { return bone.weights.empty(); });
		if (mesh.triangle_count() == 0)
		{
			return;
		}
		mesh_of_node_[node_index] = static_cast<int>(document_.meshes.size());
		document_.meshes.push_back(std::move(mesh));
	}

	// 角ごとの値は、ある部品と無い部品が混ざっていても数がそろうように埋める。
	template <class T>
	static void AppendCorners(std::vector<T>& out,
	                          std::size_t before,
	                          const std::vector<T>& vertices,
	                          const std::vector<std::uint32_t>& indices,
	                          const T& fallback)
	{
		if (vertices.empty() && out.empty())
		{
			return;
		}
		out.resize(before, fallback);
		for (std::uint32_t index : indices)
		{
			out.push_back(index < vertices.size() ? vertices[index] : fallback);
		}
	}

	void AddPrimitive(Mesh& mesh, const cgltf_primitive& primitive)
	{
		if (primitive.type != cgltf_primitive_type_triangles &&
		    primitive.type != cgltf_primitive_type_triangle_strip &&
		    primitive.type != cgltf_primitive_type_triangle_fan)
		{
			return;
		}
		std::vector<Vec3> positions;
		std::vector<Vec3> normals;
		std::array<std::vector<Vec2>, kMaxUvSets> uvs;
		std::vector<Vec4> colors;
		std::vector<const cgltf_attribute*> joints;
		std::vector<const cgltf_attribute*> weights;
		for (cgltf_size a = 0; a < primitive.attributes_count; ++a)
		{
			const cgltf_attribute& attribute = primitive.attributes[a];
			switch (attribute.type)
			{
				case cgltf_attribute_type_position:
					positions = ReadVec3(*attribute.data);
					break;
				case cgltf_attribute_type_normal:
					normals = ReadVec3(*attribute.data);
					break;
				case cgltf_attribute_type_texcoord:
					if (attribute.index < kMaxUvSets)
					{
						std::vector<Vec2>& uv = uvs[attribute.index];
						uv.resize(attribute.data->count);
						for (cgltf_size i = 0; i < uv.size(); ++i)
						{
							cgltf_accessor_read_float(attribute.data, i, &uv[i].x, 2);
						}
					}
					break;
				case cgltf_attribute_type_color:
					if (attribute.index == 0)
					{
						colors = ReadVec4(*attribute.data);
					}
					break;
				case cgltf_attribute_type_joints:
					joints.push_back(&attribute);
					break;
				case cgltf_attribute_type_weights:
					weights.push_back(&attribute);
					break;
				default:
					break;
			}
		}
		if (positions.empty())
		{
			return;
		}
		std::vector<std::uint32_t> indices = ReadTriangles(primitive, positions.size());

		const auto base = static_cast<std::uint32_t>(mesh.positions.size());
		const std::size_t corner_base = mesh.indices.size();
		for (const Vec3& p : positions)
		{
			mesh.positions.push_back(FlipZ(p));
		}
		for (Vec3& n : normals)
		{
			n = FlipZ(Normalize(n));
		}
		for (std::uint32_t index : indices)
		{
			mesh.indices.push_back(base + index);
		}
		if (normals.empty())
		{
			normals = MakeFlatNormals(mesh, indices, base, positions.size());
		}
		AppendCorners(mesh.normals, corner_base, normals, indices, Vec3{0, 1, 0});
		for (int set = 0; set < kMaxUvSets; ++set)
		{
			AppendCorners(mesh.uvs[set], corner_base, uvs[set], indices, Vec2{});
		}
		AppendCorners(mesh.colors, corner_base, colors, indices, Vec4{1, 1, 1, 1});

		const auto slot = static_cast<std::uint32_t>(SlotOf(mesh, primitive.material));
		mesh.triangle_materials.resize(mesh.triangle_count(), slot);

		AddWeights(mesh, joints, weights, base);
		AddTargets(mesh, primitive, base);
	}

	static std::vector<std::uint32_t> ReadTriangles(const cgltf_primitive& primitive,
	                                                std::size_t vertex_count)
	{
		std::vector<std::uint32_t> source;
		if (primitive.indices != nullptr)
		{
			for (cgltf_size i = 0; i < primitive.indices->count; ++i)
			{
				source.push_back(
				    static_cast<std::uint32_t>(cgltf_accessor_read_index(primitive.indices, i)));
			}
		}
		else
		{
			for (std::uint32_t i = 0; i < vertex_count; ++i)
			{
				source.push_back(i);
			}
		}

		std::vector<std::uint32_t> out;
		const auto add = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c)
		{
			if (a < vertex_count && b < vertex_count && c < vertex_count)
			{
				out.insert(out.end(), {a, b, c});
			}
		};
		if (primitive.type == cgltf_primitive_type_triangles)
		{
			for (std::size_t i = 0; i + 2 < source.size(); i += 3)
			{
				add(source[i], source[i + 1], source[i + 2]);
			}
		}
		else
		{
			const bool fan = primitive.type == cgltf_primitive_type_triangle_fan;
			for (std::size_t i = 2; i < source.size(); ++i)
			{
				if (fan)
				{
					add(source[0], source[i - 1], source[i]);
				}
				else if (i % 2 == 0)
				{
					add(source[i - 2], source[i - 1], source[i]);
				}
				else
				{
					add(source[i - 1], source[i - 2], source[i]);
				}
			}
		}
		return out;
	}

	// 法線の無い部品は、頂点ごとに周りの面の向きを平均する。
	static std::vector<Vec3> MakeFlatNormals(const Mesh& mesh,
	                                         const std::vector<std::uint32_t>& indices,
	                                         std::uint32_t base,
	                                         std::size_t vertex_count)
	{
		std::vector<Vec3> normals(vertex_count);
		for (std::size_t i = 0; i + 2 < indices.size(); i += 3)
		{
			const Vec3& a = mesh.positions[base + indices[i]];
			const Vec3& b = mesh.positions[base + indices[i + 1]];
			const Vec3& c = mesh.positions[base + indices[i + 2]];
			// 座標は Z を反転したあとなので、外積の向きも逆になる。
			const Vec3 normal = Cross(c - a, b - a);
			for (int k = 0; k < 3; ++k)
			{
				normals[indices[i + k]] = normals[indices[i + k]] + normal;
			}
		}
		for (Vec3& n : normals)
		{
			n = Normalize(n);
		}
		return normals;
	}

	int SlotOf(Mesh& mesh, const cgltf_material* material)
	{
		int index = kNone;
		if (material != nullptr)
		{
			index = static_cast<int>(cgltf_material_index(&data_, material));
		}
		else
		{
			if (default_material_ == kNone)
			{
				default_material_ = static_cast<int>(document_.materials.size());
				document_.materials.push_back({.name = "default"});
			}
			index = default_material_;
		}
		const auto it = std::find(mesh.materials.begin(), mesh.materials.end(), index);
		if (it != mesh.materials.end())
		{
			return static_cast<int>(it - mesh.materials.begin());
		}
		mesh.materials.push_back(index);
		return static_cast<int>(mesh.materials.size()) - 1;
	}

	static void AddWeights(Mesh& mesh,
	                       const std::vector<const cgltf_attribute*>& joints,
	                       const std::vector<const cgltf_attribute*>& weights,
	                       std::uint32_t base)
	{
		for (const cgltf_attribute* joint : joints)
		{
			const auto weight = std::find_if(weights.begin(), weights.end(),
			                                 [joint](const cgltf_attribute* w)
			                                 { return w->index == joint->index; });
			if (weight == weights.end())
			{
				continue;
			}
			const cgltf_size count = std::min(joint->data->count, (*weight)->data->count);
			for (cgltf_size v = 0; v < count; ++v)
			{
				cgltf_uint j[4] = {};
				float w[4] = {};
				cgltf_accessor_read_uint(joint->data, v, j, 4);
				cgltf_accessor_read_float((*weight)->data, v, w, 4);
				for (int k = 0; k < 4; ++k)
				{
					if (w[k] > 0.0f && j[k] < mesh.skin.size())
					{
						mesh.skin[j[k]].weights.push_back(
						    {base + static_cast<std::uint32_t>(v), w[k]});
					}
				}
			}
		}
	}

	static void AddTargets(Mesh& mesh, const cgltf_primitive& primitive, std::uint32_t base)
	{
		for (cgltf_size t = 0; t < primitive.targets_count; ++t)
		{
			if (t >= mesh.shapes.size())
			{
				mesh.shapes.push_back({"shape" + std::to_string(t)});
			}
			std::vector<Vec3> positions;
			std::vector<Vec3> normals;
			for (cgltf_size a = 0; a < primitive.targets[t].attributes_count; ++a)
			{
				const cgltf_attribute& attribute = primitive.targets[t].attributes[a];
				if (attribute.type == cgltf_attribute_type_position)
				{
					positions = ReadVec3(*attribute.data);
				}
				else if (attribute.type == cgltf_attribute_type_normal)
				{
					normals = ReadVec3(*attribute.data);
				}
			}
			Shape& shape = mesh.shapes[t];
			shape.has_normals |= !normals.empty();
			for (std::size_t v = 0; v < positions.size(); ++v)
			{
				const Vec3 normal = v < normals.size() ? normals[v] : Vec3{};
				if (positions[v] != Vec3{} || normal != Vec3{})
				{
					shape.deltas.push_back(
					    {base + static_cast<std::uint32_t>(v), FlipZ(positions[v]), FlipZ(normal)});
				}
			}
		}
	}

	struct Sampler
	{
		std::vector<float> times;
		std::vector<float> values;
		cgltf_size width = 0;
		cgltf_interpolation_type interpolation = cgltf_interpolation_type_linear;

		// CUBICSPLINE では 1 つのキーに、入りの傾き・値・出の傾きが並ぶ。
		const float* At(std::size_t key, int part) const
		{
			const bool cubic = interpolation == cgltf_interpolation_type_cubic_spline;
			return &values[(cubic ? key * 3 + part : key) * width];
		}
	};

	static Sampler ReadSampler(const cgltf_animation_sampler& source, cgltf_size width)
	{
		Sampler out;
		out.width = width;
		out.interpolation = source.interpolation;
		out.times.resize(source.input->count);
		cgltf_accessor_unpack_floats(source.input, out.times.data(), out.times.size());
		out.values.resize(source.output->count * cgltf_num_components(source.output->type));
		cgltf_accessor_unpack_floats(source.output, out.values.data(), out.values.size());
		const std::size_t parts =
		    source.interpolation == cgltf_interpolation_type_cubic_spline ? 3 : 1;
		if (out.values.size() < out.times.size() * width * parts)
		{
			out.times.clear();
		}
		return out;
	}

	// DX ライブラリが線形に補間できるキーに直す。offset は値の中の何番目からを使うか。
	template <class T, class Make>
	static std::vector<Key<T>> MakeKeys(
	    const Sampler& sampler, float start, cgltf_size offset, int components, Make make)
	{
		std::vector<Key<T>> keys;
		const auto add = [&](float seconds, const float* v) {
			keys.push_back({(seconds - start) * kFps, make(v)});
		};
		for (std::size_t i = 0; i < sampler.times.size(); ++i)
		{
			const float time = sampler.times[i];
			if (sampler.interpolation != cgltf_interpolation_type_cubic_spline)
			{
				if (sampler.interpolation == cgltf_interpolation_type_step && i > 0)
				{
					// 次のキーの直前まで、前の値のままにする。
					const float before = std::max(time - 0.001f / kFps, sampler.times[i - 1]);
					add(before, sampler.At(i - 1, 0) + offset);
				}
				add(time, sampler.At(i, 0) + offset);
				continue;
			}
			add(time, sampler.At(i, 1) + offset);
			if (i + 1 == sampler.times.size())
			{
				break;
			}
			const float span = sampler.times[i + 1] - time;
			const int steps = static_cast<int>(std::ceil(span * kFps));
			for (int s = 1; s < steps; ++s)
			{
				const float t = static_cast<float>(s) / static_cast<float>(steps);
				const float t2 = t * t;
				const float t3 = t2 * t;
				std::array<float, 4> value{};
				for (int c = 0; c < components; ++c)
				{
					value[c] = (2 * t3 - 3 * t2 + 1) * sampler.At(i, 1)[offset + c] +
					           (t3 - 2 * t2 + t) * span * sampler.At(i, 2)[offset + c] +
					           (-2 * t3 + 3 * t2) * sampler.At(i + 1, 1)[offset + c] +
					           (t3 - t2) * span * sampler.At(i + 1, 0)[offset + c];
				}
				add(time + span * t, value.data());
			}
		}
		return keys;
	}

	void AddClip(const cgltf_animation& source, cgltf_size index)
	{
		float start = 0.0f;
		float end = 0.0f;
		bool first = true;
		for (cgltf_size i = 0; i < source.samplers_count; ++i)
		{
			const Sampler sampler = ReadSampler(source.samplers[i], 0);
			if (!sampler.times.empty())
			{
				start = first ? sampler.times.front() : std::min(start, sampler.times.front());
				end = first ? sampler.times.back() : std::max(end, sampler.times.back());
				first = false;
			}
		}
		Clip clip;
		clip.name =
		    source.name != nullptr ? ToString(source.name) : "animation" + std::to_string(index);
		clip.fps = kFps;
		clip.length = (end - start) * kFps;

		std::vector<int> track_of_node(data_.nodes_count, kNone);
		for (cgltf_size i = 0; i < source.channels_count; ++i)
		{
			const cgltf_animation_channel& channel = source.channels[i];
			if (channel.target_node == nullptr)
			{
				continue;
			}
			const auto node = static_cast<int>(cgltf_node_index(&data_, channel.target_node));
			if (channel.target_path == cgltf_animation_path_type_weights)
			{
				AddShapeTracks(clip, *channel.sampler, node, start);
				continue;
			}
			if (track_of_node[node] == kNone)
			{
				track_of_node[node] = static_cast<int>(clip.tracks.size());
				clip.tracks.push_back({.node = node});
			}
			NodeTrack& track = clip.tracks[track_of_node[node]];
			switch (channel.target_path)
			{
				case cgltf_animation_path_type_translation:
					track.translation =
					    MakeKeys<Vec3>(ReadSampler(*channel.sampler, 3), start, 0, 3,
					                   [](const float* v) {
						                   return FlipZ(Vec3{v[0], v[1], v[2]});
					                   });
					break;
				case cgltf_animation_path_type_rotation:
					track.rotation =
					    MakeKeys<Quat>(ReadSampler(*channel.sampler, 4), start, 0, 4,
					                   [](const float* v) {
						                   return FlipZ(Normalize(Quat{v[0], v[1], v[2], v[3]}));
					                   });
					break;
				case cgltf_animation_path_type_scale:
					track.scale = MakeKeys<Vec3>(ReadSampler(*channel.sampler, 3), start, 0, 3,
					                             [](const float* v) {
						                             return Vec3{v[0], v[1], v[2]};
					                             });
					break;
				default:
					break;
			}
		}
		std::erase_if(clip.tracks, [](const NodeTrack& track) { return track.empty(); });
		if (!clip.tracks.empty() || !clip.shape_tracks.empty())
		{
			document_.clips.push_back(std::move(clip));
		}
	}

	void AddShapeTracks(Clip& clip, const cgltf_animation_sampler& source, int node, float start)
	{
		const int mesh = mesh_of_node_[node];
		if (mesh == kNone)
		{
			return;
		}
		const std::size_t count = document_.meshes[mesh].shapes.size();
		const Sampler sampler = ReadSampler(source, count);
		for (std::size_t s = 0; s < count; ++s)
		{
			ShapeTrack track{mesh, static_cast<int>(s), {}};
			track.weight = MakeKeys<float>(sampler, start, s, 1, [](const float* v) { return *v; });
			if (!track.weight.empty())
			{
				clip.shape_tracks.push_back(std::move(track));
			}
		}
	}

	const cgltf_data& data_;
	const cgltf_options& options_;
	const std::filesystem::path& path_;
	ModelDocument document_;
	std::vector<int> mesh_of_node_;
	int default_material_ = kNone;
};

}  // namespace

Result<ModelDocument> ImportGltf(const std::filesystem::path& path)
{
	const auto bytes = ReadFile(path);
	if (!bytes)
	{
		return Error{bytes.error()};
	}
	const std::string filename = PathToUtf8(path);
	cgltf_options options = {};
	options.file.read = ReadExternalFile;
	options.file.release = ReleaseExternalFile;

	cgltf_data* parsed = nullptr;
	if (cgltf_parse(&options, bytes->data(), bytes->size(), &parsed) != cgltf_result_success)
	{
		return Error{"glTF を読めませんでした: " + filename};
	}
	const std::unique_ptr<cgltf_data, DataDeleter> data(parsed);
	if (cgltf_load_buffers(&options, data.get(), filename.c_str()) != cgltf_result_success)
	{
		return Error{"glTF の .bin ファイルを読めませんでした: " + filename};
	}
	if (cgltf_validate(data.get()) != cgltf_result_success)
	{
		return Error{"glTF の中身が壊れています: " + filename};
	}
	for (cgltf_size i = 0; i < data->extensions_required_count; ++i)
	{
		const std::string name = ToString(data->extensions_required[i]);
		if (name == "KHR_draco_mesh_compression" || name == "EXT_meshopt_compression")
		{
			return Error{"圧縮された glTF には対応していません (" + name + "): " + filename};
		}
	}
	ModelDocument document = GltfReader(*data, options, path).Read();
	if (document.nodes.empty())
	{
		return Error{"glTF の中にノードがありません: " + filename};
	}
	return document;
}

}  // namespace dxe
