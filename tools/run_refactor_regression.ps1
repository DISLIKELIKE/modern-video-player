param(
    [Parameter(Mandatory = $true)][string]$OutputFile,
    [string]$Configuration = 'Debug'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$root = Resolve-Path (Join-Path $PSScriptRoot '..')
Set-Location $root
if (Test-Path $OutputFile) { throw "Output exists: $OutputFile" }

$exe = Join-Path $root "build-vs2022-x64\$Configuration\modern-video-player.exe"
$media = '.\juren-30s.mp4'
$noAudio = '.\samples\source\base_h264_aac.mp4'
$subtitleMedia = '.\build-playlist-sdk\subtitle-list-fixture.mkv'
$ass = '.\samples\subtitles\opengl_ass_style_validation.ass'
$settings = Join-Path $env:TEMP ('mvp_regression_' + [guid]::NewGuid().ToString('N') + '.ini')
$lut = (Get-ChildItem .\samples\lut\*.cube | Select-Object -First 1).FullName

$checks = @(
    @('--version'),
    @('--capabilities'),
    @('--evaluate-target', '1920', '1080', '30', '2', '8'),
    @('--probe-file', $media, '--json'),
    @('--probe-file', $noAudio, '--json'),
    @('--probe-file', $media),
    @('--subtitle-sync-check', $ass),
    @('--subtitle-style-check', $ass),
    @('--embedded-subtitle-check', $subtitleMedia),
    @('--embedded-subtitle-list', $subtitleMedia),
    @('--embedded-subtitle-select-check', $subtitleMedia, '2'),
    @('--embedded-subtitle-policy-check', $subtitleMedia),
    @('--subtitle-ownership-check', $subtitleMedia),
    @('--attachment-font-check', $subtitleMedia),
    @('--directwrite-font-collection-check', $subtitleMedia),
    @('--bitmap-subtitle-stress-check'),
    @('--embedded-subtitle-live-packet-check', $subtitleMedia),
    @('--libass-shaping-check', $ass),
    @('--playlist-flow-check', $media, $media, $media, $media, $media),
    @('--settings-persistence-check', $settings),
    @('--renderer-fallback-check', $media),
    @('--windows-backend-check', $media),
    @('--chapter-nav-check', $media),
    @('--ab-repeat-check', $media),
    @('--frame-step-check', $media),
    @('--delay-adjust-check', $media, $ass),
    @('--numeric-seek-check', $media),
    @('--seek-burst-serial-check', $media, '6'),
    @('--paused-seek-serial-check', $media, '4'),
    @('--close-reopen-serial-check', $media, '900'),
    @('--forced-failsession-check', $media, '2200'),
    @('--performance-log-check', $media, '1500'),
    @('--interaction-freeze-check', $media, '1800'),
    @('--core-playback-behavior-check', $media, '1800'),
    @('--ui-interaction-check', $media, '1800'),
    @('--linux-software-audio-check', $media, '1800'),
    @('--d3d11-diagnostics'),
    @('--d3d11-hdr-output-check', $media, '1200'),
    @('--opengl-diagnostics'),
    @('--vulkan-diagnostics'),
    @('--opengl-output-color-check', $media, $lut),
    @('--opengl-output-color-icc-check', $media),
    @('--plugin-check'),
    @('--streaming-buffer-check', 'http://127.0.0.1:1/none.m3u8'),
    @('--adaptive-bitrate-check', 'http://127.0.0.1:1/none.m3u8', '1000000,2000000'),
    @('--screenshot-check', $media),
    @('--subtitle-track', 'abc'),
    @('--subtitle'),
    @('--unknown-flag')
)

foreach ($check in $checks) {
    $ErrorActionPreference = 'Continue'
    $output = @(& $exe @check 2>&1 | ForEach-Object { $_.ToString() })
    $code = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    $label = ($check -join ' ').Replace($settings, 'SETTINGS').Replace($lut, 'LUT')
    Add-Content -Path $OutputFile -Value "### $label EXIT=$code" -Encoding UTF8
    $output |
        Where-Object { $_ -notmatch '^\d{4}-\d{2}-\d{2} ' -and $_ -notmatch 'GetConsoleScreenBufferInfo' } |
        Add-Content -Path $OutputFile -Encoding UTF8
    Write-Output ("{0} EXIT={1}" -f $check[0], $code)
}
