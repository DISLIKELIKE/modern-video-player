param(
    [Parameter(Mandatory = $true)][string]$Baseline,
    [Parameter(Mandatory = $true)][string]$Current
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# The async console logger can split a report line as "<prefix><timestamped log>" + "<suffix>"; join them back.
function Get-RepairedLines([string]$file) {
    $lines = @(Get-Content -Path $file -Encoding UTF8)
    $pattern = '^([a-z0-9][a-z0-9-]*[A-Za-z0-9_.]*?)\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3} \['
    for ($i = 0; $i -lt $lines.Count; $i++) {
        if ($lines[$i] -match $pattern -and ($i + 1) -lt $lines.Count) {
            Write-Host "[compare][rejoin] ${file}: line $($i + 1) was split by a log line; rejoined with the next line"
            $matches[1] + $lines[$i + 1]
            $i++
        } else {
            $lines[$i]
        }
    }
}

# Compares section headers (command + exit code) and report keys; values may differ between runs.
function Get-Signature([string]$file) {
    Get-RepairedLines $file | ForEach-Object {
        if ($_ -like '### *') { $_ }
        elseif ($_ -match '^[a-z0-9][a-z0-9-]*\.[A-Za-z0-9_.]+=') { ($_ -split '=', 2)[0] }
        elseif ($_ -match '^\s*"[a-z_]+":') { ($_.Trim() -split ':', 2)[0] }
    }
}

$diff = Compare-Object (Get-Signature $Baseline) (Get-Signature $Current) -SyncWindow 0
if ($diff) {
    $diff | Format-Table -AutoSize | Out-String -Width 220
    exit 1
}
Write-Output 'SIGNATURE IDENTICAL'
exit 0
