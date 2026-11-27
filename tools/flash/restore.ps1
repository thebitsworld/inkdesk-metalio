# Write a full 16 MB backup (from backup.ps1) back to the device at 0x0.
#   powershell -ExecutionPolicy Bypass -File tools\flash\restore.ps1 -Port COM5 -Image <file>.backup.bin
param(
    [Parameter(Mandatory = $true)][string]$Port,
    [Parameter(Mandatory = $true)][string]$Image
)
$ErrorActionPreference = "Stop"
if ((Get-Item $Image).Length -ne 0x1000000) { throw "$Image is not a full 16 MB image" }
$sha = "$Image.sha256"
if (Test-Path $sha) {
    $want = (Get-Content $sha).Split(" ")[0]
    $have = (Get-FileHash $Image -Algorithm SHA256).Hash
    if ($want -ne $have) { throw "SHA-256 mismatch: the backup file is damaged" }
}
python -m esptool --chip esp32s31 --port $Port --baud 460800 write-flash 0x0 $Image
if ($LASTEXITCODE -ne 0) { throw "write-flash failed" }
