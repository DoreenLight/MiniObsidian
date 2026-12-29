param(
    [switch]$Test,
    [switch]$Run,
    [switch]$Deploy,
    [switch]$Clean,
    [ValidateSet("MinGW", "MSVC")]
    [string]$Toolchain = "MinGW",
    [switch]$EnableWebEngine,
    [string]$BuildType = "Debug"
)

$ErrorActionPreference = "Stop"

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

$BuildDir = Join-Path $EffectiveRoot ($(if ($Toolchain -eq "MSVC") { "build-msvc" } else { "build" }))

function Import-Vs2022Env {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) {
        throw "Could not locate vswhere.exe to initialize Visual Studio 2022 environment."
    }
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsPath) {
        $vsPath = & $vswhere -latest -property installationPath
    }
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
Write-Host "Toolchain  : $Toolchain (WebEngine=$WebEngineFlag)"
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
$HasQtDll = (Test-Path (Join-Path $AppDir "Qt6Core.dll")) -or (Test-Path (Join-Path $AppDir "Qt6Cored.dll"))
if (($Deploy -or -not $HasQtDll) -and (Test-Path $ExePath)) {
    $WindeployExe = Join-Path $QtBin "windeployqt6.exe"
    if (-not (Test-Path $WindeployExe)) {
        $WindeployExe = Join-Path $QtBin "windeployqt.exe"
    }
    if (Test-Path $WindeployExe) {
        Write-Host "=== Deploying Qt runtime DLLs ($Toolchain) ==="
        & $WindeployExe --no-translations --no-opengl-sw --dir $AppDir $ExePath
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
    }
    $sqlDir = Join-Path $AppDir "sqldrivers"
    $hasSqlite = (Test-Path (Join-Path $sqlDir "qsqlite.dll")) -or (Test-Path (Join-Path $sqlDir "qsqlited.dll"))
    if (-not $hasSqlite) {
        New-Item -ItemType Directory -Path $sqlDir -Force | Out-Null
        foreach ($sDll in @("qsqlite.dll", "qsqlited.dll")) {
            $srcSql = Join-Path $QtPlugins "sqldrivers\$sDll"
            if (Test-Path $srcSql) {
                Copy-Item $srcSql (Join-Path $sqlDir $sDll) -Force
            }
        }
    }
}

if ($Test) {
    Write-Host "=== Running CTest ==="
    & $CtestExe --test-dir $BuildDir --output-on-failure
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

if ($Run) {
    if (-not (Test-Path $ExePath)) {
        throw "Executable not found: $ExePath"
    }
    Write-Host "=== Launching MiniObsidian ==="
    & $ExePath
}
