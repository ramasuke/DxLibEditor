#pragma once

#include <string>
#include <vector>

#include "dxe/model_document.h"

namespace dxe
{

enum class IssueKind
{
	kMissingTexture,
	// テクスチャのアルファ用の画像が見つからない。
	kMissingAlphaImage,
	kUnsupportedImage,
	kAbsoluteTexturePath,
	kUnusualSize,
	kZUp,
	kWeightSum,
	kTooManyBones,
	kGreyEmissive,
	kBlackAmbient,
	kNoNormals,
	kNoUv,
	kStillClips,
	// 物理の剛体が、拡大の付いた骨に付いている。
	kScaledPhysicsBones,
};

enum class Severity
{
	// 書き出すときに自動で直るもの、または知っておくとよいもの。
	kInfo,
	// このまま書き出すと、見た目や動きがおかしくなるもの。
	kWarning,
};

struct Issue
{
	IssueKind kind;
	Severity severity;
	// kind によって、テクスチャ・マテリアル・メッシュの番号。無ければ kNone。
	int index = kNone;
	std::string message;
};

// モデルを書き出す前に気づきたいことを調べる。
std::vector<Issue> Diagnose(const ModelDocument& document);

// 最初から最後まで同じ姿勢のままのアニメーション。長さの無いもの (1 フレームの姿勢) と、
// 中身を読めない .mv1 のものは数えない。
bool IsStillClip(const Clip& clip);

// 合計が 1 でないウェイトを持つ頂点の数。
int CountUnnormalizedVertices(const Mesh& mesh);

}  // namespace dxe
