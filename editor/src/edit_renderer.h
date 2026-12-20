#pragma once

#include <vector>

#include "DxLib.h"
#include "dxe/edit_mesh.h"
#include "image_cache.h"

namespace dxe
{

// 編集しているメッシュを、DX ライブラリの 3D 描画で出す。.mv1 を組み立て直さないので速い。
class EditRenderer
{
public:
	struct Options
	{
		SelectMode mode = SelectMode::kVertex;
		bool xray = false;
		bool show_edges = true;
		bool show_selection = true;
		// 頂点カラーをそのまま見せる。
		bool show_colors = false;
		// ウェイトを青から赤で見せる骨。無ければ kNone。
		int weight_bone = kNone;
		// この画像 (ModelDocument::textures の番号) の代わりに、このグラフィックを張る。
		int texture_override = kNone;
		int override_graph = -1;
	};

	// version が前と違うときだけ、頂点を作り直す。
	void Draw(const EditMesh& mesh,
	          int version,
	          const Mat4& to_world,
	          const ModelDocument& document,
	          ImageCache& images,
	          const Options& options);
	void Reset() { version_ = -1; }

private:
	struct Batch
	{
		int material = kNone;
		std::vector<VERTEX3D> vertices;
	};
	void Rebuild(const EditMesh& mesh, const Mat4& to_world, const Options& options);

	int version_ = -1;
	Options built_;
	std::vector<Batch> batches_;
	std::vector<VERTEX3D> lines_;
	std::vector<VERTEX3D> selected_faces_;
};

}  // namespace dxe
