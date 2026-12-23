param(
    [ValidateSet('Release', 'RelWithDebInfo')]
    [string]$Config = 'Release',
    [string]$AppVersion = '3.0.2',
    [string]$BuildDir = '',
    [string]$OutDir = '',
    [switch]$SkipBuild,
    [switch]$BuildInstaller
)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $repoRoot 'scripts\project-environment.ps1')
$qtRoot = Get-SwooframeQtRoot $repoRoot

$leaf = Split-Path -Leaf $repoRoot
$agentTag = if ($leaf -match 'codex$') { 'codex' } elseif ($leaf -match 'agy$') { 'agy' } else { 'shared' }

if (-not $BuildDir) {
    $BuildDir = Join-Path $repoRoot ("build-" + $Config.ToLowerInvariant())
}
if (-not $OutDir) {
    $OutDir = Join-Path $repoRoot 'dist\Swooframe'
}

if (-not $SkipBuild) {
    & (Join-Path $repoRoot 'scripts\build.ps1') -Config $Config -BuildDir $BuildDir
}

Invoke-SwooframeNativeEnvironment -WorkspaceRoot $repoRoot -AgentTag $agentTag -Action {
    $exeSource = Join-Path $BuildDir 'src\app\Swooframe.exe'
    if (-not (Test-Path $exeSource)) {
        throw "Swooframe.exe not found at $exeSource"
    }

    if ((Get-Item -LiteralPath $exeSource).VersionInfo.ProductVersion -ne $AppVersion) {
        throw "Application and installer versions differ. Expected $AppVersion."
    }

    if (Test-Path $OutDir) {
        Remove-Item -Recurse -Force $OutDir
    }
    New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
    $stagedExe = Join-Path $OutDir 'Swooframe.exe'
    Copy-Item -LiteralPath $exeSource -Destination $stagedExe -Force

    # Strip unneeded symbol table sections on Release binary for compact native footprint
    $llvmStrip = Join-Path $repoRoot 'runtime\llvm-mingw\bin\llvm-strip.exe'
    if (Test-Path $llvmStrip) {
        & $llvmStrip --strip-unneeded $stagedExe
    }

    # Minimal Qt6 runtime deployment via windeployqt (stripping translations, software OpenGL, D3D compiler, and QML bloat)
    $windeployqt = Join-Path $qtRoot 'bin\windeployqt.exe'
    if (!(Test-Path -LiteralPath $windeployqt -PathType Leaf)) {
        throw "Qt deployment tool is missing at $windeployqt"
    }
    & $windeployqt --no-translations --no-opengl-sw --no-system-d3d-compiler --no-compiler-runtime $stagedExe
    if ($LASTEXITCODE -ne 0) {
        throw "windeployqt failed with exit code $LASTEXITCODE"
    }

    # Copy minimal LLVM-MinGW C++20 UCRT runtime DLLs
    $mingwBin = Join-Path $repoRoot 'runtime\llvm-mingw\bin'
    foreach ($dllName in @('libc++.dll', 'libunwind.dll', 'libwinpthread-1.dll')) {
        $dllPath = Join-Path $mingwBin $dllName
        if (Test-Path $dllPath) {
            Copy-Item -LiteralPath $dllPath -Destination (Join-Path $OutDir $dllName) -Force
        }
    }

    # Copy ONNX Runtime shared library if present
    $ortDll = Join-Path $repoRoot 'runtime\onnxruntime\lib\onnxruntime.dll'
    if (Test-Path $ortDll) {
        Copy-Item -LiteralPath $ortDll -Destination (Join-Path $OutDir 'onnxruntime.dll') -Force
    }

    # Ensure SQLite driver is present for PinArchiveStore while pruning unused SQL plugins
    $sqlDstDir = Join-Path $OutDir 'sqldrivers'
    $sqliteSrc = Join-Path $qtRoot 'plugins\sqldrivers\qsqlite.dll'
    if (Test-Path $sqliteSrc) {
        New-Item -ItemType Directory -Force -Path $sqlDstDir | Out-Null
        Copy-Item -LiteralPath $sqliteSrc -Destination (Join-Path $sqlDstDir 'qsqlite.dll') -Force
    }
    if (Test-Path $sqlDstDir) {
        Get-ChildItem -Path $sqlDstDir -File | Where-Object { $_.Name -ne 'qsqlite.dll' } | Remove-Item -Force
    }

    # Bundle offline PP-OCRv6 ONNX models when available in runtime\models
    $modelsSrc = Join-Path $repoRoot 'runtime\models'
    if (Test-Path $modelsSrc) {
        $onnxFiles = Get-ChildItem -Path $modelsSrc -Filter '*.onnx' -File
        if ($onnxFiles.Count -gt 0) {
            $modelsDst = Join-Path $OutDir 'models'
            New-Item -ItemType Directory -Force -Path $modelsDst | Out-Null
            foreach ($m in $onnxFiles) {
                Copy-Item -LiteralPath $m.FullName -Destination (Join-Path $modelsDst $m.Name) -Force
            }
        }
    }

    # Prune unneeded Qt plugin directories if created by windeployqt
    foreach ($unusedDir in @('qmltooling', 'networkinformation', 'generic')) {
        $candidate = Join-Path $OutDir $unusedDir
        if (Test-Path $candidate) {
            Remove-Item -Recurse -Force $candidate
        }
    }

    $licenseDir = Join-Path $OutDir 'licenses'
    New-Item -ItemType Directory -Force -Path $licenseDir | Out-Null
    Copy-Item -LiteralPath (Join-Path $repoRoot 'LICENSE') -Destination (Join-Path $licenseDir 'LICENSE')
    Copy-Item -LiteralPath (Join-Path $repoRoot 'THIRD_PARTY_NOTICES.md') -Destination $licenseDir
    $opencvLicense = Join-Path $repoRoot 'runtime\opencv\LICENSE'
    if (Test-Path -LiteralPath $opencvLicense -PathType Leaf) {
        $licenseDir = Join-Path $OutDir 'licenses'
        New-Item -ItemType Directory -Force -Path $licenseDir | Out-Null
        Copy-Item -LiteralPath $opencvLicense -Destination (Join-Path $licenseDir 'OpenCV-5.1.0.txt')
        $opencvLicenses = Join-Path $repoRoot 'runtime\opencv\etc\licenses'
        foreach ($name in @('zlib-LICENSE', 'libtiff-LICENSE.md', 'libwebp-COPYING')) {
            $source = Join-Path $opencvLicenses $name
            if (Test-Path -LiteralPath $source -PathType Leaf) {
                $destination = if ($name -eq 'zlib-LICENSE') { 'OpenCV-zlib.txt' } else { ($name -replace '\.md$', '') + '.txt' }
                Copy-Item -LiteralPath $source -Destination (Join-Path $licenseDir $destination)
            }
        }
    }
    $avifLicenses = Join-Path $repoRoot 'runtime\avif\licenses'
    if (Test-Path -LiteralPath $avifLicenses -PathType Container) {
        $licenseDir = Join-Path $OutDir 'licenses'
        New-Item -ItemType Directory -Force -Path $licenseDir | Out-Null
        Get-ChildItem -LiteralPath $avifLicenses -File -Filter '*.txt' |
            Copy-Item -Destination $licenseDir
    }

    # Generate SHA-256 manifest for staged files
    $manifestLines = Get-ChildItem -Path $OutDir -Recurse -File | Sort-Object FullName | ForEach-Object {
        $hash = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        $rel = $_.FullName.Substring($OutDir.Length).TrimStart('\', '/').Replace('\', '/')
        "$hash  $rel"
    }
    $manifestPath = Join-Path (Split-Path -Parent $OutDir) 'SHA256SUMS.txt'
    [System.IO.File]::WriteAllLines($manifestPath, $manifestLines)

    if ($BuildInstaller) {
        $makensisCandidates = @(
            (Join-Path $repoRoot 'runtime\nsis\makensis.exe'),
            'makensis.exe'
        )
        $makensis = $null
        foreach ($cand in $makensisCandidates) {
            if (Get-Command $cand -ErrorAction SilentlyContinue) {
                $makensis = (Get-Command $cand).Source
                break
            }
        }
        if (-not $makensis) {
            throw "makensis.exe not found; staged directory is ready at $OutDir"
        }
        $nsiScript = Join-Path $PSScriptRoot 'installer.nsi'
        $installerOut = Join-Path (Split-Path -Parent $OutDir) ("Swooframe-Setup-" + $AppVersion + "-x64.exe")
        # The Unicode NSIS host is x86, independently of the x64 application payload.
        $themeDir = Join-Path $env:TEMP 'nsis-theme'
        New-Item -ItemType Directory -Force -Path $themeDir | Out-Null
        & i686-w64-mingw32-clang++.exe -std=c++20 -Os -shared -static -s -fno-exceptions -fno-rtti `
            -DUNICODE -D_UNICODE -DNOMINMAX (Join-Path $PSScriptRoot 'setup_theme.cpp') `
            -o (Join-Path $themeDir 'SetupTheme.dll') -lcomctl32 -ldwmapi -lgdi32 -luxtheme -lmsimg32
        if ($LASTEXITCODE -ne 0) { throw "Failed to build NSIS theme" }
        & $makensis /INPUTCHARSET UTF8 "/DSETUP_THEME_DIR=$themeDir" "/DAPP_VERSION=$AppVersion" "/DDIST_SOURCE_DIR=$OutDir" "/DOUTPUT_INSTALLER=$installerOut" $nsiScript
        if ($LASTEXITCODE -ne 0) {
            throw "NSIS compilation failed with exit code $LASTEXITCODE"
        }
    }

    Write-Output "Staged minimal native release at: $OutDir"
}
