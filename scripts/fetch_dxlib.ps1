# DX ライブラリを公式サイトから external/dxlib に取ってくる。
# リポジトリには DX ライブラリのファイルを入れない。
#
#   include/  DxLib.h など、公開されているヘッダー
#   lib/      VC 用の x64 ライブラリ (/MD・/MDd)
#   src/      内部のヘッダー (中間モデル MV1_MODEL_R を使うため)
#
# ヘッダーは Shift_JIS なので、UTF-8 (BOM 付き) に直して置く。/utf-8 で読むと
# コメントの末尾の「表」などが行の継続とみなされ、次の行が消えるため。

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$version = '3_25a'
$packages = @(
	@{ Name = "DxLib_VC$version.zip"; Sha256 = 'DB9E6138C1665C9D9081DD04019219F332A1185448162FDBBC6F8182B9E4A847' },
	@{ Name = "DxLibMake$version.zip"; Sha256 = '2F09078692D3B64448C6FFE80392D77D0F413CE652115A1D7F0063BAF475322A' }
)

$root = Split-Path -Parent $PSScriptRoot
$download = Join-Path $root 'external/_dl'
$dest = Join-Path $root 'external/dxlib'
$shiftJis = [Text.Encoding]::GetEncoding(932)
$utf8Bom = New-Object Text.UTF8Encoding($true)

function Get-Package($package) {
	$path = Join-Path $download $package.Name
	if (-not (Test-Path $path)) {
		New-Item -ItemType Directory -Force $download | Out-Null
		Write-Host "Downloading $($package.Name) ..."
		Invoke-WebRequest -UseBasicParsing "https://dxlib.xsrv.jp/DxLib/$($package.Name)" -OutFile "$path.part"
		Move-Item -Force "$path.part" $path
	}
	$hash = (Get-FileHash -Algorithm SHA256 $path).Hash
	if ($hash -ne $package.Sha256) {
		throw "$($package.Name): SHA256 mismatch ($hash). Delete it and run this script again."
	}
	return $path
}

function Expand-Matching($zipPath, $pattern, $folder, [bool]$asUtf8) {
	$target = Join-Path $dest $folder
	New-Item -ItemType Directory -Force $target | Out-Null
	$zip = [IO.Compression.ZipFile]::Open($zipPath, 'Read', $shiftJis)
	try {
		foreach ($entry in $zip.Entries) {
			if ($entry.FullName -notmatch $pattern) { continue }
			$file = Join-Path $target $entry.Name
			$stream = $entry.Open()
			try {
				$memory = New-Object IO.MemoryStream
				$stream.CopyTo($memory)
				$bytes = $memory.ToArray()
			} finally { $stream.Dispose() }
			if ($asUtf8) {
				[IO.File]::WriteAllText($file, $shiftJis.GetString($bytes), $utf8Bom)
			} else {
				[IO.File]::WriteAllBytes($file, $bytes)
			}
		}
	} finally { $zip.Dispose() }
}

$vc = Get-Package $packages[0]
$make = Get-Package $packages[1]
if (Test-Path $dest) { Remove-Item -Recurse -Force $dest }
Expand-Matching $vc '/DxLib[^/]*\.h$|/Dx[^/]*\.h$' 'include' $true
Expand-Matching $vc '_vs2015_x64_MDd?\.lib$' 'lib' $false
Expand-Matching $make '^DxLibMake/[^/]*\.h$' 'src' $true
Expand-Matching $make '^DxLibMake/Windows/[^/]*\.h$' 'src/Windows' $true
Set-Content -Encoding ascii (Join-Path $dest 'VERSION') $version
Write-Host "DX Library $version is ready in $dest"
