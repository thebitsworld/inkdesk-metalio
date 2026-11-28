# Flash the WSL build of inkdesk from Windows.
#   powershell -ExecutionPolicy Bypass -File tools\flash\flash.ps1 -Port COM5          # bootloader, otadata, app (settings kept)
#   powershell -ExecutionPolicy Bypass -File tools\flash\flash.ps1 -Port COM5 -Full    # bootloader + table + app
# Use -Full the first time (the partition table differs from dpReader and the
# vendor firmware) and whenever partitions.csv changes. -Full also erases NVS
# and otadata so old settings from another firmware are not misread.
param(
    [Parameter(Mandatory = $true)][string]$Port,
    [switch]$Full,
    [string]$Build = "\\wsl.localhost\Ubuntu-26.04\home\ubuntu\inkdesk-metalio\build"
)
$ErrorActionPreference = "Stop"
foreach ($f in "bootloader\bootloader.bin", "partition_table\partition-table.bin", "ota_data_initial.bin", "inkdesk.bin") {
    if (-not (Test-Path (Join-Path $Build $f))) { throw "missing ${f}: run idf.py build in WSL first" }
}
$common = @("--chip", "esp32s31", "--port", $Port, "--baud", "460800", "--before", "default-reset", "--after", "hard-reset")
if ($Full) {
    python -m esptool @common erase-region 0x9000 0x8000   # nvs + otadata
    if ($LASTEXITCODE -ne 0) { throw "erase failed" }
    python -m esptool @common write-flash --flash-mode dio --flash-size 16MB --flash-freq 80m `
        0x2000 (Join-Path $Build "bootloader\bootloader.bin") `
        0x8000 (Join-Path $Build "partition_table\partition-table.bin") `
        0xf000 (Join-Path $Build "ota_data_initial.bin") `
        0x20000 (Join-Path $Build "inkdesk.bin")
} else {
    # The bootloader (it rolls back an update that did not start) and the
    # initial otadata with the app: after an update without the cable the
    # device may boot ota_1, and this app goes to ota_0. NVS is kept.
    python -m esptool @common write-flash `
        0x2000 (Join-Path $Build "bootloader\bootloader.bin") `
        0xf000 (Join-Path $Build "ota_data_initial.bin") `
        0x20000 (Join-Path $Build "inkdesk.bin")
}
if ($LASTEXITCODE -ne 0) { throw "write-flash failed" }
