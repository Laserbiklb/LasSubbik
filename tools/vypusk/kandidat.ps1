# Кандидат в выпуск, в облаке по метке v2.X.Y. Сам ничего не выкладывает.
#   kandidat.ps1 -Prev -Out папка           — прошлый выпуск: из него делается маленькое обновление
#   kandidat.ps1 -Tools папка_с_vpk -Out папка   — упаковать и подписать; то, что пойдёт в выпуск, — в папке gotovo
param([switch]$Prev, [string]$Tools, [Parameter(Mandatory)][string]$Out)
$ErrorActionPreference = 'Stop'
trap { "::error::$_"; exit 1 }
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$version = if ([IO.File]::ReadAllText("$root\CMakeLists.txt") -match 'set\(LAS_VERSION (\d+\.\d+\.\d+) ') { $Matches[1] } else { throw 'Нет версии в CMakeLists.txt' }
if ($Prev) {
    if ($env:GITHUB_REF_NAME -ne "v$version") { throw "Метка $env:GITHUB_REF_NAME, а версия в коде $version" }
    if (-not [IO.File]::ReadAllText("$root\res\whatsnew.md").StartsWith("# $version")) { throw "В «Что нового» первой должна быть версия $version" }
    # Пробные версии — тоже: от них обновятся те, кто пробовал. Модели нейросетей (neuro-1) — не версия
    $last = & gh release list -R $env:GITHUB_REPOSITORY --exclude-drafts --limit 100 --json tagName --jq '.[].tagName' | Where-Object { $_ -match '^v2\.\d+\.\d+$' } | Sort-Object { [version]$_.Substring(1) } | Select-Object -Last 1
    if ($LASTEXITCODE) { throw 'Список выпусков не прочитался' }
    if (-not $last) { 'Прошлых выпусков нет: этот — первый'; exit 0 }
    if ([version]$last.Substring(1) -ge [version]$version) { throw "Уже выложена версия $last" }
    & gh release download $last -R $env:GITHUB_REPOSITORY --dir $Out --pattern update.json --pattern '*-full.nupkg'
    if ($LASTEXITCODE) { throw "Не скачался выпуск $last" }
    "Прошлый выпуск: $last"
    exit 0
}
if (-not $env:LAS_UPDATE_SECRET) { throw 'В секретах GitHub нет ключа подписи LAS_UPDATE_SECRET' }
& "$root\upakovat.ps1" -Tools $Tools -Build "$root\build" -Out $Out
$ready = "$Out\gotovo"
New-Item -ItemType Directory $ready | Out-Null
foreach ($n in 'LasSubbik2-Setup.exe', 'update.json', "LasSubbik2-$version-full.nupkg", "LasSubbik2-$version-delta.nupkg") { if (Test-Path "$Out\$n") { Copy-Item "$Out\$n" $ready } }
