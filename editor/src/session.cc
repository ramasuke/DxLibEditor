#include "session.h"

#include <utility>

#include "dxe/project_file.h"
#include "dxe/text.h"

namespace dxe
{

namespace
{

ModelDocument MaterialsOnly(const ModelDocument& document)
{
	ModelDocument out;
	out.name = document.name;
	out.source = document.source;
	out.materials = document.materials;
	out.textures = document.textures;
	return out;
}

}  // namespace

void Session::SetDocument(ModelDocument document)
{
	original_ = std::move(document);
	materials_only_ = MaterialsOnly(*original_);
}

// 今の状態を、履歴に入れる形にする。
Session::State Session::Capture(std::string name) const
{
	const State& last = history_[position_];
	State state;
	state.name = std::move(name);
	state.recipe = recipe_;
	state.edited = edited_;
	state.id = next_id_;
	ModelDocument rest;
	rest.name = original_->name;
	rest.source = original_->source;
	rest.z_up = original_->z_up;
	rest.nodes = original_->nodes;
	rest.materials = original_->materials;
	rest.textures = original_->textures;
	rest.rigid_bodies = original_->rigid_bodies;
	rest.joints = original_->joints;
	state.rest = last.rest != nullptr && *last.rest == rest
	                 ? last.rest
	                 : std::make_shared<const ModelDocument>(std::move(rest));

	// 並びが 1 つずれただけでも見つかるように、前の全部と比べる。
	const auto share = [](const auto& items, const auto& previous, auto& out)
	{
		using Item = std::decay_t<decltype(items[0])>;
		for (std::size_t i = 0; i < items.size(); ++i)
		{
			std::shared_ptr<const Item> found;
			if (i < previous.size() && *previous[i] == items[i])
			{
				found = previous[i];
			}
			for (std::size_t j = 0; found == nullptr && j < previous.size(); ++j)
			{
				if (previous[j]->name == items[i].name && *previous[j] == items[i])
				{
					found = previous[j];
				}
			}
			out.push_back(found != nullptr ? found : std::make_shared<const Item>(items[i]));
		}
	};
	share(original_->meshes, last.meshes, state.meshes);
	share(original_->clips, last.clips, state.clips);
	return state;
}

void Session::Push(State state)
{
	constexpr std::size_t kMaxHistory = 256;
	history_.resize(position_ + 1);
	state.serial = next_serial_++;
	history_.push_back(std::move(state));
	if (history_.size() > kMaxHistory)
	{
		history_.erase(history_.begin());
	}
	position_ = history_.size() - 1;
}

void Session::ResetHistory()
{
	history_ = {State{}};
	position_ = 0;
	next_id_ = 1;
	history_[0] = Capture("開く");
	history_[0].serial = next_serial_++;
	++next_id_;
	saved_ = recipe_;
	saved_id_ = history_[0].id;
}

void Session::New()
{
	*this = Session();
	ModelDocument document;
	document.name = "untitled";
	SetDocument(std::move(document));
	edited_ = true;
	ResetHistory();
}

Result<void> Session::Open(const std::filesystem::path& path,
                           const std::filesystem::path& recipe_file,
                           float source_scale)
{
	std::error_code error;
	const auto full = std::filesystem::absolute(path, error).lexically_normal();
	if (IsProject(full))
	{
		auto project = LoadProject(full);
		if (!project)
		{
			return Error{project.error()};
		}
		SetDocument(std::move(project->document));
		recipe_ = std::move(project->recipe);
		edited_ = true;
		project_path_ = full;
		recipe_file_.clear();
		source_scale_ = 1.0f;
		ResetHistory();
		return {};
	}
	auto document = OpenModel(full);
	if (!document)
	{
		return Error{document.error()};
	}
	if (source_scale != 1.0f && !IsMv1(full))
	{
		ScaleModel(*document, source_scale);
	}
	Recipe recipe;
	const auto recipe_path = recipe_file.empty()
	                             ? RecipePathFor(full)
	                             : std::filesystem::absolute(recipe_file, error).lexically_normal();
	if (std::filesystem::exists(recipe_path, error))
	{
		auto loaded = LoadRecipe(recipe_path);
		if (!loaded)
		{
			return Error{loaded.error()};
		}
		recipe = std::move(*loaded);
	}
	SetDocument(std::move(*document));
	recipe_ = std::move(recipe);
	edited_ = false;
	project_path_.clear();
	recipe_file_ = recipe_file.empty() ? std::filesystem::path() : recipe_path;
	source_scale_ = IsMv1(full) ? 1.0f : source_scale;
	ResetHistory();
	return {};
}

Result<void> Session::Reload()
{
	if (edited_)
	{
		return Error{"編集したモデルは、元のファイルから読み直せません"};
	}
	auto document = OpenModel(original_->source);
	if (!document)
	{
		return Error{document.error()};
	}
	if (source_scale_ != 1.0f)
	{
		ScaleModel(*document, source_scale_);
	}
	SetDocument(std::move(*document));
	// 履歴は直しの分だけを残し、中身はどこも新しいモデルにする。やり直しの先には、
	// 古いモデルを編集したものがあるかもしれないので消す。
	history_.resize(position_ + 1);
	State fresh = Capture({});
	++next_id_;
	const bool was_saved = history_[position_].id == saved_id_;
	for (State& state : history_)
	{
		state.rest = fresh.rest;
		state.meshes = fresh.meshes;
		state.clips = fresh.clips;
		state.id = fresh.id;
		state.edited = false;
	}
	if (was_saved)
	{
		saved_id_ = fresh.id;
	}
	return {};
}

void Session::Close() { *this = Session(); }

std::filesystem::path Session::output_path() const
{
	if (original_->source.empty())
	{
		return {};
	}
	// .mv1 を開いたときは、元を上書きしないように別の名前にする。
	if (is_mv1() && recipe_.output.empty())
	{
		return original_->source.parent_path() /
		       (original_->source.stem().wstring() + L"_edited.mv1");
	}
	// 直しのファイルを決めて開いたときは、元のモデルは一時的なものなので、直しの隣に書く。
	if (!recipe_file_.empty() && recipe_.output.empty())
	{
		return recipe_directory() / (original_->source.stem().wstring() + L".mv1");
	}
	return OutputPathFor(original_->source, recipe_, recipe_directory() / "_");
}

void Session::Commit()
{
	if (!has_pending_edit())
	{
		return;
	}
	// 直しだけの変更なので、モデルの中身は前と同じものを指す。
	State state = history_[position_];
	state.name = "直し";
	state.recipe = recipe_;
	Push(std::move(state));
}

Result<bool> Session::Edit(std::string name,
                           const std::function<bool(ModelDocument&)>& change,
                           bool merge)
{
	// 直しを足したあとなら、直前の編集とはまとめない。
	merge = merge && position_ > 0 && history_[position_].edited && !has_pending_edit();
	Commit();
	ModelDocument document = *original_;
	Recipe recipe = recipe_;
	Recipe kept;
	kept.save = recipe_.save;
	kept.output = recipe_.output;
	kept.texture_folder = recipe_.texture_folder;
	kept.normalize_weights = recipe_.normalize_weights;
	const bool bake = !edited_ || recipe != kept;
	if (bake)
	{
		document = Apply().document;
		document.source = original_->source;
		recipe = kept;
	}
	if (!change(document))
	{
		return false;
	}
	const auto checked = CheckConsistency(document);
	if (!checked)
	{
		return Error{name + ": " + checked.error()};
	}
	if (!edited_ && IsMv1(document.source))
	{
		// 元の .mv1 を上書きしない。
		if (recipe.output.empty())
		{
			recipe.output = PathToUtf8(document.source.stem()) + "_edited.mv1";
		}
		document.source.replace_extension(".dxe");
	}
	SetDocument(std::move(document));
	recipe_ = std::move(recipe);
	edited_ = true;
	State state = Capture(std::move(name));
	++next_id_;
	if (merge)
	{
		// Push が、今の場所より後ろを捨ててから足す。
		--position_;
	}
	Push(std::move(state));
	return true;
}

// 履歴の position の状態にする。モデルの中身が変わったら true。
bool Session::MoveTo(std::size_t position)
{
	const int previous = history_[position_].id;
	position_ = position;
	const State& state = history_[position_];
	recipe_ = state.recipe;
	edited_ = state.edited;
	if (state.id == previous)
	{
		return false;
	}
	ModelDocument document = *state.rest;
	for (const auto& mesh : state.meshes)
	{
		document.meshes.push_back(*mesh);
	}
	for (const auto& clip : state.clips)
	{
		document.clips.push_back(*clip);
	}
	SetDocument(std::move(document));
	return true;
}

bool Session::Undo()
{
	if (has_pending_edit())
	{
		Commit();
	}
	return position_ > 0 && MoveTo(position_ - 1);
}

bool Session::Redo() { return CanRedo() && MoveTo(position_ + 1); }

std::string Session::undo_name() const
{
	return has_pending_edit() ? "直し" : position_ > 0 ? history_[position_].name : std::string();
}

std::string Session::redo_name() const
{
	return CanRedo() ? history_[position_ + 1].name : std::string();
}

AppliedRecipe Session::Apply() const
{
	return ApplyRecipe(*original_, recipe_, recipe_directory());
}

ModelDocument Session::ApplyMaterialsOnly() const
{
	Recipe recipe = recipe_;
	recipe.clips.clear();
	return ApplyRecipe(materials_only_, recipe, recipe_directory()).document;
}

Result<void> Session::SaveProjectAs(const std::filesystem::path& path)
{
	Commit();
	if (path.parent_path() != recipe_directory())
	{
		// 直しの中の相対パスの起点が変わるので、直しを焼き込んで、書き出し先を書き直す。
		const std::string output = recipe_.output.empty()
		                               ? std::string()
		                               : RelativeRecipePath(output_path(), path.parent_path());
		const auto moved = Edit("保存先を変える",
		                        [&path](ModelDocument& document)
		                        {
			                        document.source = path;
			                        return true;
		                        });
		if (!moved)
		{
			return Error{moved.error()};
		}
		recipe_.output = output;
		history_[position_].recipe = recipe_;
		// ここからは、プロジェクトの隣が直しの起点になる。
		recipe_file_.clear();
	}
	const auto saved = SaveProject({*original_, recipe_}, path);
	if (saved)
	{
		project_path_ = path;
		saved_ = recipe_;
		saved_id_ = history_[position_].id;
	}
	return saved;
}

Result<void> Session::Save()
{
	if (edited_)
	{
		if (project_path_.empty())
		{
			return Error{"プロジェクトの保存先が決まっていません"};
		}
		return SaveProjectAs(project_path_);
	}
	const auto saved = SaveRecipe(recipe_, recipe_path());
	if (saved)
	{
		saved_ = recipe_;
		saved_id_ = history_[position_].id;
	}
	return saved;
}

Result<ExportReport> Session::Export()
{
	if (output_path().empty())
	{
		return Error{"書き出し先が決まっていません"};
	}
	auto report = ExportModel(*original_, recipe_, recipe_directory(), output_path());
	if (report && has_unsaved_changes() && (!edited_ || !project_path_.empty()))
	{
		const auto saved = Save();
		if (!saved)
		{
			return Error{saved.error()};
		}
	}
	return report;
}

}  // namespace dxe
