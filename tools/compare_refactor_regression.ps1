param(
    [Parameter(Mandatory = $true)][string]$Baseline,
    [Parameter(Mandatory = $true)][string]$Current
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# Compares section headers (command + exit code) and report keys; values may differ between runs.
function Get-Signature([string]$file) {
    Get-Content -Path $file -Encoding UTF8 | ForEach-Object {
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
