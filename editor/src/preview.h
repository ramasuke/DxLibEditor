#pragma once

#include <string>
#include <vector>

#include "dxe/model_document.h"
#include "dxe/mv1_model.h"
#include "dxe/recipe.h"
#include "dxe/result.h"
#include "image_cache.h"

namespace dxe
{

// 画面に出すモデル。書き出すときと同じ組み立て方をするので、
// 見た目は DX ライブラリで読み込んだときと同じになる。
class Preview
{
public:
	// document は直しをかけたあとのモデル。
	Result<void> Build(const ModelDocument& document, const Recipe& recipe);
	// 色だけをすぐに変える。
	void UpdateMaterials(const std::vector<Material>& materials);
	void Clear();

	int handle() const { return model_.handle(); }
	bool has_model() const { return static_cast<bool>(model_); }
	ImageCache& images() { return images_; }

	// index が kNone なら、初期の姿勢に戻す。time はフレーム単位。
	void SetAnimation(int index, float time);
	// クリップの代わりに、ノードごとの行列とシェイプの重み (メッシュ順) で姿勢を決める。
	// 編集している途中の動きを、モデルを組み直さずに見せるため。
	void SetPose(const std::vector<Mat4>& locals, const std::vector<float>& shape_weights);

	// DX ライブラリの物理を、その場で動かすか。変えたら Build し直す。
	void SetPhysics(bool on) { physics_ = on; }
	bool physics() const { return physics_; }
	// 物理を seconds 秒だけ進める。姿勢を決めたあとに呼ぶ。
	void StepPhysics(float seconds);
	// 剛体を今の姿勢の位置に戻して、揺れを止める。
	void ResetPhysics();
	// 画面のモデルのノードの、今の全体の行列 (物理の結果も入る)。
	std::vector<Mat4> WorldMatrices() const;

private:
	Result<void> Make(const ModelDocument& document, const Recipe& recipe);

	ImageCache images_;
	Mv1Model model_;
	int attached_ = -1;
	int clip_ = kNone;
	bool posed_ = false;
	bool physics_ = false;
};

}  // namespace dxe
