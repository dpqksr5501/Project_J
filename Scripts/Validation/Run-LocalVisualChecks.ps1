#Requires -Version 7.4
param(
    [Parameter(Mandatory)][ValidatePattern('^[A-Za-z0-9_-]+$')][string]$RunName,
    [ValidateSet('Ridge','Navigation','Body')][string[]]$Checks = @('Ridge','Navigation','Body'),
    [ValidateSet(0,3)][int]$UAFMode = 3,
    [string]$UnrealEditor,
    [string]$EngineRoot
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../..").Path.Replace('\','/')
. "$root/Scripts/Audit/Continuation-EnginePaths.ps1"
$editor = if ($UnrealEditor) {
    if (!(Test-Path -LiteralPath $UnrealEditor -PathType Leaf)) { throw "Unreal Editor executable missing at '$UnrealEditor'." }
    (Resolve-Path -LiteralPath $UnrealEditor).Path
} else {
    Resolve-ContinuationEngineTool -EngineRoot $EngineRoot -Tool Editor
}
. "$root/Scripts/Audit/Continuation-ScratchPaths.ps1"
$context = Get-ContinuationScratchContext $root
$failures = @()
foreach ($name in ($Checks | Select-Object -Unique)) {
    $active = @(Get-Process UnrealEditor*,Project_J,UnrealBuildTool,dotnet,LiveCoding*,MSBuild,ShaderCompileWorker -ErrorAction SilentlyContinue)
    if ($active.Count) { throw 'Wait for existing Unreal and build processes.' }
    $label = "$RunName-$name"
    $output = "$root/Saved/Validation/Continuation_20261014/$label"
    if (Test-Path -LiteralPath $output) { throw "Use an unused run name. Existing evidence: $output" }
    $scratch = New-ContinuationScratchRun $context $label
    New-Item -ItemType Directory -Path $output | Out-Null
    $arguments = @("$root/Project_J.uproject",'-d3d12','-RenderOffscreen','-windowed','-ResX=1280','-ResY=720',
        '-unattended','-nop4','-nosound','-NoLiveCoding','-NoDDCCleanup',
        '-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False',
        "-UserDir=$($scratch.UserDirectory)","-ABSLOG=$output/Run.log")
    $report = $null
    $reportVariable = $null
    switch ($name) {
        Ridge {
            $arguments += @('/Game/World/Validation/RidgeRoute03/L_RidgeRoute03Entry','-game',
                '-ProjectJVerifyWorldRoute',"-ProjectJRouteCapture=$output")
        }
        Navigation {
            $report = "$output/Navigation.json"
            $reportVariable = 'PROJECT_J_FIRST_NAV_REPORT'
            $arguments += "-ExecutePythonScript=$PSScriptRoot/Measure-FirstNavigationPIE.py"
        }
        Body {
            $report = "$output/BodyLOD.json"
            $reportVariable = 'PROJECT_J_BODY_LOD_REPORT'
            $arguments += @('-UseFixedTimeStep','-FPS=60',"-ExecutePythonScript=$PSScriptRoot/Validate-SpellbladeBodyLOD.py")
        }
    }
    ConvertTo-Json -InputObject $arguments | Set-Content -LiteralPath "$output/arguments.json" -Encoding utf8
    $variables = @{ PROJECT_J_BODY_LOD_UAF_MODE = [string]$UAFMode }
    if ($reportVariable) { $variables[$reportVariable] = $report }
    $process = Start-Process -FilePath $editor -WindowStyle Hidden -PassThru -Environment $variables -ArgumentList (
        ($arguments | ForEach-Object { '"' + $_ + '"' }) -join ' ')
    $null = $process.Handle
    Write-Output "Started $label PID=$($process.Id)"
    $process.WaitForExit()
    $passed = $process.ExitCode -eq 0
    if ($report) {
        $passed = $passed -and (Test-Path -LiteralPath $report) -and (Get-Content -LiteralPath $report -Raw | ConvertFrom-Json).passed
    } else {
        $passed = $passed -and (Select-String -LiteralPath "$output/Run.log" -SimpleMatch 'PROJECTJ_WORLD_ROUTE passed=1' -Quiet)
    }
    [ordered]@{passed=$passed; exitCode=$process.ExitCode; report=$report; userDirectory=$scratch.UserDirectory} |
        ConvertTo-Json | Set-Content -LiteralPath "$output/process.json" -Encoding utf8
    if (!$passed) { $failures += $name }
    Write-Output "$label passed=$passed $output"
}
if ($failures.Count) { throw "Local visual checks failed: $($failures -join ', '). See the run logs and reports." }
