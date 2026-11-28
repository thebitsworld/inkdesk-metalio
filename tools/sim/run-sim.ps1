# Run the inkdesk simulator from Windows (WSL + WSLg). Extra arguments go to sim.sh:
#   powershell -ExecutionPolicy Bypass -File tools\sim\run-sim.ps1 -zoom 0.8
param([Parameter(ValueFromRemainingArguments = $true)] $Rest)
$repo = (Resolve-Path "$PSScriptRoot\..\..").Path
$wslRepo = (wsl -d Ubuntu-26.04 -- wslpath -a $repo).Trim()
$extra = ($Rest | ForEach-Object { $_ -replace '^-(?!-)', '--' }) -join ' '
wsl -d Ubuntu-26.04 -- bash -c "cd '$wslRepo' && bash tools/sim/sim.sh $extra"
