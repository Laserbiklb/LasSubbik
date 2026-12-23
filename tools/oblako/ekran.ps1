# Экран облачной машины — 1024×768, окно программы в него не помещается. Ставит 1920×1080
$ErrorActionPreference = 'Stop'
trap { "::error::$_"; exit 1 }
if (-not $env:GITHUB_ACTIONS) { throw 'Только для облака: на своём компьютере экран не меняем' }
if (Get-Command Set-DisplayResolution -ErrorAction SilentlyContinue) { Set-DisplayResolution -Width 1920 -Height 1080 -Force }
Add-Type -AssemblyName System.Windows.Forms
$b = [Windows.Forms.Screen]::PrimaryScreen.Bounds
"Экран: $($b.Width)×$($b.Height)"
# Падения мимо программы доходят до сторожа через отчёты Windows; на серверной Windows они бывают выключены
$wer = 'HKLM:\SOFTWARE\Microsoft\Windows\Windows Error Reporting'
"Отчёты Windows: " + ((Get-ItemProperty $wer | Select-Object Disabled, DontShowUI | Out-String).Trim() -replace '\s+', ' ') + ', служба ' + (Get-Service WerSvc).Status + ' ' + (Get-Service WerSvc).StartType
Set-ItemProperty $wer Disabled 0 -Type DWord
Set-ItemProperty $wer DontShowUI 1 -Type DWord
Set-ItemProperty $wer ForceQueue 0 -Type DWord
Set-Service WerSvc -StartupType Manual
Start-Service WerSvc
if ($b.Width -lt 1920) { "::error::Экран остался $($b.Width)x$($b.Height)"; exit 1 }
