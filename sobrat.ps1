# Собирает LasSubbik 2 одной командой. Итог: build\LasSubbik2.exe
#   sobrat.ps1            — собрать
#   sobrat.ps1 -Test      — собрать и прогнать быстрые тесты (окно на экране не появляется)
#   sobrat.ps1 -Run       — собрать и запустить
#   sobrat.ps1 -Proba 2.0.1 — пробная копия этой версии в build-proba: своё имя, папки и адрес обновлений
param([switch]$Test, [switch]$Run, [string]$Proba)
$ErrorActionPreference = 'Stop'
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest `
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Не найдена Visual Studio с C++' }
$env:PATH += ";${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer"  # vcvars ищет здесь vswhere
$cm = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake"
$qt = if ($env:LASSUBBIK_QT) { $env:LASSUBBIK_QT } else { 'D:\Qt\6.12.1\msvc2022_64' }
# Тесты переключают консоль на UTF-8, и тогда ninja не узнаёт строки компилятора о заголовках: правка заголовка не пересобрала бы файлы
chcp ([Globalization.CultureInfo]::CurrentCulture.TextInfo.OEMCodePage) | Out-Null
# Берём окружение компилятора Visual Studio (64 бита)
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] }
}
$build = "$PSScriptRoot\build"
$own = @(); $targets = @()
# В облаке: собранное раньше берётся готовым. Отладочные сведения тогда — внутри каждого файла, иначе их не разделить
$quick = @(if ($env:LASSUBBIK_CCACHE) { "-DCMAKE_C_COMPILER_LAUNCHER=$env:LASSUBBIK_CCACHE", "-DCMAKE_CXX_COMPILER_LAUNCHER=$env:LASSUBBIK_CCACHE", '-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded' })
if ($Proba) {
    $build = "$PSScriptRoot\build-proba"
    $own = '-DLAS_ID=LasSubbik2Proba', '-DLAS_NAME=LasSubbik 2 Proba', "-DLAS_VERSION=$Proba", '-DLAS_UPDATE_BASE=http://127.0.0.1:8791/'
    $targets = '--target', 'LasSubbik2', 'LasSubbik2Start', 'LasSubbik2Guard', 'LasSubbik2Setup', 'LasSubbik2Sign'
}
if ($Proba -or -not (Test-Path "$build\build.ninja")) {
    & "$cm\CMake\bin\cmake.exe" -S $PSScriptRoot -B $build -G Ninja "-DCMAKE_MAKE_PROGRAM=$cm\Ninja\ninja.exe" `
        -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl -DCMAKE_BUILD_TYPE=RelWithDebInfo "-DCMAKE_PREFIX_PATH=$qt" @own @quick
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
& "$cm\CMake\bin\cmake.exe" --build $build @targets
if ($LASTEXITCODE) { exit $LASTEXITCODE }
if ((Test-Path "$build\LasSubbik2.exe") -and -not (Test-Path "$build\Qt6Svg.dll")) {
    & "$qt\bin\windeployqt.exe" --no-translations --no-compiler-runtime "$build\LasSubbik2.exe" | Out-Null
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
if ($Test) {
    & "$cm\CMake\bin\ctest.exe" --test-dir $build --output-on-failure
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
if ($Run) { Start-Process "$build\LasSubbik2.exe" }
