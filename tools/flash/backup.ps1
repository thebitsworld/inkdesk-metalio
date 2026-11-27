# Back up the whole 16 MB flash of a Metalio E-INK4 Plus and record its eFuses.
# Run on Windows with Python + esptool (pip install esptool), device on USB-C.
#   powershell -ExecutionPolicy Bypass -File tools\flash\backup.ps1 -Port COM5
# Writes backups\<date>-<label>.backup.bin, a SHA-256 file and efuse-summary.txt.
param(
    [Parameter(Mandatory = $true)][string]$Port,
    [string]$Label = "metalio",
    [string]$OutDir = "$env:USERPROFILE\metalio-backups"
)
$ErrorActionPreference = "Stop"
New-Item -ItemType Directory -Force $OutDir | Out-Null
$stamp = Get-Date -Format "yyyyMMdd-HHmm"
$bin = Join-Path $OutDir "$stamp-$Label.backup.bin"
$efuse = Join-Path $OutDir "$stamp-$Label.efuse-summary.txt"

Write-Host "== eFuse summary (read only)"
python -m espefuse --chip esp32s31 --port $Port summary | Tee-Object -FilePath $efuse
if ($LASTEXITCODE -ne 0) { throw "espefuse failed (port busy, or device asleep?)" }
$text = Get-Content $efuse -Raw
if ($text -match "SECURE_BOOT_EN\s.*=\s*True" -or $text -match "SPI_BOOT_CRYPT_CNT\s.*=\s*[1-7]\b") {
    Write-Warning "Secure boot or flash encryption looks enabled: a self-built image will NOT boot. Stop and check $efuse."
}

Write-Host "== Reading 16 MB flash to $bin (takes a few minutes)"
python -m esptool --chip esp32s31 --port $Port --baud 460800 read-flash 0x0 0x1000000 $bin
if ($LASTEXITCODE -ne 0) { throw "read-flash failed" }

$hash = (Get-FileHash $bin -Algorithm SHA256).Hash
"$hash  $(Split-Path $bin -Leaf)" | Set-Content "$bin.sha256"
Write-Host "== Done: $bin"
Write-Host "   SHA-256 $hash"
Write-Host "   Keep a second copy off this PC. Restore with tools\flash\restore.ps1."
