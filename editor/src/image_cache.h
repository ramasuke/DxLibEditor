#pragma once

#include <map>
#include <string>
#include <vector>

#include "dxe/model_document.h"

struct ID3D11ShaderResourceView;

namespace dxe
{

// 読み込んだ画像を使い回す。モデルを組み直すたびに画像を読み直さないため。
class ImageCache
{
public:
	struct Image
	{
		// DX ライブラリのグラフィックハンドル。開けなかったら -1。
		int handle = -1;
		ID3D11ShaderResourceView* view = nullptr;
		int width = 0;
		int height = 0;
		bool transparent = false;
	};

	ImageCache();
	~ImageCache();
	ImageCache(const ImageCache&) = delete;
	ImageCache& operator=(const ImageCache&) = delete;

	// 画像が無いか開けないときは、それと分かる市松模様を返す。
	const Image& Get(const Texture& texture);
	const Image& missing() const { return missing_; }
	// 使っていない画像を捨てる。画像のファイルが変わっていれば、次の Get で読み直す。
	void BeginUse();
	void EndUse();
	// EndUse で外した画像を、本当に消す。そのフレームの画面がもう描いた画像を、描き終わる前に
	// 消すと落ちるので、フレームの初めに呼ぶ。
	void ReleaseRetired();

private:
	struct Entry
	{
		Image image;
		bool used = true;
	};

	static Image Load(const Texture& texture);
	static void Delete(Image& image);

	std::map<std::string, Entry> entries_;
	std::vector<Image> retired_;
	Image missing_;
};

}  // namespace dxe
