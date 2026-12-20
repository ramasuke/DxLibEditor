#pragma once

namespace dxe
{

enum class SaveContent
{
	kAll,
	kMeshOnly,
	kAnimationOnly,
};

// true にすると、ファイルは小さくなるが精度が落ちる。
struct SaveOptions
{
	SaveContent content = SaveContent::kAll;
	bool normal_8bit = false;
	bool position_16bit = false;
	bool weight_8bit = false;
	bool animation_16bit = false;

	bool operator==(const SaveOptions&) const = default;
};

}  // namespace dxe
