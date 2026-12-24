# An isolated, unsaved PIE study. Run only one editor process at a time.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('reference','spell','parallel','arc','arc-top','land')][string]$Case,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [string]$Editor = 'C:\Program Files\Epic Games\UE_5.9\Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
)
$ErrorActionPreference = 'Stop'
if (Get-Process UnrealEditor*,UnrealBuildTool,dotnet,LiveCoding*,ShaderCompileWorker,MSBuild -ErrorAction SilentlyContinue) {
    throw 'Wait for existing Unreal and build processes to finish.'
}
$project = (Resolve-Path -LiteralPath "$PSScriptRoot\..\..\..\Project_J.uproject").Path
$scriptPath = (Resolve-Path -LiteralPath "$PSScriptRoot\Capture.py").Path
$editorPath = (Resolve-Path -LiteralPath $Editor).Path
$directory = (New-Item -ItemType Directory -Path $OutputDirectory).FullName
$reportPath = Join-Path $directory 'report.json'
$previousCase = $env:PJ_VFX_CASE
$previousPath = $env:PROJECT_J_HUNT_PACK_REPORT
try {
    $env:PJ_VFX_CASE = $Case.ToLowerInvariant()
    $env:PROJECT_J_HUNT_PACK_REPORT = $reportPath
    $launchArgs = @(('"{0}"' -f $project),('-ExecutePythonScript="{0}"' -f $scriptPath),
        '-RenderOffscreen','-unattended','-NoSound','-NoSplash','-NoLiveCoding',
        '-NoAutoSave','-NoSourceControl','-NoP4','-EnablePlugins=ProceduralMeshComponent',
        '-ResX=1440','-ResY=810','-ForceRes','-benchmark','-fps=60','-UseFixedTimeStep',
        ('-abslog="{0}\capture.log"' -f $directory))
    $process = Start-Process -FilePath $editorPath -ArgumentList $launchArgs -WindowStyle Hidden -PassThru -Wait
    if ($process.ExitCode -ne 0 -or !(Test-Path -LiteralPath $reportPath)) {
        throw "Capture failed. See $directory\capture.log"
    }
    $report = Get-Content -Raw -LiteralPath $reportPath | ConvertFrom-Json
    if (!$report.passed) { throw $report.error }
    foreach ($scene in $report.attacks.PSObject.Properties) {
        for ($i=0; $i -lt $scene.Value.frames; $i+=2) {
            $frame = Join-Path $directory ('reel\{0}{1:0000}.png' -f $scene.Name, $i)
            if (!(Test-Path -LiteralPath $frame)) { throw "Missing capture $frame" }
        }
    }
    $report
}
finally {
    $env:PJ_VFX_CASE = $previousCase
    $env:PROJECT_J_HUNT_PACK_REPORT = $previousPath
}
