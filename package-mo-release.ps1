param(
    [string]$OutputZip = (Join-Path $PSScriptRoot 'build\RA2ModernMT-MentalOmega.zip'),
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'

if (-not $SkipBuild) {
    & (Join-Path $PSScriptRoot 'build-modern.ps1') -Arch x86 -Config Release
    if ($LASTEXITCODE -ne 0) {
        throw "The x86 Release build failed with exit code $LASTEXITCODE."
    }
}

$dll = Join-Path $PSScriptRoot 'build\modern-x86-release\RA2ModernMT.dll'
if (-not (Test-Path -LiteralPath $dll -PathType Leaf)) {
    throw "Missing release DLL at $dll"
}

$OutputZip = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputZip)
if (-not [IO.Path]::HasExtension($OutputZip)) {
    $OutputZip += '.zip'
}
[IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($OutputZip)) | Out-Null

$readme = @'
RA2ModernMT for Mental Omega 3.3.6

安装
将压缩包内的所有文件解压到原版 Mental Omega 3.3.6 根目录（与 Syringe.exe 和 Ares.dll 同级），
然后运行 MentalOmegaClient.exe。

插件会自动解除 CPU 单核限制，无需修改 RA2MO.ini 或 ddraw.ini。
如需提高帧率上限，可调高 ddraw.ini 中的 maxfps。
卸载时请删除 RA2ModernMT.dll、RA2ModernMT.dll.inj 和 RA2ModernMT.ini。

Installation
Extract all files into the root folder of a stock Mental Omega 3.3.6 installation,
next to Syringe.exe and Ares.dll, then launch MentalOmegaClient.exe.

RA2ModernMT automatically enables multi-core CPU affinity.
You do not need to edit RA2MO.ini or ddraw.ini.
For a higher frame rate cap, increase maxfps in ddraw.ini.
To uninstall, delete RA2ModernMT.dll, RA2ModernMT.dll.inj and RA2ModernMT.ini.
'@

$pluginDir = Join-Path $PSScriptRoot 'plugins\syringe'
$stage = Join-Path ([IO.Path]::GetTempPath()) ('RA2ModernMT-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    Copy-Item -LiteralPath $dll -Destination $stage
    Copy-Item -LiteralPath (Join-Path $pluginDir 'RA2ModernMT.dll.inj') -Destination $stage
    Copy-Item -LiteralPath (Join-Path $pluginDir 'RA2ModernMT.ini') -Destination $stage
    [IO.File]::WriteAllText((Join-Path $stage 'README-RA2ModernMT.txt'), $readme, [Text.Encoding]::UTF8)

    $files = (Get-ChildItem -LiteralPath $stage -File).FullName
    Compress-Archive -LiteralPath $files -DestinationPath $OutputZip -Force
} finally {
    Remove-Item -LiteralPath $stage -Recurse -Force
}

$hash = (Get-FileHash -LiteralPath $OutputZip -Algorithm SHA256).Hash
Write-Output "ZIP      $OutputZip"
Write-Output "SHA-256  $hash"
