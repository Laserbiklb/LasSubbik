# Собирает установщик и файлы обновления из готовой сборки. Ничего не выкладывает.
#   upakovat.ps1 -Tools папка [-Build build] [-Out out\vypusk]
#   Tools — папка, где лежит сборщик Velopack (vpk). В Out остаются прошлые версии: из них делаются отличия.
#   Секретный ключ подписи — в переменной LAS_UPDATE_SECRET или в файле из LAS_UPDATE_SECRET_FILE.
param([string]$Tools = $env:LASSUBBIK_TOOLS, [string]$Build = "$PSScriptRoot\build", [string]$Out = "$PSScriptRoot\out\vypusk")
$ErrorActionPreference = 'Stop'
$qt = if ($env:LASSUBBIK_QT) { $env:LASSUBBIK_QT } else { 'D:\Qt\6.12.1\msvc2022_64' }
$gen = [IO.File]::ReadAllText("$Build\gen\identity.h")
function Read-Define($name) { if ($gen -match "#define $name `"([^`"]*)`"") { $Matches[1] } else { throw "Нет $name" } }
$id = Read-Define 'LAS_ID'; $title = Read-Define 'LAS_NAME'; $version = Read-Define 'LAS_VERSION'; $key = Read-Define 'LAS_UPDATE_KEY'
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path
if (Test-Path "$Out\$id-$version-full.nupkg") { throw "Версия $version уже собрана: $Out" }

# Только нужное программе
$stage = "$Build\stage"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory $stage, "$stage\licenses" | Out-Null
Copy-Item "$Build\LasSubbik2.exe", "$Build\LasSubbik2Start.exe", "$Build\LasSubbik2Guard.exe", "$Build\LasSubbik2Plug.exe", "$Build\LasSubbik2Neuro.exe", "$Build\onnxruntime.dll", "$Build\DirectML.dll", "$Build\silero_vad.onnx", "$Build\crashpad_wer.dll" $stage
foreach ($n in 'avformat-63', 'avcodec-63', 'avutil-61', 'swresample-7') { Copy-Item "$Build\$n.dll" $stage }
Copy-Item "$Build\LasSubbik2Setup.exe" "$stage\LasSubbik2Uninstall.exe"      # то же окно, но без груза: удаление
Copy-Item "$Build\dictionaries" "$stage\dictionaries" -Recurse
Copy-Item "$Build\llama" "$stage\llama" -Recurse
Copy-Item "$PSScriptRoot\res\licenses\*.txt" "$stage\licenses" -Exclude list.txt
& "$qt\bin\windeployqt.exe" --release --no-translations --no-compiler-runtime --no-opengl-sw --no-system-d3d-compiler --no-system-dxc-compiler --skip-plugin-types generic,networkinformation,tls "$stage\LasSubbik2.exe" | Out-Null
if ($LASTEXITCODE) { throw 'windeployqt не справился' }
# Библиотеки Visual C++ — рядом с программой: ставить их отдельно человеку не надо
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest -property installationPath
$crt = Get-ChildItem "$vs\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT" -Directory | Sort-Object FullName | Select-Object -Last 1
foreach ($n in 'msvcp140.dll', 'msvcp140_1.dll', 'msvcp140_2.dll', 'vcruntime140.dll', 'vcruntime140_1.dll') { Copy-Item "$($crt.FullName)\$n" $stage }

$vpk = Get-ChildItem "$Tools\vpk\tools\net*\any\vpk.dll" | Where-Object { $_.FullName -match 'net8' } | Select-Object -First 1
if (-not $vpk) { throw "Нет сборщика Velopack в $Tools" }
$env:DOTNET_ROLL_FORWARD = 'Major'
& dotnet $vpk.FullName pack --packId $id --packVersion $version --packDir $stage --packTitle $title --packAuthors Laserbik --mainExe LasSubbik2Start.exe `
    --icon "$PSScriptRoot\res\lassubbik.ico" --aumid "Laserbik.$id" --shortcuts 'Desktop,StartMenuRoot' --skipVeloAppCheck --delta BestSize --outputDir $Out
if ($LASTEXITCODE) { throw 'Velopack не собрал пакет' }
# Наше окно установки, за ним установщик Velopack и запись о нём (src/core/setup.h): место, размер, сколько займёт программа
$inner = Get-Item "$Out\$id-win-Setup.exe"
$head = Get-Item "$Build\LasSubbik2Setup.exe"
$need = (Get-ChildItem $stage -Recurse -File | Measure-Object Length -Sum).Sum + (Get-Item "$Out\$id-$version-full.nupkg").Length + 8MB
$to = [IO.File]::Create("$Out\$id-Setup.exe")
try {
    foreach ($f in $head, $inner) { $from = [IO.File]::OpenRead($f.FullName); try { $from.CopyTo($to) } finally { $from.Close() } }
    $tail = [Text.Encoding]::ASCII.GetBytes('LasSubbik-setup1') + [BitConverter]::GetBytes([uint64]$head.Length) + [BitConverter]::GetBytes([uint64]$inner.Length) + [BitConverter]::GetBytes([uint64]$need)
    $to.Write($tail, 0, $tail.Length)
} finally { $to.Close() }
Remove-Item $inner
foreach ($n in "$id-win-Portable.zip", 'RELEASES', 'assets.win.json') { if (Test-Path "$Out\$n") { Remove-Item "$Out\$n" } }

# Список обновления: новая версия целиком и отличия всех прошлых, если они известны
$files = @()
function Read-Package($name, $v, $from) {
    $f = Get-Item "$Out\$name"
    $e = [ordered]@{ version = $v; name = $name; size = $f.Length; sha256 = (Get-FileHash $f.FullName -Algorithm SHA256).Hash.ToLower() }
    if ($from) { $e.from = $from }
    $e
}
$files += Read-Package "$id-$version-full.nupkg" $version
$last = "$Out\update.json"
if (Test-Path $last) {
    & "$Build\LasSubbik2Sign.exe" check $last $key | Out-Null
    if ($LASTEXITCODE) { throw 'У прошлого списка не сошлась подпись' }
    $before = ([IO.File]::ReadAllText($last) -split "`n", 2)[1] | ConvertFrom-Json
    if (Test-Path "$Out\$id-$version-delta.nupkg") { $files += Read-Package "$id-$version-delta.nupkg" $version $before.version }
    $files += @($before.files | Where-Object { $_.from })
}
$body = [ordered]@{ program = $id; version = $version; notes = [IO.File]::ReadAllText("$PSScriptRoot\res\whatsnew.md"); files = @($files) } | ConvertTo-Json -Depth 5 -Compress
[IO.File]::WriteAllText("$Out\list.tmp", $body)
& "$Build\LasSubbik2Sign.exe" sign "$Out\list.tmp" "$Out\update.json"
if ($LASTEXITCODE) { throw 'Список не подписан' }
Remove-Item "$Out\list.tmp"
& "$Build\LasSubbik2Sign.exe" check "$Out\update.json" $key
if ($LASTEXITCODE) { throw 'Ключ подписи не от этой программы' }
Get-ChildItem $Out | ForEach-Object { '{0,12:N0}  {1}' -f $_.Length, $_.Name }
