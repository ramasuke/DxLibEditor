#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string_view>

#include "dxe/import.h"
#include "dxe/recipe.h"
#include "dxe/text.h"
#include "import_internal.h"
#include "ufbx.h"

namespace dxe
{

namespace
{

struct SceneDeleter
{
	void operator()(ufbx_scene* scene) const { ufbx_free_scene(scene); }
};
struct BakedDeleter
{
	void operator()(ufbx_baked_anim* anim) const { ufbx_free_baked_anim(anim); }
};

std::string ToString(const ufbx_string& s) { return std::string(s.data, s.length); }

Vec3 ToVec3(const ufbx_vec3& v)
{
	return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

Quat ToQuat(const ufbx_quat& q)
{
	return {static_cast<float>(q.x), static_cast<float>(q.y), static_cast<float>(q.z),
	        static_cast<float>(q.w)};
}

Mat4 ToMat4(const ufbx_matrix& in)
{
	Mat4 out;
	for (int r = 0; r < 4; ++r)
	{
		const Vec3 row = ToVec3(in.cols[r]);
		out.m[r] = {row.x, row.y, row.z, r == 3 ? 1.0f : 0.0f};
	}
	return out;
}

class FbxReader
{
public:
	FbxReader(const ufbx_scene& scene, const std::filesystem::path& path)
	    : scene_(scene), path_(path), node_index_(scene.nodes.count, kNone)
	{
	}

	ModelDocument Read()
	{
		document_.z_up = scene_.settings.axes.up == UFBX_COORDINATE_AXIS_POSITIVE_Z;
		for (const ufbx_node* child : scene_.root_node->children)
		{
			AddNode(*child, kNone);
		}
		for (const ufbx_node* node : scene_.nodes)
		{
			if (node->mesh != nullptr && node_index_[node->typed_id] != kNone)
			{
				AddMesh(*node, *node->mesh);
			}
		}
		for (const ufbx_anim_stack* stack : scene_.anim_stacks)
		{
			AddClip(*stack);
		}
		return std::move(document_);
	}

private:
	void AddNode(const ufbx_node& source, int parent)
	{
		const int index = static_cast<int>(document_.nodes.size());
		node_index_[source.typed_id] = index;
		Node node;
		node.name = ToString(source.name);
		node.parent = parent;
		node.translation = FlipZ(ToVec3(source.local_transform.translation));
		node.rotation = FlipZ(ToQuat(source.local_transform.rotation));
		node.scale = ToVec3(source.local_transform.scale);
		node.visible = source.visible;
		document_.nodes.push_back(std::move(node));
		for (const ufbx_node* child : source.children)
		{
			AddNode(*child, index);
		}
	}

	int AddTexture(const ufbx_texture* source)
	{
		if (source == nullptr)
		{
			return kNone;
		}
		if (source->type != UFBX_TEXTURE_FILE)
		{
			// 重ね合わせなどは、元になっている最初の画像を使う。
			if (source->file_textures.count == 0)
			{
				return kNone;
			}
			source = source->file_textures[0];
		}
		const auto [it, inserted] =
		    textures_.try_emplace(source, static_cast<int>(document_.textures.size()));
		if (!inserted)
		{
			return it->second;
		}
		Texture texture;
		texture.name = ToString(source->name);
		texture.source_path = ToString(source->relative_filename);
		if (texture.source_path.empty())
		{
			texture.source_path = ToString(source->filename);
		}
		texture.file =
		    FindTextureFile(path_, {ToString(source->relative_filename), ToString(source->filename),
		                            ToString(source->absolute_filename)});
		if (source->content.size > 0)
		{
			const auto* bytes = static_cast<const std::uint8_t*>(source->content.data);
			texture.embedded = std::make_shared<const std::vector<std::uint8_t>>(
			    bytes, bytes + source->content.size);
		}
		texture.wrap_u = source->wrap_u == UFBX_WRAP_REPEAT;
		texture.wrap_v = source->wrap_v == UFBX_WRAP_REPEAT;
		document_.textures.push_back(std::move(texture));
		return it->second;
	}

	int AddMaterial(const ufbx_material& source)
	{
		const auto [it, inserted] =
		    materials_.try_emplace(&source, static_cast<int>(document_.materials.size()));
		if (!inserted)
		{
			return it->second;
		}
		const ufbx_material_fbx_maps& fbx = source.fbx;
		const ufbx_material_pbr_maps& pbr = source.pbr;
		const auto color = [](const ufbx_material_map& value, const ufbx_material_map& factor,
		                      const Vec4& fallback) -> Vec4
		{
			if (!value.has_value)
			{
				return fallback;
			}
			const Vec3 c = ToVec3(value.value_vec3) *
			               (factor.has_value ? static_cast<float>(factor.value_real) : 1.0f);
			return {c.x, c.y, c.z, fallback.w};
		};
		Material material;
		material.name = ToString(source.name);
		material.diffuse = color(fbx.diffuse_color, fbx.diffuse_factor, material.diffuse);
		material.ambient = color(fbx.ambient_color, fbx.ambient_factor, material.ambient);
		material.specular = color(fbx.specular_color, fbx.specular_factor, {});
		material.emissive = color(fbx.emission_color, fbx.emission_factor, {});
		material.power = fbx.specular_exponent.has_value
		                     ? static_cast<float>(fbx.specular_exponent.value_real)
		                     : 0.0f;

		const auto texture = [this](std::initializer_list<const ufbx_texture*> choices)
		{
			for (const ufbx_texture* choice : choices)
			{
				const int index = AddTexture(choice);
				if (index != kNone)
				{
					return index;
				}
			}
			return kNone;
		};
		material.texture(TextureSlot::kDiffuse) =
		    texture({fbx.diffuse_color.texture, pbr.base_color.texture});
		material.texture(TextureSlot::kSpecular) =
		    texture({fbx.specular_color.texture, pbr.specular_color.texture});
		material.texture(TextureSlot::kNormal) =
		    texture({fbx.normal_map.texture, fbx.bump.texture, pbr.normal_map.texture});
		const int normal = material.texture(TextureSlot::kNormal);
		if (normal != kNone && fbx.normal_map.texture == nullptr && fbx.bump.texture != nullptr)
		{
			document_.textures[normal].height_map = true;
		}
		material.texture(TextureSlot::kEmissive) =
		    texture({fbx.emission_color.texture, pbr.emission_color.texture});
		const Vec4& e = material.emissive;
		if (e.x + e.y + e.z <= 0.0f)
		{
			// 強さが 0 の自己発光に、ベースの色と同じ画像がつながっていることがある。
			material.texture(TextureSlot::kEmissive) = kNone;
		}
		material.double_sided = source.features.double_sided.enabled;
		document_.materials.push_back(std::move(material));
		return it->second;
	}

	void AddMesh(const ufbx_node& node, const ufbx_mesh& source)
	{
		if (source.num_triangles == 0)
		{
			return;
		}
		const int mesh_index = static_cast<int>(document_.meshes.size());
		Mesh mesh;
		mesh.name = source.name.length > 0 ? ToString(source.name) : ToString(node.name);
		mesh.node = node_index_[node.typed_id];
		mesh.positions.reserve(source.num_vertices);
		for (const ufbx_vec3& p : source.vertices)
		{
			mesh.positions.push_back(FlipZ(ToVec3(p)));
		}

		const ufbx_material_list& materials =
		    node.materials.count > 0 ? node.materials : source.materials;
		for (const ufbx_material* material : materials)
		{
			mesh.materials.push_back(AddMaterial(*material));
		}
		if (mesh.materials.empty())
		{
			if (default_material_ == kNone)
			{
				default_material_ = static_cast<int>(document_.materials.size());
				document_.materials.push_back({.name = "default"});
			}
			mesh.materials.push_back(default_material_);
		}

		const std::size_t corners = source.num_triangles * 3;
		mesh.indices.reserve(corners);
		mesh.triangle_materials.reserve(source.num_triangles);
		std::vector<std::uint32_t> triangles(source.max_face_triangles * 3);
		for (std::size_t f = 0; f < source.faces.count; ++f)
		{
			const std::uint32_t count =
			    ufbx_triangulate_face(triangles.data(), triangles.size(), &source, source.faces[f]);
			std::uint32_t slot = f < source.face_material.count ? source.face_material[f] : 0;
			if (slot >= mesh.materials.size())
			{
				slot = 0;
			}
			for (std::uint32_t t = 0; t < count; ++t)
			{
				mesh.triangle_materials.push_back(slot);
				mesh.polygons.push_back(static_cast<std::uint32_t>(f));
			}
			for (std::uint32_t c = 0; c < count * 3; ++c)
			{
				AddCorner(mesh, source, triangles[c]);
			}
		}
		AddSkin(mesh, source);
		AddShapes(mesh, source, mesh_index);
		document_.meshes.push_back(std::move(mesh));
	}

	static void AddCorner(Mesh& mesh, const ufbx_mesh& source, std::uint32_t index)
	{
		mesh.indices.push_back(source.vertex_indices[index]);
		if (source.vertex_normal.exists)
		{
			const Vec3 normal = ToVec3(ufbx_get_vertex_vec3(&source.vertex_normal, index));
			mesh.normals.push_back(FlipZ(Normalize(normal)));
		}
		for (std::size_t set = 0; set < kMaxUvSets && set < source.uv_sets.count; ++set)
		{
			const ufbx_vec2 uv = ufbx_get_vertex_vec2(&source.uv_sets[set].vertex_uv, index);
			mesh.uvs[set].push_back({static_cast<float>(uv.x), 1.0f - static_cast<float>(uv.y)});
		}
		if (source.vertex_color.exists)
		{
			const ufbx_vec4 c = ufbx_get_vertex_vec4(&source.vertex_color, index);
			mesh.colors.push_back({static_cast<float>(c.x), static_cast<float>(c.y),
			                       static_cast<float>(c.z), static_cast<float>(c.w)});
		}
	}

	void AddSkin(Mesh& mesh, const ufbx_mesh& source)
	{
		if (source.skin_deformers.count == 0)
		{
			return;
		}
		for (const ufbx_skin_cluster* cluster : source.skin_deformers[0]->clusters)
		{
			if (cluster->bone_node == nullptr || cluster->num_weights == 0)
			{
				continue;
			}
			SkinBone bone;
			bone.node = node_index_[cluster->bone_node->typed_id];
			if (bone.node == kNone)
			{
				continue;
			}
			bone.inverse_bind = FlipZ(ToMat4(cluster->geometry_to_bone));
			for (std::size_t i = 0; i < cluster->num_weights; ++i)
			{
				const auto weight = static_cast<float>(cluster->weights[i]);
				if (weight > 0.0f && cluster->vertices[i] < mesh.positions.size())
				{
					bone.weights.push_back({cluster->vertices[i], weight});
				}
			}
			if (!bone.weights.empty())
			{
				mesh.skin.push_back(std::move(bone));
			}
		}
	}

	void AddShapes(Mesh& mesh, const ufbx_mesh& source, int mesh_index)
	{
		for (const ufbx_blend_deformer* deformer : source.blend_deformers)
		{
			for (const ufbx_blend_channel* channel : deformer->channels)
			{
				const ufbx_blend_shape* target = channel->target_shape;
				if (target == nullptr)
				{
					continue;
				}
				Shape shape;
				shape.name =
				    channel->name.length > 0 ? ToString(channel->name) : ToString(target->name);
				for (std::size_t i = 0; i < target->num_offsets; ++i)
				{
					const Vec3 offset = ToVec3(target->position_offsets[i]);
					if (target->offset_vertices[i] < mesh.positions.size() && offset != Vec3{})
					{
						shape.deltas.push_back({target->offset_vertices[i], FlipZ(offset), {}});
					}
				}
				channels_[channel->element_id].push_back(
				    {mesh_index, static_cast<int>(mesh.shapes.size())});
				mesh.shapes.push_back(std::move(shape));
			}
		}
	}

	// 最後のキーの時刻 (秒)。書き出したソフトによっては、キーの無い余りの時間が後ろに付いていて、
	// そのまま使うとループの継ぎ目で動きが止まる。
	static double LastKeyTime(const ufbx_anim_stack& stack)
	{
		double last = stack.time_begin;
		for (const ufbx_anim_layer* layer : stack.layers)
		{
			for (const ufbx_anim_prop& prop : layer->anim_props)
			{
				for (const ufbx_anim_curve* curve : prop.anim_value->curves)
				{
					if (curve != nullptr && curve->keyframes.count > 0)
					{
						last = std::max(last, curve->keyframes[curve->keyframes.count - 1].time);
					}
				}
			}
		}
		return last;
	}

	void AddClip(const ufbx_anim_stack& stack)
	{
		Clip clip;
		clip.name = ToString(stack.name);
		clip.fps = scene_.settings.frames_per_second > 0.0
		               ? static_cast<float>(scene_.settings.frames_per_second)
		               : 30.0f;

		ufbx_bake_opts options = {};
		options.trim_start_time = true;
		options.resample_rate = clip.fps;
		options.minimum_sample_rate = clip.fps;
		options.key_reduction_enabled = true;
		options.key_reduction_rotation = true;
		const std::unique_ptr<ufbx_baked_anim, BakedDeleter> baked(
		    ufbx_bake_anim(&scene_, stack.anim, &options, nullptr));
		if (baked == nullptr)
		{
			return;
		}
		// trim_start_time で、始まりが 0 より後なら 0 に詰めてある。
		const double begin = std::max(baked->playback_time_begin, 0.0);
		double end = LastKeyTime(stack);
		if (baked->playback_time_end > begin)
		{
			end = std::min(end, baked->playback_time_end);
		}
		const auto length = static_cast<float>(std::max(end - begin, 0.0) * clip.fps);
		clip.length = length;

		// 範囲の外のキーがあれば clip.length が伸びるので、最後に length で切る。
		const auto keys = [&clip](const auto& list, bool constant, auto convert)
		{
			std::vector<Key<decltype(convert(list[0].value))>> out;
			for (const auto& key : list)
			{
				out.push_back({static_cast<float>(key.time * clip.fps), convert(key.value)});
				if (constant)
				{
					out.back().time = 0.0f;
					break;
				}
				clip.length = std::max(clip.length, out.back().time);
			}
			return out;
		};
		for (const ufbx_baked_node& node : baked->nodes)
		{
			NodeTrack track;
			track.node = node_index_[node.typed_id];
			if (track.node == kNone)
			{
				continue;
			}
			track.translation = keys(node.translation_keys, node.constant_translation,
			                         [](const ufbx_vec3& v) { return FlipZ(ToVec3(v)); });
			track.rotation = keys(node.rotation_keys, node.constant_rotation,
			                      [](const ufbx_quat& q) { return FlipZ(ToQuat(q)); });
			track.scale = keys(node.scale_keys, node.constant_scale,
			                   [](const ufbx_vec3& v) { return ToVec3(v); });
			if (!track.empty())
			{
				clip.tracks.push_back(std::move(track));
			}
		}
		for (const ufbx_baked_element& element : baked->elements)
		{
			const auto channel = channels_.find(element.element_id);
			if (channel == channels_.end())
			{
				continue;
			}
			for (const ufbx_baked_prop& prop : element.props)
			{
				if (ToString(prop.name) != UFBX_DeformPercent)
				{
					continue;
				}
				for (const auto& [mesh, shape] : channel->second)
				{
					ShapeTrack track{mesh, shape, {}};
					track.weight =
					    keys(prop.keys, prop.constant_value,
					         [](const ufbx_vec3& v) { return static_cast<float>(v.x / 100.0); });
					clip.shape_tracks.push_back(std::move(track));
				}
			}
		}
		if (!clip.tracks.empty() || !clip.shape_tracks.empty())
		{
			document_.clips.push_back(TrimClip(clip, 0.0f, length));
		}
	}

	struct ShapeRef
	{
		int mesh;
		int shape;
	};

	const ufbx_scene& scene_;
	const std::filesystem::path& path_;
	ModelDocument document_;
	std::vector<int> node_index_;
	std::map<const ufbx_texture*, int> textures_;
	std::map<const ufbx_material*, int> materials_;
	std::map<std::uint32_t, std::vector<ShapeRef>> channels_;
	int default_material_ = kNone;
};

}  // namespace

Result<ModelDocument> ImportFbx(const std::filesystem::path& path)
{
	const auto bytes = ReadFile(path);
	if (!bytes)
	{
		return Error{bytes.error()};
	}
	const std::string filename = PathToUtf8(path);

	ufbx_load_opts options = {};
	options.filename = {filename.data(), filename.size()};
	options.geometry_transform_handling = UFBX_GEOMETRY_TRANSFORM_HANDLING_MODIFY_GEOMETRY;
	options.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_COMPENSATE;
	options.generate_missing_normals = false;
	ufbx_error error;
	const std::unique_ptr<ufbx_scene, SceneDeleter> scene(
	    ufbx_load_memory(bytes->data(), bytes->size(), &options, &error));
	if (scene == nullptr)
	{
		return Error{"FBX を読めませんでした: " + filename + " (" + ToString(error.description) +
		             ")"};
	}
	ModelDocument document = FbxReader(*scene, path).Read();
	if (document.nodes.empty())
	{
		return Error{"FBX の中にノードがありません: " + filename};
	}
	return document;
}

}  // namespace dxe
