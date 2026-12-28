# Берёт для сборки в облаке Qt, FFmpeg, Windows ML, llama.cpp и сборщик установщика: с их сайтов, по закреплённым контрольным суммам.
#   vzyat.ps1 -To папка [-Vpk]
param([Parameter(Mandatory)][string]$To, [switch]$Vpk)
$ErrorActionPreference = 'Stop'
trap { "::error::$_"; exit 1 }
$ProgressPreference = 'SilentlyContinue'
New-Item -ItemType Directory -Force $To | Out-Null
function Get-Checked($url, $file, $sum) {
    foreach ($try in 1..4) {
        & curl.exe -sSfL --max-time 300 -o $file $url
        if (-not $LASTEXITCODE -and (Get-FileHash $file -Algorithm SHA256).Hash -eq $sum) { return }
        Start-Sleep -Seconds (5 * $try)
    }
    throw "Не скачалось или не сошлась сумма: $url"
}
if (-not (Test-Path "$To\6.12.1\msvc2022_64\bin\Qt6Core.dll")) {
    $base = 'https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_6121/qt6_6121_msvc2022_64/qt.qt6.6121.win64_msvc2022_64/6.12.1-0-202611180427'
    $dir = "$To\6.12.1\msvc2022_64"
    $sums = [ordered]@{
        qtbase  = '7e96dac9569f350c4e328be9f4a53ed18175ebfeec3e997cdd16832582ceb71e'
        qtsvg   = 'a45551f4e5876ad1b2cd8d969967f78f5040f3c31cf9991892a3da130b8ee739'
        qttools = '38870d9905d612d6801d2b2e0d2a1e48dc84a641f0674ee7106df3a80f820215'
    }
    foreach ($n in $sums.Keys) {
        Get-Checked "$base$n-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z" "$To\$n.7z" $sums[$n]
        & 7z x -y "-o$dir" "$To\$n.7z" | Out-Null
        if ($LASTEXITCODE) { throw "Не распаковалось: $n" }
        Remove-Item "$To\$n.7z"
    }
    if (-not (Test-Path "$To\6.12.1\msvc2022_64\bin\Qt6Core.dll")) { Get-ChildItem $To -Depth 2 | Select-Object -Expand FullName; throw 'Qt распаковался не туда' }
}
if (-not (Test-Path "$To\ffmpeg\bin\avcodec-63.dll")) {
    # Сборка LGPL. Берём ежемесячную: такие хранят два года, ежедневные — две недели
    $name = 'ffmpeg-n9.1-7-gb19b76de55-win64-lgpl-shared-9.1'
    Get-Checked "https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases/download/autobuild-2026-11-30-12-45/$name.zip" "$To\ffmpeg.zip" '6a8af335105d39a89a4314b03d913e5e2d37a54301ba3c88e9d4a02b04fdced7'
    & 7z x -y "-o$To" "$To\ffmpeg.zip" | Out-Null
    if ($LASTEXITCODE) { throw 'Не распаковался FFmpeg' }
    Remove-Item "$To\ffmpeg.zip"
    if (Test-Path "$To\ffmpeg") { Remove-Item -Recurse -Force "$To\ffmpeg" }
    Rename-Item "$To\$name" ffmpeg
}
if (-not (Test-Path "$To\winml\bin\DirectML.dll")) {
    # Из пакета Microsoft нужны две библиотеки и заголовки
    Get-Checked 'https://api.nuget.org/v3-flatcontainer/microsoft.windows.ai.machinelearning/2.6.93/microsoft.windows.ai.machinelearning.2.6.93.nupkg' "$To\winml.zip" '219bd7862a617f63f95e598c1c7e3b7c21c1e0fa28bf54ff9e6484d72ff6eba6'
    & 7z e -y "-o$To\winml\include" "$To\winml.zip" 'include\winml\*.h' | Out-Null
    & 7z e -y "-o$To\winml\lib" "$To\winml.zip" 'lib\native\x64\onnxruntime.lib' | Out-Null
    & 7z e -y "-o$To\winml\bin" "$To\winml.zip" 'runtimes\win-x64\native\onnxruntime.dll' 'runtimes\win-x64\native\DirectML.dll' | Out-Null
    if (-not (Test-Path "$To\winml\bin\DirectML.dll")) { throw 'Не распаковался Windows ML' }
    Remove-Item "$To\winml.zip"
}
if (-not (Test-Path "$To\ccache\ccache.exe")) {
    # Помнит уже собранные части: одинаковый код второй раз не собирается
    Get-Checked 'https://github.com/ccache/ccache/releases/download/v4.14.4/ccache-4.14.4-windows-x86_64.zip' "$To\ccache.zip" 'e3084bd3660319dd27d561edb95e33a926b11ca1617985ea50ed8a2ec24fe80e'
    & 7z e -y "-o$To\ccache" "$To\ccache.zip" ccache.exe -r | Out-Null
    if (-not (Test-Path "$To\ccache\ccache.exe")) { throw 'Не распаковался ccache' }
    Remove-Item "$To\ccache.zip"
}
if (-not (Test-Path "$To\llama\bin\llama.dll")) {
    Get-Checked 'https://github.com/ggml-org/llama.cpp/releases/download/b13718/llama-b13718-bin-win-vulkan-x64.zip' "$To\llama.zip" '5d23e70dfc05201518b05ec7d5b3f475c8a068febf9faf86e79d6d717597f5af'
    & 7z e -y "-o$To\llama\bin" "$To\llama.zip" llama.dll mtmd.dll ggml.dll ggml-base.dll ggml-vulkan.dll libomp.dll 'ggml-cpu-*.dll' -r | Out-Null
    if (-not (Test-Path "$To\llama\bin\llama.dll")) { throw 'Не распаковался llama.cpp' }
    Remove-Item "$To\llama.zip"
}
if ($Vpk -and -not (Test-Path "$To\vpk\vpk.nuspec")) {
    Get-Checked 'https://github.com/velopack/velopack/releases/download/1.2.161/vpk.1.2.161.nupkg' "$To\vpk.zip" '2b56ce117f803fc70c103cb423bd040e395e40370f6ff6e10818e9ff9c26a323'
    & 7z x -y "-o$To\vpk" "$To\vpk.zip" | Out-Null
    if ($LASTEXITCODE) { throw 'Не распаковался сборщик установщика' }
    Remove-Item "$To\vpk.zip"
}
