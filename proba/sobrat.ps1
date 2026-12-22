# Собирает опытный образец одной командой. Итог: proba\build\proba.exe
$ErrorActionPreference = 'Stop'
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest `
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$env:PATH += ";${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer"  # vcvars ищет здесь vswhere
$cm = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake"
$qt = if ($env:LASSUBBIK_QT) { $env:LASSUBBIK_QT } else { 'D:\Qt\6.12.1\msvc2022_64' }
# Берём окружение компилятора Visual Studio (64 бита)
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] }
}
$build = "$PSScriptRoot\build"
& "$cm\CMake\bin\cmake.exe" -S $PSScriptRoot -B $build -G Ninja "-DCMAKE_MAKE_PROGRAM=$cm\Ninja\ninja.exe" `
    -DCMAKE_CXX_COMPILER=cl -DCMAKE_BUILD_TYPE=RelWithDebInfo "-DCMAKE_PREFIX_PATH=$qt"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& "$cm\CMake\bin\cmake.exe" --build $build
if ($LASTEXITCODE) { exit $LASTEXITCODE }
if (-not (Test-Path "$build\Qt6Widgets.dll")) {
    & "$qt\bin\windeployqt.exe" --no-translations --no-compiler-runtime "$build\proba.exe" | Out-Null
    exit $LASTEXITCODE
}
