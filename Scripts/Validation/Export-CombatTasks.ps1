param(
    [Parameter(Mandatory=$true)][string]$RunRoot,
    [switch]$WorkerWaitsOnly,
    [string]$EngineRoot='C:/Program Files/Epic Games/UE_5.9'
)
$ErrorActionPreference='Stop'
if (Get-Process UnrealEditor*,UnrealBuildTool,dotnet,LiveCoding*,MSBuild,ShaderCompileWorker,UnrealInsights -ErrorAction SilentlyContinue) {
    throw 'Wait for Unreal and build processes to finish.'
}
$root=(Resolve-Path -LiteralPath $RunRoot).Path.Replace('\','/')
$trace="$root/Client1.utrace"
$export="$root/CombatInsights"
$manifest=Get-Content -Raw -LiteralPath "$root/manifest.json" | ConvertFrom-Json
if (!$manifest.renderedTaskTrace -or !(Test-Path -LiteralPath $trace -PathType Leaf)) { throw 'Expected a short combat trace.' }
$before=(Get-FileHash -LiteralPath $trace -Algorithm SHA256).Hash
$fileStem='Insights'
if ($WorkerWaitsOnly) {
    $fileStem='WorkerWaits'
    $hashes=Get-Content -Raw -LiteralPath "$export/Hashes.json" | ConvertFrom-Json
    if ($before -ne ($hashes | Where-Object { (Split-Path -Leaf $_.Path) -eq 'Client1.utrace' }).Hash) {
        throw 'Expected the original verified combat trace.'
    }
    foreach ($file in @('WorkerWaits.csv','WorkerWaits.rsp','WorkerWaits.log','WorkerWaits.json')) {
        if (Test-Path -LiteralPath "$export/$file") { throw 'Keep previous exports.' }
    }
    ('TimingInsights.ExportTimingEvents "{0}/WorkerWaits.csv" -threads="*Worker*" -timers="ParallelFor.Wait,Tasks::Wait,WaitForTasks,WaitUntilTasksComplete,FTaskBase::WaitImpl_StateChangeEvent_WaitFor,SyncPoint_Wait,GPUBound_WaitingForGPUForOcclusionQueries_SeeGPUTrack,RHIGetRenderQueryResult_GPU_Wait" -columns="ThreadId,TimerName,StartTime,EndTime,Depth"' -f $export) |
        Set-Content -LiteralPath "$export/WorkerWaits.rsp" -Encoding utf8
    $response="$export/WorkerWaits.rsp"
} else {
    if ((Test-Path -LiteralPath $export) -or (Test-Path -LiteralPath "$root/CombatTasks.tsv")) { throw 'Keep previous exports.' }
    New-Item -ItemType Directory -Path $export | Out-Null
    @(
        ('TimingInsights.ExportThreads "{0}/Threads.csv"' -f $export),
        ('TimingInsights.ExportTimerStatistics "{0}/Timers.csv"' -f $export),
        ('TimingInsights.ExportTimingEvents "{0}/Lanes.csv" -threads="GameThread,RenderThread*,RHIThread*" -columns="ThreadId,TimerName,StartTime,EndTime,Depth"' -f $export)
        if ($manifest.renderedGpuTrace) {
            ('TimingInsights.ExportTimingEvents "{0}/Graphics.csv" -threads="GPU*-Graphics*" -timers="BeginOcclusionTests,ViewOcclusionTests" -columns="ThreadId,TimerName,StartTime,EndTime,Depth"' -f $export)
        }
    ) | Set-Content -LiteralPath "$export/Export.rsp" -Encoding utf8
    $response="$export/Export.rsp"
}
$arguments=@("-OpenTraceFile=$trace",'-AutoQuit','-NoUI','-unattended',"-ExecOnAnalysisCompleteCmd=@=$response","-ABSLOG=$export/$fileStem.log")
$quoted=@($arguments | ForEach-Object {if($_ -match '^([^=]+)=(.*)$'){$Matches[1]+'="'+$Matches[2]+'"'}else{$_}}) -join ' '
$process=Start-Process -FilePath "$EngineRoot/Engine/Binaries/Win64/UnrealInsights.exe" -ArgumentList $quoted -WindowStyle Hidden -Wait -PassThru
if ($process.ExitCode) { throw "Insights export failed $($process.ExitCode)" }
if ($WorkerWaitsOnly) {
    $csv="$export/WorkerWaits.csv"
    if ((Get-Item -LiteralPath $csv).Length -lt 100) { throw 'No worker wait events' }
    $after=Get-FileHash -LiteralPath @($trace,$csv) -Algorithm SHA256 | Select-Object Path,Hash
    if ($after[0].Hash -ne $before) { throw 'Trace changed during export.' }
    $after | ConvertTo-Json | Set-Content -LiteralPath "$export/WorkerWaits.json" -Encoding utf8
    Get-Item -LiteralPath $csv | Select-Object Name,Length
    return
}
. "$PSScriptRoot/EditorFixtureHost.ps1"
$project=(Resolve-Path -LiteralPath "$PSScriptRoot/../../Project_J.uproject").Path
$argsUE=@($project,'-run=ProjectJCrowdTrace',"-RunRoot=$root",'-NullRHI','-unattended','-nosound','-NoLiveCoding','-nop4','-nosplash',"-abslog=$export/TaskExport.log")+(Get-ProjectJFixtureHost -Mode Automation).Arguments
$process=Start-Process -FilePath "$EngineRoot/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" -ArgumentList (($argsUE | ForEach-Object { '"'+$_+'"' }) -join ' ') -PassThru -WindowStyle Hidden -Wait
if ($process.ExitCode) { throw "Task graph export failed $($process.ExitCode)" }
$files=@($trace,"$root/CombatTasks.tsv","$export/Threads.csv","$export/Timers.csv","$export/Lanes.csv")
if ($manifest.renderedGpuTrace) { $files+="$export/Graphics.csv" }
foreach ($file in $files) { if ((Get-Item -LiteralPath $file).Length -lt 100) {throw "Incomplete export $file"} }
$hashes=@(Get-FileHash -LiteralPath $files -Algorithm SHA256 | Select-Object Path,Hash)
if ($hashes[0].Hash -ne $before) { throw 'Trace changed during export.' }
$hashes | ConvertTo-Json | Set-Content -LiteralPath "$export/Hashes.json" -Encoding utf8
Get-Item -LiteralPath $files | Select-Object Name,Length
