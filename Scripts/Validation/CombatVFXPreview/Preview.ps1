# Capture either a design study or the saved effects in an unsaved PIE session. Run only one editor process at a time.
[CmdletBinding(DefaultParameterSetName='Capture')]
param(
    [Parameter(Mandatory,ParameterSetName='Check')][switch]$CheckOnly,
    [Parameter(Mandatory,ParameterSetName='Capture')][ValidateSet('reference','spell','parallel','arc','arc-top','land')][string]$Case,
    [Parameter(Mandatory,ParameterSetName='Live')][ValidateSet('great','spell','land','heavy','arcane','close','balance','air','branches','impacts','allgreat','allspell')][string]$Live,
    [Parameter(Mandatory,ParameterSetName='Capture')]
    [Parameter(Mandatory,ParameterSetName='Live')][string]$OutputDirectory,
    [string]$Editor = 'C:\Program Files\Epic Games\UE_5.9\Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
)
$ErrorActionPreference = 'Stop'
$project = (Resolve-Path -LiteralPath "$PSScriptRoot\..\..\..\Project_J.uproject").Path
if (!$Live) {
    $content = Join-Path (Split-Path -Parent $project) 'Content'
    $textures = @(Get-Content -LiteralPath "$PSScriptRoot\Materials.json" -Raw -Encoding UTF8 | ConvertFrom-Json)
    if ($textures.Count -ne 4) { throw 'Materials.json requires Brush, Grain, Vapor and BloomMask in order.' }
    $problems = foreach ($package in $textures) {
        if ($package -cnotmatch '^/Game/[-a-zA-Z0-9_/]+$') { throw "Invalid texture package: $package" }
        $asset = Join-Path $content ($package.Substring(6) + '.uasset')
        if (!(Test-Path -LiteralPath $asset -PathType Leaf)) {
            "Missing: $asset"
            continue
        }
        # Reject empty files and LFS pointers before starting an editor.
        $stream = [IO.File]::OpenRead($asset)
        try {
            $header = New-Object byte[] 4
            if ($stream.Read($header, 0, 4) -ne 4 -or [BitConverter]::ToString($header) -ne 'C1-83-2A-9E') {
                "Invalid Unreal package header: $asset"
            }
        } finally {
            $stream.Dispose()
        }
    }
    if ($problems) { throw (($problems -join "`n") + "`nSee Docs/Combat/Authoring/CombatVFXLibrary.md") }
    if ($CheckOnly) {
        Write-Output 'All four local preview texture headers verified. Editor loading not tested.'
        return
    }
}
if (Get-Process UnrealEditor*,UnrealBuildTool,dotnet,LiveCoding*,ShaderCompileWorker,MSBuild -ErrorAction SilentlyContinue) {
    throw 'Wait for existing Unreal and build processes to finish.'
}
$entry = if ($Live) { 'Live.py' } else { 'Capture.py' }
$scriptPath = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot $entry)).Path
$editorPath = (Resolve-Path -LiteralPath $Editor).Path

# Two launches can pass the process check before either editor starts.
$lockPath = Join-Path (Split-Path -Parent $project) 'Saved/CombatPreview.lock'
[void][System.IO.Directory]::CreateDirectory((Split-Path -Parent $lockPath))
$guard = [System.IO.FileStream]::new($lockPath, [System.IO.FileMode]::CreateNew,
    [System.IO.FileAccess]::ReadWrite, [System.IO.FileShare]::None, 4096, [System.IO.FileOptions]::DeleteOnClose)
$previousCase = $env:PJ_VFX_CASE
$previousPath = $env:PROJECT_J_HUNT_PACK_REPORT
try {
    $directory = (New-Item -ItemType Directory -Path $OutputDirectory).FullName
    $reportPath = Join-Path $directory 'report.json'
    $env:PJ_VFX_CASE = if ($Live) { $Live.ToLowerInvariant() } else { $Case.ToLowerInvariant() }
    $env:PROJECT_J_HUNT_PACK_REPORT = $reportPath
    $catalog = $Live -in @('allgreat','allspell')
    $screen = if ($catalog) { @('-ResX=960','-ResY=540','-fps=30') } else { @('-ResX=1440','-ResY=810','-fps=60') }
    $launchArgs = @(('"{0}"' -f $project),('-ExecutePythonScript="{0}"' -f $scriptPath),
        '-RenderOffscreen','-unattended','-NoSound','-NoSplash','-NoLiveCoding',
        '-NoAutoSave','-NoSourceControl','-NoP4',
        '-ForceRes','-benchmark','-UseFixedTimeStep',
        ('-abslog="{0}\capture.log"' -f $directory))
    $launchArgs += $screen
    if (!$Live) { $launchArgs += '-EnablePlugins=ProceduralMeshComponent' }
    $process = Start-Process -FilePath $editorPath -ArgumentList $launchArgs -WindowStyle Hidden -PassThru -Wait
    if ($process.ExitCode -ne 0 -or !(Test-Path -LiteralPath $reportPath)) {
        throw "Capture failed. See $directory\capture.log"
    }
    $report = Get-Content -Raw -LiteralPath $reportPath | ConvertFrom-Json
    if (!$report.passed) { throw $report.error }
    $stride = if ($catalog) { 1 } else { 2 }
    $format = if ($catalog) { 'reel\{0}_{1:0000}.png' } else { 'reel\{0}{1:0000}.png' }
    foreach ($scene in $report.attacks.PSObject.Properties) {
        for ($i=0; $i -lt $scene.Value.frames; $i+=$stride) {
            $frame = Join-Path $directory ($format -f $scene.Name, $i)
            if (!(Test-Path -LiteralPath $frame)) { throw "Missing capture $frame" }
        }
    }
    $report
}
finally {
    $env:PJ_VFX_CASE = $previousCase
    $env:PROJECT_J_HUNT_PACK_REPORT = $previousPath
    $guard.Dispose()
}
