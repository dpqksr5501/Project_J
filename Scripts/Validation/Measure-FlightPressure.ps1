#requires -Version 7.4
# A separate, unsaved PIE session. Poll only its own Editor PID, outside the game thread.
param(
    [Parameter(Mandatory)][ValidatePattern('^[a-zA-Z0-9_-]+$')][string]$RunName,
    [string]$UnrealEditor,
    [switch]$AnalyzeOnly,
    [ValidateSet('Baseline','ClimbTurnDive')][string]$Route='ClimbTurnDive',
    [ValidateRange(1,60)][int]$Cycles=1,
    [switch]$ValidationLogs,
    [switch]$SpeedClamp
)
$ErrorActionPreference='Stop'
if (!$AnalyzeOnly -and (Get-Process -Name UnrealBuildTool,dotnet,UnrealEditor*,LiveCoding*,MSBuild,ShaderCompileWorker -ErrorAction SilentlyContinue)) {
    throw 'An Unreal or build process is active.'
}
$root = (Resolve-Path "$PSScriptRoot/../..").Path.Replace('\','/')
$out = "$root/Saved/Validation/Continuation_20261014/$RunName"
if ($AnalyzeOnly) {
    $observations=@(Import-Csv -LiteralPath "$out/editor-memory.csv" | ForEach-Object {
        [pscustomobject]@{utc_ms=[long]$_.utc_ms; private_bytes=[long]$_.private_bytes; working_set_bytes=[long]$_.working_set_bytes}
    })
} else {
    if (!$UnrealEditor) { throw 'Supply -UnrealEditor for a new flight.' }
    New-Item -ItemType Directory -Path $out -ErrorAction Stop | Out-Null
    $arguments = @(
        "$root/Project_J.uproject", '-unattended', '-nosound', '-nop4', '-NoDDCCleanup', '-NoLiveCoding',
        '-RenderOffscreen', '-windowed', '-ResX=1280', '-ResY=720', '-nosplash',
        '-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False',
        "-UserDir=$out/User", "-ABSLOG=$out/Run.log", "-ProjectJFlightRun=$RunName",
        "-ProjectJFlightRoute=$Route", "-ProjectJFlightCycles=$Cycles", '-ProjectJFlightNoCapture',
        "-ExecutePythonScript=$root/Scripts/Validation/Measure-MainWorldFlight.py"
    )
    if ($ValidationLogs) {
        $arguments += '-LogCmds=LogGarbage Verbose'
    }
    if ($SpeedClamp) { $arguments += '-ProjectJFlightSpeedClamp' }
    $proc=Start-Process -FilePath $UnrealEditor -ArgumentList (($arguments | ForEach-Object { '"' + $_ + '"' }) -join ' ') -WindowStyle Hidden -PassThru
    $observations=[Collections.Generic.List[object]]::new()
    try {
        while (!$proc.WaitForExit(250)) {
            $proc.Refresh()
            try {
                $observations.Add([pscustomobject]@{utc_ms=[DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
                    private_bytes=$proc.PrivateMemorySize64; working_set_bytes=$proc.WorkingSet64})
            } catch { if (!$proc.HasExited) { throw } }
        }
        $observations | Export-Csv "$out/editor-memory.csv" -NoTypeInformation -Encoding utf8
        if ($proc.ExitCode -ne 0 -or !(Test-Path "$out/flight.json")) { throw "Missing successful Editor exit or flight report in $out" }
    } finally {
        $proc.WaitForExit()
        $proc.Dispose()
    }
}
$run = Get-Content -Raw -LiteralPath "$out/flight.json" | ConvertFrom-Json
if (!$run.passed -or $run.cycles -ne $Cycles -or $run.cycle_observations.Count -ne $Cycles -or $run.route -ne $Route -or $run.local_speed_clamp -ne [bool]$SpeedClamp -or
    $run.actual_mount_class -ne $run.mount_class -or $run.actual_world -notmatch '/UEDPIE_\d+_L_MainWorld\.' -or
    [long]$run.end_utc_ms -le [long]$run.start_utc_ms) { throw "Route or play-world verification failed in $out/flight.json" }
$active=@($observations | Where-Object { $_.utc_ms -ge $run.start_utc_ms -and $_.utc_ms -le $run.end_utc_ms })
if ($active.Count -lt 2) { throw 'Missing Editor memory observations during travel' }
$last=[long]$run.start_utc_ms
$gap=0L
foreach ($item in $active) {
    if ($item.utc_ms -le $last -and $last -ne $run.start_utc_ms) { throw 'Editor observation clock regressed' }
    $gap=[math]::Max($gap, [long]($item.utc_ms-$last))
    $last=$item.utc_ms
}
$gc=[Collections.Generic.List[double]]::new()
if ($ValidationLogs) {
    # Engine log uses UTC. Attribute only the reachability portion of in-flight collections.
    $markers=Select-String -LiteralPath "$out/Run.log" -Pattern '^\[(?<time>[\d.:\-]+)\]\[\s*\d+\]LogGarbage: GC Reachability Analysis total time: (?<ms>[\d.]+) ms'
    if (!$markers) { throw 'No GC validation log evidence in this session.' }
    foreach ($marker in $markers) {
        $groups=$marker.Matches[0].Groups
        $time=[DateTimeOffset]::ParseExact($groups['time'].Value,'yyyy.MM.dd-HH.mm.ss:fff',[cultureinfo]::InvariantCulture,[Globalization.DateTimeStyles]::AssumeUniversal).ToUnixTimeMilliseconds()
        if ($time -ge $run.start_utc_ms -and $time -le $run.end_utc_ms) {
            $gc.Add([double]::Parse($groups['ms'].Value,[cultureinfo]::InvariantCulture))
        }
    }
}
$measurement=[ordered]@{
    scope='Continuous PIE travel. Whole Editor sampled memory. In-flight GC reachability only. Detailed PSO validation unavailable in Editor.'
    cycles=$Cycles; passes=$run.cycle_observations
    psoPrecaching=$run.pso_precaching; psoValidation='UnavailableInEditor'
    diagnosticsRequested=[bool]$ValidationLogs
    reachabilitySamplesMs=$(if ($ValidationLogs) { ,$gc.ToArray() })
    partitionObservations=$run.partition_observations
    route=$run.route; speedClamp=[bool]$SpeedClamp; samples=$active.Count
    maxSampleGapMs=[math]::Max($gap,[long]($run.end_utc_ms-$last))
    privateStart=$active[0].private_bytes; privateEnd=$active[-1].private_bytes
    privatePeak=($active|Measure-Object private_bytes -Maximum).Maximum
    workingSetPeak=($active|Measure-Object working_set_bytes -Maximum).Maximum
    partitionIncomplete=$run.incomplete_samples; partitionFinal=$run.last_partition_complete
    flightHash=(Get-FileHash "$out/flight.json").Hash; memoryHash=(Get-FileHash "$out/editor-memory.csv").Hash
}
if (!$AnalyzeOnly) { $measurement | ConvertTo-Json -Depth 6 | Set-Content "$out/route-pressure.json" -Encoding utf8 }
$measurement | ConvertTo-Json -Depth 6
if (!$run.last_partition_complete) { throw 'The last observed partition state was incomplete.' }
