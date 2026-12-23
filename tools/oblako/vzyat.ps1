# Берёт для сборки в облаке Qt и сборщик установщика: с их сайтов, по закреплённым контрольным суммам.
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
if ($Vpk -and -not (Test-Path "$To\vpk\vpk.nuspec")) {
    Get-Checked 'https://github.com/velopack/velopack/releases/download/1.2.161/vpk.1.2.161.nupkg' "$To\vpk.zip" '2b56ce117f803fc70c103cb423bd040e395e40370f6ff6e10818e9ff9c26a323'
    & 7z x -y "-o$To\vpk" "$To\vpk.zip" | Out-Null
    if ($LASTEXITCODE) { throw 'Не распаковался сборщик установщика' }
    Remove-Item "$To\vpk.zip"
}
