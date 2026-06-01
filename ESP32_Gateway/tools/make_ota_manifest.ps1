param(
  [Parameter(Mandatory=$true)][string]$Firmware,
  [Parameter(Mandatory=$true)][int]$VersionCode,
  [Parameter(Mandatory=$true)][string]$VersionLabel,
  [Parameter(Mandatory=$true)][string]$FirmwareUrl,
  [Parameter(Mandatory=$true)][string]$ReleaseTag,
  [Parameter(Mandatory=$true)][string]$OutFile,
  [string]$Notes = ""
)

if (-not (Test-Path -LiteralPath $Firmware)) {
  throw "Firmware not found: $Firmware"
}

$hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $Firmware).Hash.ToLowerInvariant()
$size = (Get-Item -LiteralPath $Firmware).Length
$publishedAt = (Get-Date).ToUniversalTime().ToString("yyyy-MM-ddTHH:mm:ssZ")

$manifest = [ordered]@{
  schema = "ota-manifest-v1"
  version_code = $VersionCode
  version_label = $VersionLabel
  firmware_url = $FirmwareUrl
  firmware_size = $size
  firmware_sha256 = $hash
  release_tag = $ReleaseTag
  published_at = $publishedAt
  notes = $Notes
}

$manifest | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $OutFile -Encoding UTF8
Write-Host "Wrote manifest to $OutFile"
