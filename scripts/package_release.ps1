<#
.SYNOPSIS
    构建 QtPet Release 版本、运行全套 CTest 并使用 windeployqt 生成 Windows x64 便携压缩包。

.EXAMPLE
    .\scripts\package_release.ps1 -Version v1.0
    .\scripts\package_release.ps1 -QtPrefix "E:\Qt\6.12.0\msvc2022_64" -Version v1.0
#>
[CmdletBinding()]
param(
    [string]$QtPrefix = "",
    [string]$Version = "v1.0",
    [string]$BuildDir = "",
    [string]$DistDir = "",
    [switch]$SkipTests,
    [switch]$SkipZip
)

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
if ([string]::IsNullOrWhiteSpace($BuildDir)) {
    $BuildDir = Join-Path $RepoRoot "build\release"
}
if ([string]::IsNullOrWhiteSpace($DistDir)) {
    $DistDir = Join-Path $RepoRoot "dist"
}

# 1. 定位 Qt6 安装前缀（支持 -QtPrefix、环境变量或常见本机路径，兼容传前缀目录或 lib/cmake/Qt6）
function Resolve-QtPrefixPath {
    param([string]$Candidate)
    if ([string]::IsNullOrWhiteSpace($Candidate)) { return "" }
    if (Test-Path (Join-Path $Candidate "bin\windeployqt.exe")) {
        return (Resolve-Path $Candidate).Path
    }
    if (Test-Path (Join-Path $Candidate "..\..\..\bin\windeployqt.exe")) {
        return (Resolve-Path (Join-Path $Candidate "..\..\..")).Path
    }
    return ""
}

$ResolvedQt = Resolve-QtPrefixPath $QtPrefix
if ([string]::IsNullOrWhiteSpace($ResolvedQt)) {
    foreach ($candidate in @($env:QT_ROOT_DIR, $env:Qt6_DIR, "E:\Qt\6.12.0\msvc2022_64")) {
        $ResolvedQt = Resolve-QtPrefixPath $candidate
        if (-not [string]::IsNullOrWhiteSpace($ResolvedQt)) {
            break
        }
    }
}
$QtPrefix = $ResolvedQt

if ([string]::IsNullOrWhiteSpace($QtPrefix)) {
    throw "未找到有效的 Qt6 MSVC 目录（缺少 bin\windeployqt.exe）。请通过 -QtPrefix 参数显式指定。"
}

$QtBin = Join-Path $QtPrefix "bin"
$Windeployqt = Join-Path $QtBin "windeployqt.exe"

# 2. 补充本机 Qt Tools 的 Ninja 与 CMake（若 PATH 中尚未包含）
$ExtraTools = @()
foreach ($toolDir in @("E:\Qt\Tools\Ninja", "E:\Qt\Tools\CMake_64\bin")) {
    if (Test-Path $toolDir) {
        $ExtraTools += $toolDir
    }
}
if ($ExtraTools.Count -gt 0) {
    $env:PATH = ($ExtraTools -join ";") + ";" + $env:PATH
}

# 3. 检测 MSVC x64 编译环境（若未在 Developer Prompt 中，通过 vswhere 自动定位 vcvars64.bat）
$VcVars = ""
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $VsWhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $VsWhere) {
        $VsInstall = & $VsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if (-not [string]::IsNullOrWhiteSpace($VsInstall)) {
            $CandidateVcVars = Join-Path $VsInstall "VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path $CandidateVcVars) {
                $VcVars = $CandidateVcVars
            }
        }
    }
    if ([string]::IsNullOrWhiteSpace($VcVars)) {
        throw "未找到 cl.exe 或 Visual Studio 2022 vcvars64.bat，请在 MSVC x64 环境下运行。"
    }
}

