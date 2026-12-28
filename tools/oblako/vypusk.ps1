# Собирает в облаке пробный установщик двух версий, 2.0.0 и 2.0.1, с временным ключом подписи.
#   vypusk.ps1 -Tools папка_с_vpk -Out папка
param([Parameter(Mandatory)][string]$Tools, [Parameter(Mandatory)][string]$Out)
$ErrorActionPreference = 'Stop'
trap { "::error::$_"; exit 1 }
# Меняет ключ и «Что нового» в самой копии кода, поэтому только на одноразовой машине
if (-not $env:GITHUB_ACTIONS) { throw 'Только для облака' }
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$utf8 = New-Object Text.UTF8Encoding $false
function Invoke-Build($version) {
    & "$root\tools\oblako\sborka.ps1" -Proba $version
    if ($LASTEXITCODE) { throw "Не собралась версия $version" }
}
# Своё «Что нового»: номера пробных не зависят от настоящей версии
$news = "$root\res\whatsnew.md"
[IO.File]::WriteAllText($news, "# 2.0.0`n`n- Пробная версия.`n", $utf8)
Invoke-Build 2.0.0
$secret = "$env:RUNNER_TEMP\klyuch.txt"
$open = & "$root\build-proba\LasSubbik2Sign.exe" keys $secret
if ($LASTEXITCODE) { throw 'Не вышло сделать ключ' }
[IO.File]::WriteAllText("$root\res\update-key.txt", "$open`n", $utf8)
$env:LAS_UPDATE_SECRET_FILE = $secret
Invoke-Build 2.0.0
& "$root\upakovat.ps1" -Tools $Tools -Build "$root\build-proba" -Out $Out
Copy-Item "$Out\LasSubbik2Proba-Setup.exe" "$Out\setup-2.0.0.exe"
# У настоящего выпуска из прошлого есть только список и пакет целиком
Get-ChildItem $Out -File | Where-Object { $_.Name -notmatch 'full\.nupkg$|^update\.json$|^setup-' } | Remove-Item
[IO.File]::WriteAllText($news, "# 2.0.1 — 2026-12-23`n`n- Пробное обновление: проверяем, что оно ставится само.`n`n" + [IO.File]::ReadAllText($news), $utf8)
Invoke-Build 2.0.1
& "$root\upakovat.ps1" -Tools $Tools -Build "$root\build-proba" -Out $Out
Remove-Item $secret
