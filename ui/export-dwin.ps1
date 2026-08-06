$ErrorActionPreference = 'Stop'

$uiDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$outDir = Join-Path $uiDir 'dwin-export'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$indexPath = Join-Path $uiDir 'index.html'
$indexUri = [System.Uri]::new((Resolve-Path $indexPath).Path).AbsoluteUri
$screens = @(
    @{ Name = 'overview'; File = '01-overview.png' },
    @{ Name = 'voltage'; File = '02-voltage.png' },
    @{ Name = 'temp'; File = '03-temperature.png' },
    @{ Name = 'resistance'; File = '04-resistance.png' },
    @{ Name = 'settings'; File = '05-settings.png' }
)

foreach ($screen in $screens) {
    $url = "$indexUri`?dwinExport=1&dwinStatic=1&screen=$($screen.Name)"
    $outFile = Join-Path $outDir $screen.File
    npx --yes playwright screenshot --viewport-size=480,272 --wait-for-selector="#dwinCanvas" --wait-for-timeout=1000 $url $outFile
    Write-Host "exported $($screen.File)"
}