function Invoke-BuildCmd {
    param([string]$CmdLine)
    if (-not [string]::IsNullOrWhiteSpace($VcVars)) {
        $full = "call `"$VcVars`" >nul && $CmdLine"
    }
    else {
        $full = $CmdLine
    }
    & cmd.exe /c $full
    if ($LASTEXITCODE -ne 0) {
        throw "命令执行失败（退出码 $LASTEXITCODE）：$CmdLine"
    }
}

Write-Host "[1/5] 配置并编译 Release 目标..." -ForegroundColor Cyan
Write-Host "      QtPrefix : $QtPrefix"
Write-Host "      BuildDir : $BuildDir"

if (Test-Path $BuildDir) {
    Remove-Item -Recurse -Force $BuildDir
}

Invoke-BuildCmd "cmake -S `"$RepoRoot`" -B `"$BuildDir`" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl -DCMAKE_PREFIX_PATH=`"$QtPrefix`" && cmake --build `"$BuildDir`""

if (-not $SkipTests) {
    Write-Host "[2/5] 在 Release 模式下运行全部 CTest..." -ForegroundColor Cyan
    Invoke-BuildCmd "ctest --test-dir `"$BuildDir`" --output-on-failure -V"
}
else {
    Write-Host "[2/5] 已按参数跳过 CTest。" -ForegroundColor Yellow
}

# 4. 组装便携目录并运行 windeployqt --release
$PackageName = "QtPet-$Version-win64"
$StageDir = Join-Path $DistDir $PackageName
$ZipPath = Join-Path $DistDir "$PackageName.zip"

Write-Host "[3/5] 组装便携发布目录并调用 windeployqt --release..." -ForegroundColor Cyan
if (Test-Path $StageDir) {
    Remove-Item -Recurse -Force $StageDir
}
New-Item -ItemType Directory -Path $StageDir -Force | Out-Null

$BuiltExe = Join-Path $BuildDir "QtPet.exe"
if (-not (Test-Path $BuiltExe)) {
    throw "未找到构建产物：$BuiltExe"
}
Copy-Item $BuiltExe (Join-Path $StageDir "QtPet.exe") -Force

$env:PATH = "$QtBin;" + $env:PATH
$DeployHelp = (& $Windeployqt --help 2>&1) -join "`n"
$DeployArgs = @(
    "--release",
    "--no-translations",
    "--no-system-d3d-compiler",
    "--no-opengl-sw",
    "--no-compiler-runtime"
)
if ($DeployHelp -match "--no-system-dxc-compiler") {
    $DeployArgs += "--no-system-dxc-compiler"
}
$DeployArgs += (Join-Path $StageDir "QtPet.exe")

& $Windeployqt @DeployArgs
if ($LASTEXITCODE -ne 0) {
    throw "windeployqt 执行失败（退出码 $LASTEXITCODE）。"
}

# 拷贝随包外部角色目录 pets/
$PetsSrc = Join-Path $RepoRoot "pets"
if (Test-Path $PetsSrc) {
    Copy-Item -Path $PetsSrc -Destination (Join-Path $StageDir "pets") -Recurse -Force
}

# 5. 校验便携包关键运行时文件齐全
Write-Host "[4/5] 校验关键 DLL、插件与随包角色资源..." -ForegroundColor Cyan
$RequiredRelPaths = @(
    "QtPet.exe",
    "Qt6Core.dll",
    "Qt6Gui.dll",
    "Qt6Widgets.dll",
    "Qt6Sql.dll",
    "platforms\qwindows.dll",
    "imageformats\qgif.dll",
    "sqldrivers\qsqlite.dll",
    "pets\bocchi\manifest.json"
)
foreach ($rel in $RequiredRelPaths) {
    $fullPath = Join-Path $StageDir $rel
    if (-not (Test-Path $fullPath)) {
        throw "便携包缺少关键运行时文件：$rel"
    }
}

$DirSizeMB = [math]::Round(((Get-ChildItem $StageDir -Recurse -File | Measure-Object -Property Length -Sum).Sum / 1MB), 2)
Write-Host "      校验通过！解压目录体积：$DirSizeMB MB -> $StageDir" -ForegroundColor Green

if (-not $SkipZip) {
    Write-Host "[5/5] 生成便携压缩包..." -ForegroundColor Cyan
    if (Test-Path $ZipPath) {
        Remove-Item -Force $ZipPath
    }
    Compress-Archive -Path $StageDir -DestinationPath $ZipPath -CompressionLevel Optimal -Force
    $ZipSizeMB = [math]::Round(((Get-Item $ZipPath).Length / 1MB), 2)
    Write-Host "      打包完成：$ZipPath ($ZipSizeMB MB)" -ForegroundColor Green
}
else {
    Write-Host "[5/5] 已按参数跳过压缩包生成。" -ForegroundColor Yellow
}
