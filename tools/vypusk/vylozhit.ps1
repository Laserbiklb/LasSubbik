# Выкладывает проверенного кандидата в выпуски GitHub. Только по слову Дмитрия «публикуй».
#   vylozhit.ps1 -From папка [-Gh gh.exe]             — только проверить
#   vylozhit.ps1 -From папка [-Gh gh.exe] -Vylozhit   — проверить и выложить
#   -Proba — пробная версия для друзей: на странице выпусков видна, но сама ни у кого не ставится
param([Parameter(Mandatory)][string]$From, [string]$Gh = 'gh', [string]$Build = "$PSScriptRoot\..\..\build", [switch]$Vylozhit, [switch]$Proba)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$From = (Resolve-Path $From).Path
$key = ([IO.File]::ReadAllLines("$root\res\update-key.txt"))[0].Trim()
& "$Build\LasSubbik2Sign.exe" check "$From\update.json" $key
if ($LASTEXITCODE) { throw 'Подпись списка не сходится с ключом программы' }
$list = ([IO.File]::ReadAllText("$From\update.json") -split "`n", 2)[1] | ConvertFrom-Json
$version = $list.version
if ($list.program -ne 'LasSubbik2') { throw "Это не LasSubbik 2, а $($list.program)" }
# Отличия для прошлых версий лежат в своих выпусках; здесь — только файлы этой
foreach ($f in $list.files | Where-Object { $_.version -eq $version }) {
    $p = "$From\$($f.name)"
    if (-not (Test-Path $p)) { throw "Нет файла $($f.name)" }
    if ((Get-Item $p).Length -ne $f.size -or (Get-FileHash $p -Algorithm SHA256).Hash.ToLower() -ne $f.sha256) { throw "Файл $($f.name) не тот, что подписан" }
    "Сходится: $($f.name)"
}
if (-not (Test-Path "$From\LasSubbik2-Setup.exe")) { throw 'Нет установщика' }
# Три главные новости сразу, остальные раскрываются
$news = @((($list.notes -split '(?m)^# ')[1] -split "`n", 2)[1].Trim() -split "`r?`n" | Where-Object { $_.Trim() })
$short = $news[0..([Math]::Min(2, $news.Count - 1))] -join "`n"
if ($news.Count -gt 3) { $short += "`n`n<details>`n<summary><b>Все изменения</b></summary>`n<br>`n`n" + ($news[3..($news.Count - 1)] -join "`n") + "`n</details>" }
$page = [IO.File]::ReadAllText("$PSScriptRoot\stranica.md").Replace('{что нового}', $short)
$site = 'https://raw.githubusercontent.com/Laserbiklb/LasSubbik/v' + $version + '/docs/stranica'      # по метке: картинки выпуска не сменятся
$setup = "https://github.com/Laserbiklb/LasSubbik/releases/download/v$version/LasSubbik2-Setup.exe"
$note = if ($Proba) { [IO.File]::ReadAllText("$PSScriptRoot\proba.md") } else { '' }
$page = $page.Replace('{картинки}', $site).Replace('{установщик}', $setup).Replace('{пробная}', $note)
if ($page -match '\{[а-я ]+\}') { throw "На странице осталось незаполненное: $($Matches[0])" }
$text = Join-Path $env:TEMP "lassubbik-$version.md"
[IO.File]::WriteAllText($text, $page, (New-Object Text.UTF8Encoding $false))
"Версия $version, страница: $text"
if (-not $Vylozhit) { 'Проверено. Ничего не выложено.'; exit 0 }
$kind = @(if ($Proba) { '--prerelease', '--latest=false' } else { '--latest' })
$title = if ($Proba) { "LasSubbik $version — пробная версия" } else { "LasSubbik $version" }
$files = @(Get-ChildItem $From -File | ForEach-Object FullName)
& $Gh release create "v$version" @files -R Laserbiklb/LasSubbik --verify-tag @kind --title $title --notes-file $text
if ($LASTEXITCODE) { throw 'GitHub не принял выпуск' }
