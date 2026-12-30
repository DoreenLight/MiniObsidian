param(
    [switch]$Test,
    [switch]$Run,
    [switch]$Deploy,
    [switch]$Package,
    [switch]$Clean,
    [ValidateSet("MinGW", "MSVC")]
    [string]$Toolchain = "MinGW",
    [switch]$EnableWebEngine,
    [ValidateSet("Debug", "Release")]
    [string]$BuildType = "Release"
)

$ErrorActionPreference = "Stop"

if ($Package) {
    if ($BuildType -ne "Release") {
        throw "Packaging requires -BuildType Release (never ship Debug builds)."
    }
    $Deploy = $true
}

$RepoRoot = Split-Path -Parent $PSScriptRoot

# Qt 6.8 moc.exe fails when cmake_autogen passes non-ASCII (Chinese) paths on Windows.
# Automatically map non-ASCII repo paths through a pure-ASCII NTFS junction without moving files.
$EffectiveRoot = $RepoRoot
if ($RepoRoot -match '[^\x00-\x7F]') {
    $asciiBase = if ($env:TEMP -and ($env:TEMP -notmatch '[^\x00-\x7F]')) { $env:TEMP } else { "C:\Users\Public" }
    $linkPath = Join-Path $asciiBase "MiniObsidian_src"
    if (Test-Path $linkPath) {
        $item = Get-Item $linkPath -Force
        if ($item.Attributes -band [System.IO.FileAttributes]::ReparsePoint) {
            cmd /c rmdir "`"$linkPath`"" | Out-Null
        } else {
            throw "ASCII junction path '$linkPath' exists and is not a reparse point."
        }
    }
    New-Item -ItemType Junction -Path $linkPath -Target $RepoRoot | Out-Null
    $EffectiveRoot = $linkPath
}

$BuildTag = $BuildType.ToLowerInvariant()
$BuildDir = Join-Path $EffectiveRoot ($(if ($Toolchain -eq "MSVC") { "build-msvc-$BuildTag" } else { "build-mingw-$BuildTag" }))
$script:VsInstallPath = $null

function Import-Vs2022Env {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) {
        throw "Could not locate vswhere.exe to initialize Visual Studio 2022 environment."
    }
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsPath) {
        $vsPath = & $vswhere -latest -property installationPath
    }
    $script:VsInstallPath = $vsPath
    $vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
    if (-not (Test-Path $vcvars)) {
        throw "Could not locate vcvars64.bat under '$vsPath'."
    }
    Write-Host "Loading MSVC env from: $vcvars"
    $envDump = cmd /c "`"$vcvars`" >nul && set"
    foreach ($line in $envDump) {
        $eq = $line.IndexOf('=')
        if ($eq -gt 0) {
            $name = $line.Substring(0, $eq)
            $val = $line.Substring($eq + 1)
            [System.Environment]::SetEnvironmentVariable($name, $val, "Process")
        }
    }
}

function Resolve-QtPrefix([string]$SelectedToolchain) {
    if ($env:QT_PREFIX_PATH -and (Test-Path $env:QT_PREFIX_PATH)) {
        return $env:QT_PREFIX_PATH
    }

    $kitFolder = if ($SelectedToolchain -eq "MSVC") { "msvc2022_64" } else { "mingw_64" }

    $qmakeCmd = Get-Command qmake -ErrorAction SilentlyContinue
    if ($qmakeCmd) {
        $prefix = & $qmakeCmd.Source -query QT_INSTALL_PREFIX 2>$null
        if ($prefix -and (Test-Path $prefix) -and ($prefix -match [regex]::Escape($kitFolder))) {
            return $prefix.Trim()
        }
    }

    $candidates = @()
    foreach ($drive in @("D:", "C:", "E:")) {
        $qtBase = Join-Path $drive "Qt"
        if (Test-Path $qtBase) {
            $found = Get-ChildItem -Path $qtBase -Directory -ErrorAction SilentlyContinue |
                Where-Object { $_.Name -match '^6\.8(\.\d+)?$' } |
                Sort-Object Name -Descending
            foreach ($verDir in $found) {
                $kitDir = Join-Path $verDir.FullName $kitFolder
                if (Test-Path (Join-Path $kitDir "bin\qmake.exe")) {
                    $candidates += $kitDir
                }
            }
        }
    }

    if ($candidates.Count -gt 0) {
        return $candidates[0]
    }

    throw "Could not find Qt 6.8 $kitFolder installation. Set QT_PREFIX_PATH or install Qt 6.8 $kitFolder."
}

function Find-ToolInTools([string]$QtRoot, [string]$SubPattern, [string]$ExeRelPath) {
    $toolsDir = Join-Path $QtRoot "Tools"
    if (Test-Path $toolsDir) {
        $dirs = Get-ChildItem -Path $toolsDir -Directory -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -match $SubPattern } |
            Sort-Object Name -Descending
        foreach ($d in $dirs) {
            $candidate = Join-Path $d.FullName $ExeRelPath
            if (Test-Path $candidate) {
                return $candidate
            }
        }
    }
    return $null
}

if ($Toolchain -eq "MSVC") {
    Import-Vs2022Env
}

$QtPrefix = Resolve-QtPrefix $Toolchain
# QtPrefix looks like <QtRoot>\6.8.x\<kit>
$QtVerDir = Split-Path -Parent $QtPrefix
$QtRoot = Split-Path -Parent $QtVerDir

$CmakeExe = Find-ToolInTools -QtRoot $QtRoot -SubPattern '^CMake.*' -ExeRelPath "bin\cmake.exe"
if (-not $CmakeExe) {
    $cmakeCmd = Get-Command cmake -ErrorAction SilentlyContinue
    if ($cmakeCmd) { $CmakeExe = $cmakeCmd.Source }
}
if (-not $CmakeExe) { throw "Could not locate cmake.exe." }

$NinjaExe = Find-ToolInTools -QtRoot $QtRoot -SubPattern '^Ninja$' -ExeRelPath "ninja.exe"
if (-not $NinjaExe) {
    $ninjaCmd = Get-Command ninja -ErrorAction SilentlyContinue
    if ($ninjaCmd) { $NinjaExe = $ninjaCmd.Source }
}
if (-not $NinjaExe) { throw "Could not locate ninja.exe." }

$CtestExe = Join-Path (Split-Path -Parent $CmakeExe) "ctest.exe"
if (-not (Test-Path $CtestExe)) {
    $ctestCmd = Get-Command ctest -ErrorAction SilentlyContinue
    if ($ctestCmd) { $CtestExe = $ctestCmd.Source }
}

$MingwBin = $null
$CxxCompiler = $null
if ($Toolchain -eq "MinGW") {
    # Strictly prioritize Qt-bundled MinGW 13.x (prevents picking up older system MinGW like 8.1.0)
    $GxxExe = Find-ToolInTools -QtRoot $QtRoot -SubPattern '^mingw.*13.*' -ExeRelPath "bin\g++.exe"
    if (-not $GxxExe) {
        $GxxExe = Find-ToolInTools -QtRoot $QtRoot -SubPattern '^mingw.*' -ExeRelPath "bin\g++.exe"
    }
    if (-not $GxxExe) {
        $gxxCmd = Get-Command g++ -ErrorAction SilentlyContinue
        if ($gxxCmd) { $GxxExe = $gxxCmd.Source }
    }
    if (-not $GxxExe -or -not (Test-Path $GxxExe)) {
        throw "Could not locate MinGW g++.exe under '$QtRoot\Tools' or PATH."
    }
    $MingwBin = Split-Path -Parent $GxxExe
    $CxxCompiler = $GxxExe
} else {
    $clCmd = Get-Command cl.exe -ErrorAction SilentlyContinue
    if (-not $clCmd) {
        throw "Could not locate cl.exe after loading MSVC environment."
    }
    $CxxCompiler = $clCmd.Source
}

$QtBin = Join-Path $QtPrefix "bin"
$QtPlugins = Join-Path $QtPrefix "plugins"
$CmakeBin = Split-Path -Parent $CmakeExe
$NinjaBin = Split-Path -Parent $NinjaExe

if ($MingwBin) {
    $env:PATH = "$QtBin;$MingwBin;$CmakeBin;$NinjaBin;$env:PATH"
} else {
    $env:PATH = "$QtBin;$CmakeBin;$NinjaBin;$env:PATH"
}
$env:QT_PLUGIN_PATH = $QtPlugins

$WebEngineFlag = if ($EnableWebEngine) { "ON" } else { "OFF" }

Write-Host "=== MiniObsidian Build Environment ==="
Write-Host "Toolchain  : $Toolchain ($BuildType, WebEngine=$WebEngineFlag)"
Write-Host "WorkRoot   : $EffectiveRoot"
Write-Host "BuildDir   : $BuildDir"
Write-Host "QtPrefix   : $QtPrefix"
if ($MingwBin) { Write-Host "MinGW      : $MingwBin" } else { Write-Host "Compiler   : $CxxCompiler" }
Write-Host "CMake      : $CmakeExe"
Write-Host "Ninja      : $NinjaExe"

$CacheFile = Join-Path $BuildDir "CMakeCache.txt"
if (-not $Clean -and (Test-Path $CacheFile)) {
    $homeLine = Select-String -Path $CacheFile -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=(.*)$' | Select-Object -First 1
    $expectedHome = $EffectiveRoot.Replace('\', '/')
    if ($homeLine -and ($homeLine.Matches[0].Groups[1].Value.Trim() -ne $expectedHome)) {
        Write-Host "Detected stale CMakeCache source path; cleaning build directory..."
        Remove-Item -Recurse -Force $BuildDir
    }
}

if ($Clean -and (Test-Path $BuildDir)) {
    Write-Host "Cleaning build directory..."
    Remove-Item -Recurse -Force $BuildDir
}

$NeedConfigure = $Clean -or (-not (Test-Path (Join-Path $BuildDir "build.ninja")))
if (-not $NeedConfigure -and (Test-Path $CacheFile)) {
    $weLine = Select-String -Path $CacheFile -Pattern '^MINIOBSIDIAN_ENABLE_WEBENGINE:BOOL=(.*)$' | Select-Object -First 1
    if ($weLine -and ($weLine.Matches[0].Groups[1].Value.Trim() -ne $WebEngineFlag)) {
        $NeedConfigure = $true
    }
    $btLine = Select-String -Path $CacheFile -Pattern '^CMAKE_BUILD_TYPE:STRING=(.*)$' | Select-Object -First 1
    if ($btLine -and ($btLine.Matches[0].Groups[1].Value.Trim() -ne $BuildType)) {
        $NeedConfigure = $true
    }
}

if ($NeedConfigure) {
    & $CmakeExe -S $EffectiveRoot -B $BuildDir -G "Ninja" `
        "-DCMAKE_BUILD_TYPE=$BuildType" `
        "-DCMAKE_PREFIX_PATH=$QtPrefix" `
        "-DCMAKE_CXX_COMPILER=$CxxCompiler" `
        "-DCMAKE_MAKE_PROGRAM=$NinjaExe" `
        "-DMINIOBSIDIAN_ENABLE_WEBENGINE=$WebEngineFlag"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

& $CmakeExe --build $BuildDir --parallel
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$AppDir = Join-Path $BuildDir "src\app"
$ExePath = Join-Path $AppDir "MiniObsidian.exe"
$ExpectedCoreDll = if ($BuildType -eq "Debug") { "Qt6Cored.dll" } else { "Qt6Core.dll" }
$HasQtDll = Test-Path (Join-Path $AppDir $ExpectedCoreDll)

if (($Deploy -or -not $HasQtDll) -and (Test-Path $ExePath)) {
    $WindeployExe = Join-Path $QtBin "windeployqt6.exe"
    if (-not (Test-Path $WindeployExe)) {
        $WindeployExe = Join-Path $QtBin "windeployqt.exe"
    }
    if (Test-Path $WindeployExe) {
        Write-Host "=== Deploying Qt runtime DLLs ($Toolchain / $BuildType) ==="
        $deployArgs = @(
            $(if ($BuildType -eq "Debug") { "--debug" } else { "--release" }),
            "--no-translations",
            "--no-opengl-sw"
        )
        if ($Toolchain -eq "MSVC") {
            $deployArgs += "--compiler-runtime"
        }
        $deployArgs += @("--dir", $AppDir, $ExePath)
        & $WindeployExe @deployArgs
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }

    if ($Toolchain -eq "MinGW" -and $MingwBin) {
        foreach ($dll in @("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll")) {
            $srcDll = Join-Path $MingwBin $dll
            $dstDll = Join-Path $AppDir $dll
            if ((Test-Path $srcDll) -and (-not (Test-Path $dstDll))) {
                Copy-Item $srcDll $dstDll -Force
            }
        }
    } elseif ($Toolchain -eq "MSVC" -and $BuildType -eq "Release" -and $script:VsInstallPath) {
        $crtDir = Get-ChildItem (Join-Path $script:VsInstallPath "VC\Redist\MSVC") -Directory -ErrorAction SilentlyContinue |
            Sort-Object Name -Descending |
            ForEach-Object { Join-Path $_.FullName "x64\Microsoft.VC143.CRT" } |
            Where-Object { Test-Path $_ } |
            Select-Object -First 1
        if ($crtDir) {
            foreach ($dll in @("vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll", "concrt140.dll")) {
                $srcDll = Join-Path $crtDir $dll
                if (Test-Path $srcDll) {
                    Copy-Item $srcDll (Join-Path $AppDir $dll) -Force
                }
            }
        }
    }

    $sqlDllName = if ($BuildType -eq "Debug") { "qsqlited.dll" } else { "qsqlite.dll" }
    $sqlDir = Join-Path $AppDir "sqldrivers"
    if (-not (Test-Path (Join-Path $sqlDir $sqlDllName))) {
        New-Item -ItemType Directory -Path $sqlDir -Force | Out-Null
        $srcSql = Join-Path $QtPlugins "sqldrivers\$sqlDllName"
        if (Test-Path $srcSql) {
            Copy-Item $srcSql (Join-Path $sqlDir $sqlDllName) -Force
        }
    }

    $platformDllName = if ($BuildType -eq "Debug") { "qwindowsd.dll" } else { "qwindows.dll" }
    $platformDll = Join-Path $AppDir "platforms\$platformDllName"
    $sqliteDll = Join-Path $sqlDir $sqlDllName
    if (-not (Test-Path $platformDll)) {
        throw "Deployment check failed: missing $platformDll"
    }
    if (-not (Test-Path $sqliteDll)) {
        throw "Deployment check failed: missing $sqliteDll"
    }
    New-Item -ItemType Directory -Path (Join-Path $AppDir "logs") -Force | Out-Null
}

if ($Test) {
    if (Test-Path (Join-Path $BuildDir "CTestTestfile.cmake")) {
        Write-Host "=== Running CTest ==="
        & $CtestExe --test-dir $BuildDir --output-on-failure
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }

    if (-not (Test-Path $ExePath)) {
        throw "Executable not found for self-check: $ExePath"
    }
    Write-Host "=== Running MiniObsidian --self-check ==="
    $proc = Start-Process -FilePath $ExePath -ArgumentList "--self-check" -Wait -PassThru
    $logFile = Join-Path $AppDir "logs\miniobsidian.log"
    if (Test-Path $logFile) {
        Get-Content $logFile -Tail 8 | ForEach-Object { Write-Host $_ }
    }
    if ($proc.ExitCode -ne 0) {
        throw "MiniObsidian --self-check failed with exit code $($proc.ExitCode)"
    }
}

if ($Package) {
    $Version = "3.3.0"
    $rootCmake = Join-Path $RepoRoot "CMakeLists.txt"
    if (Test-Path $rootCmake) {
        $verMatch = Select-String -Path $rootCmake -Pattern 'project\(MiniObsidian\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)' | Select-Object -First 1
        if ($verMatch) {
            $Version = $verMatch.Matches[0].Groups[1].Value
        }
    }

    $DistRoot = Join-Path $RepoRoot "dist"
    New-Item -ItemType Directory -Path $DistRoot -Force | Out-Null
    $EditionTag = if ($EnableWebEngine) { "webengine" } else { "lite" }
    $PkgBaseName = "MiniObsidian-v$Version-win64-$EditionTag"
    $StageDir = Join-Path $DistRoot $PkgBaseName
    $ZipPath = Join-Path $DistRoot "$PkgBaseName.zip"

    if (Test-Path $StageDir) {
        Remove-Item -Recurse -Force $StageDir
    }
    New-Item -ItemType Directory -Path $StageDir -Force | Out-Null

    Write-Host "=== Staging Release Package: $StageDir ==="
    $ExcludeDirs = @("CMakeFiles", "logs", "qmltooling", "qml", ".qt")
    $ExcludeFileRegex = '\.(obj|lib|exp|ilk|pdb|a|rc|res|i)$|^CTestTestfile\.cmake$|^cmake_install\.cmake$'
    Get-ChildItem -Path $AppDir | ForEach-Object {
        if ($_.PSIsContainer) {
            if (($ExcludeDirs -notcontains $_.Name) -and ($_.Name -notlike "*_autogen")) {
                Copy-Item $_.FullName (Join-Path $StageDir $_.Name) -Recurse -Force
            }
        } else {
            if ($_.Name -notmatch $ExcludeFileRegex) {
                Copy-Item $_.FullName (Join-Path $StageDir $_.Name) -Force
            }
        }
    }

    New-Item -ItemType Directory -Path (Join-Path $StageDir "logs") -Force | Out-Null

    $SampleVaultSrc = Join-Path $RepoRoot "tests\sample_vault"
    if (Test-Path $SampleVaultSrc) {
        Copy-Item $SampleVaultSrc (Join-Path $StageDir "sample_vault") -Recurse -Force
    }

    foreach ($docFile in @("README.md", "LICENSE")) {
        $srcDoc = Join-Path $RepoRoot $docFile
        if (Test-Path $srcDoc) {
            Copy-Item $srcDoc (Join-Path $StageDir $docFile) -Force
        }
    }

    if ($Toolchain -eq "MSVC") {
        $qtVcredistDir = Join-Path $QtRoot "vcredist"
        if (Test-Path $qtVcredistDir) {
            $redistExe = Get-ChildItem -Path $qtVcredistDir -Filter "*x64*.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($redistExe) {
                $stageRedist = Join-Path $StageDir "vcredist"
                New-Item -ItemType Directory -Path $stageRedist -Force | Out-Null
                Copy-Item $redistExe.FullName (Join-Path $stageRedist $redistExe.Name) -Force
            }
        }
    }

    $GuideText = [System.Text.RegularExpressions.Regex]::Unescape((@(
        "MiniObsidian v$Version ($Toolchain / Release)",
        "=============================================",
        "",
        "1. \u542f\u52a8\u7a0b\u5e8f",
        "   \u53cc\u51fb MiniObsidian.exe \u542f\u52a8\u684c\u9762\u7aef\uff1b\u9996\u6b21\u4f7f\u7528\u53ef\u9009\u62e9\u4efb\u610f\u672c\u5730 Markdown \u77e5\u8bc6\u5e93\u76ee\u5f55\u4f5c\u4e3a Vault\u3002",
        "",
        "2. SQLite \u9a71\u52a8\u4e0e\u8bfb\u5199\u81ea\u68c0",
        "   \u5728\u5f53\u524d\u76ee\u5f55\u6267\u884c\u4ee5\u4e0b\u547d\u4ee4\uff0c\u53ef\u6821\u9a8c QSQLITE \u9a71\u52a8\u3001\u78c1\u76d8\u5efa\u8868\u3001\u8bb0\u5f55\u8bfb\u5199\u4e0e FTS5 \u4e2d\u6587\u68c0\u7d22\uff1a",
        "     MiniObsidian.exe --self-check",
        "   \u9000\u51fa\u7801\u4e3a 0 \u8868\u793a\u5168\u90e8\u901a\u8fc7\uff0c\u8be6\u7ec6\u8f93\u51fa\u8bb0\u5f55\u5728 logs\\miniobsidian.log\u3002",
        "",
        "3. \u8fd0\u884c\u65e5\u5fd7\u4e0e\u6392\u969c",
        "   - \u8fd0\u884c\u65e5\u5fd7\u4f4d\u7f6e\uff1alogs\\miniobsidian.log\uff08\u8d85\u8fc7 2MB \u81ea\u52a8\u8f6e\u8f6c\uff09\u3002",
        "   - \u8bbe\u7f6e\u83dc\u5355 -> \u5173\u4e8e MiniObsidian \u53ef\u67e5\u770b\u7248\u672c\u53f7\u3001Qt \u8fd0\u884c\u65f6\u3001\u7f16\u8f91\u5668\u5f15\u64ce\u3001SQL \u9a71\u52a8\u53ca\u65e5\u5fd7\u8def\u5f84\u3002",
        "   - \u82e5\u5728\u5e72\u51c0\u673a\u5668\u542f\u52a8\u63d0\u793a\u7f3a\u5c11 VC++ \u8fd0\u884c\u5e93\uff08\u4ec5 MSVC \u7248\u53ef\u80fd\u9700\u8981\uff09\uff0c\u8bf7\u5b89\u88c5 vcredist\\ \u4e0b\u7684\u8fd0\u884c\u5e93\u6216\u6700\u65b0 VC++ x64 Redistributable\u3002"
    ) -join "`r`n"))
    $guideName = [System.Text.RegularExpressions.Regex]::Unescape("\u4f7f\u7528\u8bf4\u660e.txt")
    $utf8Bom = New-Object System.Text.UTF8Encoding($true)
    [System.IO.File]::WriteAllText((Join-Path $StageDir $guideName), $GuideText, $utf8Bom)

    # Ensure zero Qt Debug DLLs leaked into the Release package
    $debugDllNames = @(
        "Qt6Cored.dll", "Qt6Guid.dll", "Qt6Widgetsd.dll", "Qt6Sqld.dll",
        "Qt6Networkd.dll", "Qt6Qmld.dll", "Qt6Quickd.dll", "Qt6Svgd.dll",
        "Qt6WebEngineCored.dll", "Qt6WebEngineWidgetsd.dll", "Qt6WebChanneld.dll",
        "qwindowsd.dll", "qsqlited.dll", "qsvgd.dll", "qjpegd.dll"
    )
    $leakedDebugDlls = Get-ChildItem -Path $StageDir -Recurse -File -Include $debugDllNames -ErrorAction SilentlyContinue
    if ($leakedDebugDlls.Count -gt 0) {
        $names = ($leakedDebugDlls | ForEach-Object { $_.FullName }) -join ", "
        throw "Release package contains Qt Debug DLL(s): $names"
    }

    $leakedSvgOrDbg = Get-ChildItem -Path $StageDir -Recurse -File -ErrorAction SilentlyContinue |
        Where-Object { $_.Extension -eq ".svg" -or $_.Name -like "qmldbg_*.dll" }
    if ($leakedSvgOrDbg.Count -gt 0) {
        $names = ($leakedSvgOrDbg | ForEach-Object { $_.FullName }) -join ", "
        throw "Release package contains unexpected .svg or qmldbg tooling files: $names"
    }

    if (Test-Path $ZipPath) {
        Remove-Item -Force $ZipPath
    }
    Compress-Archive -Path (Join-Path $StageDir "*") -DestinationPath $ZipPath -Force
    $zipInfo = Get-Item $ZipPath
    $hash = (Get-FileHash -Path $ZipPath -Algorithm SHA256).Hash
    $sizeMb = [Math]::Round($zipInfo.Length / 1MB, 2)
    Write-Host "Package Ready: $ZipPath ($sizeMb MB)"
    Write-Host "SHA256       : $hash"
}

if ($Run) {
    if (-not (Test-Path $ExePath)) {
        throw "Executable not found: $ExePath"
    }
    Write-Host "=== Launching MiniObsidian ==="
    & $ExePath
}