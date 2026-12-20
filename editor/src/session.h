#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "dxe/convert.h"
#include "dxe/model_document.h"
#include "dxe/recipe.h"
#include "dxe/result.h"

namespace dxe
{

// 開いているモデルと、その直し。画面には依存しない。
//
// 初めは元のファイルにつながっていて、直し (Recipe) だけを持つ。形や骨やキーを編集すると
// (Edit を呼ぶと) 元のファイルから離れて、モデルそのものを持つプロジェクト (.dxe) になる。
// 元に戻すで編集の前まで戻ると、またつながった状態になる。
class Session
{
public:
	// 隣に直しのファイルがあれば、それも読む。失敗したら、今のモデルのまま。
	// recipe_file を渡すと、隣ではなくそのファイルを直しにする (無ければ、保存したときに作る)。
	// source_scale は、元のモデルの単位を変える倍率 (読み直しにもかかる。直しの大きさはこの上)。
	// どちらも、Blender のアドオンが、一時フォルダに書いたモデルを .blend の隣の直しで開くときに使う。
	Result<void> Open(const std::filesystem::path& path,
	                  const std::filesystem::path& recipe_file = {},
	                  float source_scale = 1.0f);
	// 何も無いところから始める。
	void New();
	// 元のファイルだけを読み直す。直しと履歴は残す。
	Result<void> Reload();
	void Close();

	bool is_open() const { return original_.has_value(); }
	bool is_mv1() const { return is_open() && !edited_ && IsMv1(original_->source); }
	// 元のファイルから離れて、モデルそのものを編集しているか。
	bool is_edited() const { return edited_; }
	// 一度も保存していないプロジェクトなら空。
	const std::filesystem::path& project_path() const { return project_path_; }
	const ModelDocument& original() const { return *original_; }
	std::filesystem::path recipe_path() const
	{
		return recipe_file_.empty() ? RecipePathFor(original_->source) : recipe_file_;
	}
	std::filesystem::path recipe_directory() const { return recipe_path().parent_path(); }
	std::filesystem::path output_path() const;

	// 書きかえたら Commit を呼ぶまでが、元に戻すの 1 回分になる。
	Recipe& recipe() { return recipe_; }
	const Recipe& recipe() const { return recipe_; }
	void Commit();
	// モデルそのものを書きかえる。1 回の呼び出しが、元に戻すの 1 回分になる。それまでの直しは
	// モデルに焼き込む。change が false を返すか、モデルが壊れたら、何も変えない。
	// merge なら、直前の編集と合わせて 1 回分にする (複製して動かす、など)。
	Result<bool> Edit(std::string name,
	                  const std::function<bool(ModelDocument&)>& change,
	                  bool merge = false);
	// 元に戻す・やり直すで、次にかわる操作の名前。
	std::string undo_name() const;
	std::string redo_name() const;
	bool has_pending_edit() const { return is_open() && recipe_ != history_[position_].recipe; }
	bool CanUndo() const { return position_ > 0 || has_pending_edit(); }
	bool CanRedo() const { return position_ + 1 < history_.size() && !has_pending_edit(); }
	// モデルそのものが変わったら true。
	bool Undo();
	bool Redo();

	AppliedRecipe Apply() const;
	// 頂点とアニメーションを除いて直しをかける。色を動かしている間も重くならない。
	ModelDocument ApplyMaterialsOnly() const;

	// 履歴の今の場所。直しや編集をするたびに変わる。
	int revision() const { return history_[position_].serial; }
	bool has_unsaved_changes() const
	{
		return is_open() && (recipe_ != saved_ || history_[position_].id != saved_id_);
	}
	// 編集したモデルは project_path へ、直しだけなら元のファイルの隣へ保存する。
	Result<void> Save();
	Result<void> SaveProjectAs(const std::filesystem::path& path);
	// 書き出して、直しも保存する。
	Result<ExportReport> Export();

private:
	// 履歴の 1 つ分。変わっていないメッシュとアニメーションは、前の履歴と同じものを指す。
	struct State
	{
		std::string name;
		Recipe recipe;
		bool edited = false;
		// モデルの中身ごとの番号。直しだけの変更では変わらない。
		int id = 0;
		// 履歴ごとの番号。
		int serial = 0;
		std::shared_ptr<const ModelDocument> rest;
		std::vector<std::shared_ptr<const Mesh>> meshes;
		std::vector<std::shared_ptr<const Clip>> clips;
	};
	State Capture(std::string name) const;
	void Push(State state);
	bool MoveTo(std::size_t position);
	void SetDocument(ModelDocument document);
	void ResetHistory();

	std::optional<ModelDocument> original_;
	bool edited_ = false;
	std::filesystem::path project_path_;
	// Open で直しのファイルを決めたとき。空なら、元のモデルの隣。
	std::filesystem::path recipe_file_;
	float source_scale_ = 1.0f;
	// マテリアルとテクスチャだけの写し。
	ModelDocument materials_only_;
	Recipe recipe_;
	Recipe saved_;
	std::vector<State> history_{State{}};
	std::size_t position_ = 0;
	int next_id_ = 1;
	int next_serial_ = 1;
	int saved_id_ = 0;
};

}  // namespace dxe
