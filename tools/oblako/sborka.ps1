# Собирает программу в облаке; ошибки сборки выводит прямо на страницу GitHub.
#   sborka.ps1 [-Proba версия]
param([string]$Proba)
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$log = New-Object Collections.Generic.List[string]
$line = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "$root\sobrat.ps1")
if ($Proba) { $line += '-Proba', $Proba }
& powershell.exe @line 2>&1 | ForEach-Object { $t = "$_"; $log.Add($t); $t }
$code = $LASTEXITCODE
if ($env:LASSUBBIK_CCACHE) { & $env:LASSUBBIK_CCACHE --show-stats }
if (-not $code) { exit 0 }
$wrong = @($log | Where-Object { $_ -match 'error|FAILED|CMake Error' } | Select-Object -Unique -First 25)
"::error::Сборка: код $code%0A" + (($wrong + '--- конец журнала' + @($log | Select-Object -Last 25)) -replace '%', '%25' -join '%0A')
exit 1
