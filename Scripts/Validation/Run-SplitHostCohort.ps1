#requires -Version 7.4
param(
    [Parameter(Mandatory)][ValidateSet('Server', 'Generator', 'Verify', 'LocalSmoke')][string]$Role,
    [Parameter(Mandatory)][ValidatePattern('^[A-Za-z0-9_-]{1,64}$')][string]$RunName,
    [Parameter(Mandatory)][ValidateRange(1,256)][int]$Clients,
    [string]$LocalAddress,
    [string]$PeerAddress,
    [ValidateRange(1025,65535)][int]$Port = 17976,
    [ValidateRange(1,256)][int]$CloseBatchSize = 8,
    [ValidateRange(2,64)][int]$HeadlessCoreLimit,
    [ValidateRange(0,65536)][int]$MemoryReserveMiB = 4096,
    [ValidateRange(1,1000)][double]$MaxBurstTickIntervalP95Ms,
    [ValidateRange(1,1000000000)][int]$MaxBurstOutBytesPerSecondPerClient,
    [ValidateRange(1,1000000000)][int]$MaxConnectionPeakBps,
    [switch]$RequireSeparateHosts,
    [ValidatePattern('^[A-Za-z0-9_-]{1,64}$')][string[]]$AdditionalRuns,
    [ValidateRange(1,255)][int]$VerifyCrowdCap,
    [switch]$LegacyReplication,
    [switch]$UsePerfThreads,
    [switch]$DefaultServerTimer,
    [switch]$ThinClient,
    [switch]$ServerTrace,
    [string]$GeneratorReportDirectory,
    [string]$UnrealEditor = 'C:/Program Files/Epic Games/UE_5.9/Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$report = Join-Path $root "Saved/Validation/Continuation_20261014/${RunName}_SplitHost"
if ($AdditionalRuns -and ($Role -ne 'Verify' -or $GeneratorReportDirectory)) {
    throw 'Verify repeated runs with the Server and Generator directories together under each run.'
}
if ($RequireSeparateHosts -and $Role -ne 'Verify') { throw 'Host separation is checked during Verify.' }
if (($MaxBurstTickIntervalP95Ms -or $MaxBurstOutBytesPerSecondPerClient -or $MaxConnectionPeakBps) -and $Role -in @('Server','Generator')) {
    throw 'Apply burst budgets to Verify or LocalSmoke. A single role cannot certify the combined run.'
}
$failurePattern = 'COHORT_FINISHED passed=0|COHORT_MEMORY_STOP|COHORT_CAPACITY_REJECTED|COHORT_BOSS_AIM_TIMEOUT|LogProjectJLoopbackCohort: Error:|Fatal error:|Assertion failed:|Ensure condition failed:'
if ($VerifyCrowdCap -and ($LegacyReplication -or $Role -eq 'Generator' -or $VerifyCrowdCap -ge ($Clients - 1))) {
    throw 'VerifyCrowdCap requires Iris, the server or verifier role, and more remote peers than the cap.'
}

function Test-PrivateAddress([string]$Address) {
    $parsed = $null
    return [Net.IPAddress]::TryParse($Address, [ref]$parsed) -and $parsed.AddressFamily -eq 'InterNetwork' -and
        $parsed.ToString() -ceq $Address -and ($Address -eq '127.0.0.1' -or
            $Address -match '^(10\.|172\.(1[6-9]|2\d|3[01])\.|192\.168\.)')
}

function Read-Marker([string]$Log, [string]$Pattern) {
    return Select-String -LiteralPath $Log -Pattern $Pattern | Select-Object -Last 1
}

function Measure-Percentiles([double[]]$Values) {
    if (!$Values.Length) { return $null }
    [Array]::Sort($Values)
    return [ordered]@{
        samples = $Values.Length
        p95 = $Values[[int][Math]::Ceiling($Values.Length * 0.95) - 1]
        p99 = $Values[[int][Math]::Ceiling($Values.Length * 0.99) - 1]
        max = $Values[-1]
    }
}

function Get-CohortRuntimeSha {
    # Follow the editor's module manifests. Ignore unrelated DebugGame and backup DLLs.
    $rows = foreach ($prefix in @('', 'Plugins/Mover/', 'Plugins/NetworkPrediction/')) {
        $bin = Join-Path $root "${prefix}Binaries/Win64"
        $manifest = Get-Content -LiteralPath "$bin/UnrealEditor.modules" -Raw | ConvertFrom-Json
        if (!$manifest.BuildId -or !$manifest.Modules) { throw "Missing editor modules in $bin" }
        "$prefix=$($manifest.BuildId)"
        foreach ($module in ($manifest.Modules.PSObject.Properties | Sort-Object Name)) {
            $dll = [string]$module.Value
            if ($dll -notmatch '^[\w.-]+\.dll$') { throw "Unexpected editor module name: $dll" }
            "$prefix$dll=$((Get-FileHash -LiteralPath "$bin/$dll" -Algorithm SHA256).Hash)"
        }
    }
    foreach ($relative in @('Scripts/Validation/Run-SplitHostCohort.ps1', 'Scripts/Validation/Start-LoopbackCohort.py', 'Config/DedicatedServerEngine.ini', 'Config/DefaultEngine.ini')) {
        $rows += "$relative=$((Get-FileHash -LiteralPath "$root/$relative" -Algorithm SHA256).Hash)"
    }
    return [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($rows -join "`n")))
}

function Test-CohortRows($Ticks, $Strikes) {
    # Import-Csv silently casts empty fields to zero. Check the native formats before arithmetic.
    if (!$Ticks.Count -or !$Strikes.Count) { return $false }
    $previous = -1.0
    $phases = @('Idle','Burst','Drain','Verify','Close')
    $phase = -1
    foreach ($row in $Ticks) {
        if ($phase -lt 0 -or $row.phase -cne $phases[$phase]) { ++$phase }
        if ($phase -ge $phases.Count -or $row.phase -cne $phases[$phase] -or
            $row.seconds -cnotmatch '^\d{1,6}\.\d{6}$' -or [double]$row.seconds -lt $previous -or
            $row.tick_interval_ms -cnotmatch '^\d{1,9}\.\d{6}$' -or $row.world_tick_ms -cnotmatch '^\d{1,9}\.\d{6}$' -or
            $row.engine_idle_ms -cnotmatch '^\d{1,9}\.\d{6}$' -or $row.engine_idle_overshoot_ms -cnotmatch '^-?\d{1,9}\.\d{6}$' -or
            $row.in_bytes -cnotmatch '^\d{1,10}$' -or $row.out_bytes -cnotmatch '^\d{1,10}$' -or
            $row.strikes -cnotmatch '^\d{1,3}$' -or $row.closed -cnotmatch '^\d{1,3}$' -or
            [long]$row.in_bytes -gt [uint32]::MaxValue -or [long]$row.out_bytes -gt [uint32]::MaxValue) { return $false }
        # BeginMeasuredTick writes seconds to six places and intervals to six places in ms.
        $interval = [double]$row.tick_interval_ms
        if ($previous -lt 0) {
            if ($interval -ne 0) { return $false }
        } elseif ($interval -le 0 -or [Math]::Abs(1000 * ([double]$row.seconds - $previous) - $interval) -gt 0.001001) {
            return $false
        }
        $previous = [double]$row.seconds
    }
    if ($phase -ne ($phases.Count - 1)) { return $false }
    foreach ($row in $Strikes) {
        if ($row.phase -cne 'Burst' -or $row.round_trip_ms -cnotmatch '^\d{1,9}\.\d{6}$' -or
            $null -eq $row.damage_replication_ms -or $row.damage_replication_ms -cne '') { return $false }
        # The fixture writes -1 for both segments if its hit-window telemetry is unavailable.
        if ($row.attack_to_hit_window_ms -ceq '-1.000000' -and $row.server_authority_hit_ms -ceq '-1.000000') { continue }
        if ($row.attack_to_hit_window_ms -cnotmatch '^\d{1,9}\.\d{6}$' -or $row.server_authority_hit_ms -cnotmatch '^\d{1,9}\.\d{6}$' -or
            [Math]::Abs([double]$row.round_trip_ms - [double]$row.attack_to_hit_window_ms - [double]$row.server_authority_hit_ms) -gt 0.000002) { return $false }
    }
    return $true
}

function Get-CohortConnections([string]$Log, $Metadata, $StartMarker, $EndMarker, $AimMarker) {
    # IpConnection names are local to one process. Match the same native
    # socket and net driver at both ends of each role's lifetime only.
    $isServer = $Metadata.role -ceq 'Server'
    $events = if ($isServer) { 'AddClientConnection:|UNetDriver::RemoveClientConnection |Join request:' }
        else { 'UPendingNetGame::SendInitialJoin:|UNetConnection::Close:' }
    $entries = @(Select-String -LiteralPath $Log -Pattern "LogNet: ($events)")
    $opened = @{}
    $retired = @{}
    $uniquePeers = @{}
    $serverDriver = $null
    $joins = 0
    $issues = [Collections.Generic.HashSet[string]]::new()
    foreach ($entry in $entries) {
        $event = $entry.Matches[0].Groups[1].Value
        $line = $entry.Line
        if ($entry.LineNumber -le $StartMarker.LineNumber -or $entry.LineNumber -ge $EndMarker.LineNumber) {
            [void]$issues.Add('OutsideRun')
        }
        if ($event -eq 'Join request:') {
            if ($line -cnotmatch '\?CohortRunId=([\w-]+)(?:\?|\s|$)' -or $Matches[1] -cne $RunName -or
                $entry.LineNumber -ge $AimMarker.LineNumber) { [void]$issues.Add('UnexpectedJoin') }
            ++$joins
            continue
        }
        $opening = $event -in @('AddClientConnection:', 'UPendingNetGame::SendInitialJoin:')
        if ($isServer -and ($opening -ne ($entry.LineNumber -lt $AimMarker.LineNumber))) {
            [void]$issues.Add('ParticipantChangedDuringCombat')
        }
        if ($line -cnotmatch '\[UNetConnection\] RemoteAddr: ([\d.]+):(\d{1,5}), Name: (IpConnection_\d+), Driver: Name:\w+ Def:GameNetDriver (Project_JIpNetDriver_\d+), IsServer: (YES|NO), PC: (\w+), Owner: (\w+),') {
            [void]$issues.Add('MalformedConnection')
            continue
        }
        $port = [int]$Matches[2]
        $id = $Matches[3]
        $driver = $Matches[4]
        $controller = $Matches[6]
        if ($Matches[1] -cne $Metadata.peerAddress -or $port -lt 1 -or $port -gt 65535 -or
            (!$isServer -and $port -ne $Metadata.port) -or ($Matches[5] -ceq 'YES') -ne $isServer) {
            [void]$issues.Add('PeerMismatch')
        }
        if ($isServer) {
            $serverDriver ??= $driver
            if ($serverDriver -cne $driver) { [void]$issues.Add('ServerDriverChanged') }
        }
        $key = "$driver/$port"
        if ($opening) {
            if ($opened.ContainsKey($id) -or $uniquePeers.ContainsKey($key)) { [void]$issues.Add('DuplicateConnection') }
            $opened[$id] = $key
            $uniquePeers[$key] = $true
        } else {
            if ($opened.Count -lt $Clients) { [void]$issues.Add('EarlyClose') }
            if ($opened[$id] -cne $key -or $retired.ContainsKey($id)) { [void]$issues.Add('UnmatchedClose') }
            if ($controller -cne $Matches[7] -or $controller -cnotmatch '^Project_JCohortController_\d+$') {
                [void]$issues.Add('InvalidOwner')
            }
            $retired[$id] = $controller
        }
    }
    if ($opened.Count -ne $Clients -or $retired.Count -ne $Clients) { [void]$issues.Add('MissingConnection') }
    if ($isServer -and ($joins -ne $Clients -or @($retired.Values | Sort-Object -Unique).Count -ne $Clients)) {
        [void]$issues.Add('ParticipantMismatch')
    }
    [ordered]@{
        verified = !$issues.Count; opened = $opened.Count; retired = $retired.Count
        joins = if ($isServer) { $joins }; issues = @($issues | Sort-Object)
    }
}

function Get-CohortVerification([string]$ServerDir, [string]$GeneratorDir) {
    $server = Get-Content -LiteralPath "$ServerDir/role.json" -Raw | ConvertFrom-Json
    $generator = Get-Content -LiteralPath "$GeneratorDir/role.json" -Raw | ConvertFrom-Json
    $serverLog = Join-Path $ServerDir 'Server.log'
    $generatorLog = Join-Path $GeneratorDir 'Generator.log'
    $runtimeComparable = $server.runtimeSha -cmatch '^[A-F0-9]{64}$' -and $server.runtimeSha -ceq $generator.runtimeSha
    $legacyEvidence = !$server.PSObject.Properties['runtimeSha'] -and !$generator.PSObject.Properties['runtimeSha']
    $mismatchedHashes = @('fixtureSha', 'editorSha', 'arenaSha', 'configSha') | Where-Object {
        $server.$_ -cnotmatch '^[A-F0-9]{64}$' -or $server.$_ -cne $generator.$_
    }
    $boundServer = Read-Marker $serverLog ('COHORT_SPLIT_HOST role=server local={0} peer={1} run={2}\s*$' -f
        [regex]::Escape($server.localAddress), [regex]::Escape($server.peerAddress), [regex]::Escape($RunName))
    $boundGenerator = Read-Marker $generatorLog ('COHORT_SPLIT_HOST role=generator local={0} peer={1} run={2}\s*$' -f
        [regex]::Escape($generator.localAddress), [regex]::Escape($generator.peerAddress), [regex]::Escape($RunName))
    $matchedRoles = $server.role -ceq 'Server' -and $generator.role -ceq 'Generator' -and
        $server.run -ceq $RunName -and $generator.run -ceq $RunName -and $server.requested -eq $Clients -and $generator.requested -eq $Clients -and
        $server.port -eq $generator.port -and $server.localAddress -eq $generator.peerAddress -and $server.peerAddress -eq $generator.localAddress -and
        $server.replication -ceq $generator.replication -and !$mismatchedHashes -and ($runtimeComparable -or $legacyEvidence) -and
        $boundServer -and $boundGenerator
    $finished = Read-Marker $serverLog 'COHORT_FINISHED passed=1 peak=(\d+) strikes=(\d+) clients=(\d+)\s*$'
    $capacity = Read-Marker $serverLog "COHORT_READY count=$Clients capacity=(\d+)\s*$"
    $failure = Select-String -LiteralPath $serverLog,$generatorLog -Pattern $failurePattern -Quiet
    $closures = @(Select-String -LiteralPath $serverLog -Pattern 'COHORT_CLOSED confirmed=(\d+) released=(\d+) closed=(\d+) batch=(\d+)\s*$')
    $closed = if ($closures.Count -eq 1) { $closures[0] }
    $measured = Read-Marker $serverLog 'COHORT_MEASURED accepted=(\d+) expected=(\d+) violations=(\d+) net_tick_rate=(\d+) samples=(\d+) boss_health=(-?\d+)\s*$'
    $ready = Read-Marker $serverLog "COHORT_BOSS pawns=$Clients ready=$Clients owner_only_peers=0 confirmed_damage=(\d+\.\d{3})\s*$"
    $aim = Read-Marker $serverLog "COHORT_BOSS_AIM accepted=$Clients expected=$Clients\s*$"
    $arena = Read-Marker $serverLog 'COHORT_FIELD_ARENA encounter=Sandbox_FieldBoss_01(\s|$)'
    $generatorFinished = Read-Marker $generatorLog "COHORT_FINISHED passed=1 peak=0 strikes=0 clients=$Clients\s*$"
    $serverConnections = Get-CohortConnections $serverLog $server $capacity $closed $aim
    $generatorConnections = Get-CohortConnections $generatorLog $generator $boundGenerator $generatorFinished $null
    $connectionsVerified = $serverConnections.verified -and $generatorConnections.verified
    # PollMeasuredRelease checks the replicated final health before sending
    # its receipt. The server rejects duplicate receipts and early logouts.
    $receiptsMatch = $closed -and $measured -and $finished -and $generatorFinished -and
        $measured.LineNumber -lt $closed.LineNumber -and $closed.LineNumber -lt $finished.LineNumber -and
        $measured.Matches[0].Groups[3].Value -eq '0' -and
        [int]$closed.Matches[0].Groups[1].Value -eq $Clients -and
        [int]$closed.Matches[0].Groups[2].Value -eq $Clients -and
        [int]$closed.Matches[0].Groups[3].Value -eq $Clients
    $iris = [bool](Read-Marker $serverLog 'LogIris: Display: Iris ReplicationSystem\[\d+\].* is created')
    $replication = if ($iris) { 'Iris' } else { 'Generic' }
    $rateRows = @(Select-String -LiteralPath $serverLog -Pattern "COHORT_BURST_RATES connections=$Clients windows=(\d+) longest_ms=(\d+\.\d+) p95_peak_Bps=(\d+) max_peak_Bps=(\d+)\s*$")
    $rates = if ($rateRows.Count -eq 1) {
        $g = $rateRows[0].Matches[0].Groups
        [ordered]@{ windows = [int]$g[1].Value; longestMs = [double]$g[2].Value
            p95PeakBytesPerSecond = [long]$g[3].Value; maxPeakBytesPerSecond = [long]$g[4].Value }
    }
    $parents = @(Select-String -LiteralPath $serverLog -Pattern "COHORT_PARENTS unique=$Clients highest=(\d+) slots=(\d+)\s*$")
    if ($iris -and $Clients -gt 127) {
        $limits = @(Select-String -LiteralPath $serverLog -Pattern 'COHORT_LIMITS slots=(\d+) players=(\d+) sockets=(\d+)\s*$')
        $connectionsVerified = $connectionsVerified -and $limits.Count -eq 1 -and
            [int]$limits[0].Matches[0].Groups[1].Value -eq 288 -and
            [int]$limits[0].Matches[0].Groups[2].Value -eq $Clients -and
            [int]$limits[0].Matches[0].Groups[3].Value -eq ($Clients + 31) -and
            $capacity -and [int]$capacity.Matches[0].Groups[1].Value -eq $Clients -and $parents.Count -eq 1 -and
            [int]$parents[0].Matches[0].Groups[2].Value -eq 288 -and
            [int]$parents[0].Matches[0].Groups[1].Value -ge $Clients -and [int]$parents[0].Matches[0].Groups[1].Value -lt 288
    }
    $requestedCrowdCap = [int]$server.requestedCrowdCap
    $crowdSnapshot = $null
    $crowdVerified = !$requestedCrowdCap
    if ($requestedCrowdCap) {
        $crowdMarker = Read-Marker $serverLog 'COHORT_SPLIT_CROWD ccu=(\d+) tracked=(\d+) effective_cap=(\d+) allowed=(\d+) culled=(\d+)\s*$'
        if ($crowdMarker) {
            $c = $crowdMarker.Matches[0].Groups
            $crowdSnapshot = [ordered]@{ ccu = [int]$c[1].Value; trackedObjects = [int]$c[2].Value; effectiveCap = [int]$c[3].Value
                allowedPairs = [long]$c[4].Value; culledPairs = [long]$c[5].Value }
            # SpawnBossParticipant groups consecutive slots in pairs. Every
            # viewer has self and boss. Only the last odd slot has no peer.
            $odd = $Clients % 2
            $cap = $crowdSnapshot.effectiveCap
            $expectedAllowed = ($Clients - $odd) * [Math]::Min($Clients + 1, $cap + 3) +
                $odd * [Math]::Min($Clients + 1, $cap + 2)
            # Mirror GetEffectiveCrowdCap. Below its floor all three tiers
            # are compatible with one sample, so never infer a transition.
            $scales = [ordered]@{ Green = 1.0; Yellow = 0.70; Red = 0.45 }
            $crowdSnapshot.compatibleTiers = @(foreach ($tier in $scales.Keys) {
                $scaled = [single]($requestedCrowdCap * [single]$scales[$tier])
                $rounded = [int][Math]::Round([double]$scaled, [MidpointRounding]::AwayFromZero)
                if ($cap -eq [Math]::Max([Math]::Min(16, $requestedCrowdCap), $rounded)) { $tier }
            })
            $crowdSnapshot.expectedAllowedPairs = $expectedAllowed
            $crowdSnapshot.expectedTotalPairs = $Clients * ($Clients + 1)
            $crowdVerified = $iris -and $crowdSnapshot.ccu -eq $Clients -and $crowdSnapshot.trackedObjects -eq ($Clients + 1) -and
                $requestedCrowdCap -gt 0 -and $requestedCrowdCap -lt ($Clients - 1) -and $crowdSnapshot.compatibleTiers.Count -gt 0 -and
                $crowdSnapshot.allowedPairs -eq $expectedAllowed -and $crowdSnapshot.culledPairs -gt 0 -and
                ($crowdSnapshot.allowedPairs + $crowdSnapshot.culledPairs) -eq $crowdSnapshot.expectedTotalPairs
        }
    }
    if ($VerifyCrowdCap -and $VerifyCrowdCap -ne $requestedCrowdCap) { $crowdVerified = $false }
    $metricsVerified = $false
    $trafficObserved = $false
    $burst = $null
    $ticksPath = Join-Path $ServerDir 'combat-ticks.csv'
    $strikesPath = Join-Path $ServerDir 'combat-strikes.csv'
    $evidence = [ordered]@{}
    foreach ($file in @($serverLog, $generatorLog, $ticksPath, $strikesPath)) {
        if (Test-Path -LiteralPath $file -PathType Leaf) { $evidence[[IO.Path]::GetFileName($file)] = (Get-FileHash -LiteralPath $file).Hash }
    }
    $artifactMatch = $legacyEvidence -or ($evidence.Count -eq 4 -and
        $server.logSha -ceq $evidence['Server.log'] -and $generator.logSha -ceq $evidence['Generator.log'] -and
        $server.ticksSha -ceq $evidence['combat-ticks.csv'] -and $server.strikesSha -ceq $evidence['combat-strikes.csv'])
    $rowsValid = $false
    if ($measured -and $closed -and $evidence.Count -eq 4) {
        $ticks = @(Import-Csv -LiteralPath $ticksPath)
        $strikes = @(Import-Csv -LiteralPath $strikesPath)
        $rowsValid = Test-CohortRows $ticks $strikes
    }
    if ($rowsValid) {
        $burstTicks = @($ticks | Where-Object phase -CEQ Burst)
        $activeTicks = @($burstTicks | Where-Object { [int]$_.strikes -gt 0 })
        $reportedClosed = ($ticks | Where-Object phase -CEQ Close | Measure-Object -Property closed -Sum).Sum
        $closure = $closed.Matches[0].Groups
        $metrics = $measured.Matches[0].Groups
        $metricsVerified = $receiptsMatch -and $ticks.Count -eq [int]$metrics[5].Value -and $strikes.Count -eq $Clients -and
            $metrics[1].Value -eq $Clients -and $metrics[2].Value -eq $Clients -and
            ($burstTicks | Measure-Object -Property strikes -Sum).Sum -eq $Clients -and $reportedClosed -eq $Clients -and
            ($ticks | Measure-Object -Property strikes -Sum).Sum -eq $Clients -and ($ticks | Measure-Object -Property closed -Sum).Sum -eq $Clients
        $durationMs = [decimal]0
        foreach ($tick in $burstTicks) { $durationMs += [decimal]$tick.tick_interval_ms }
        $inBytes = ($burstTicks | Measure-Object -Property in_bytes -Sum).Sum
        $outBytes = ($burstTicks | Measure-Object -Property out_bytes -Sum).Sum
        $trafficObserved = $durationMs -gt 0 -and $inBytes -gt 0 -and $outBytes -gt 0
        $metricsVerified = $metricsVerified -and $trafficObserved -and
            [int]$closure[4].Value -eq [Math]::Min($Clients, [int]$server.closeBatchSize)
        $burst = [ordered]@{
            netTickRate = [int]$metrics[4].Value
            durationMs = [Math]::Round($durationMs, 3)
            inBytes = $inBytes
            outBytes = $outBytes
            outBytesPerSecondPerClient = if ($trafficObserved) { [double](1000 * [decimal]$outBytes / $durationMs / $Clients) }
            tickIntervalMs = Measure-Percentiles @($burstTicks | ForEach-Object { [double]$_.tick_interval_ms })
            worldTickMs = Measure-Percentiles @($burstTicks | ForEach-Object { [double]$_.world_tick_ms })
            engineIdleMs = Measure-Percentiles @($burstTicks | ForEach-Object { [double]$_.engine_idle_ms })
            engineIdleOvershootMs = Measure-Percentiles @($burstTicks | ForEach-Object { [double]$_.engine_idle_overshoot_ms })
            serverTimerRequestHonored = [bool](Read-Marker $serverLog 'Dedicated server timer resolution requests enabled\s*$')
            strikeTickMs = Measure-Percentiles @($activeTicks | ForEach-Object { [double]$_.world_tick_ms })
            serverDispatchToConfirmedHitMs = Measure-Percentiles @($strikes | ForEach-Object { [double]$_.round_trip_ms })
            serverDispatchToServerHitWindowMs = Measure-Percentiles @($strikes | Where-Object { [double]$_.attack_to_hit_window_ms -ge 0 } | ForEach-Object { [double]$_.attack_to_hit_window_ms })
            serverHitWindowToConfirmedHitMs = Measure-Percentiles @($strikes | Where-Object { [double]$_.server_authority_hit_ms -ge 0 } | ForEach-Object { [double]$_.server_authority_hit_ms })
            damageReplicationMs = $null
        }
    }
    $passed = $matchedRoles -and $artifactMatch -and !$failure -and $capacity -and [int]$capacity.Matches[0].Groups[1].Value -ge $Clients -and
        $server.passed -is [bool] -and $server.passed -and $generator.passed -is [bool] -and $generator.passed -and
        $server.processExit -eq 0 -and $generator.processExit -eq 0 -and
        $finished -and $finished.Matches[0].Groups[3].Value -eq '0' -and $generatorFinished -and
        $ready -and [double]$ready.Matches[0].Groups[1].Value -gt 0 -and $aim -and
        $arena -and $replication -ceq $server.replication -and $metricsVerified -and $crowdVerified -and
        (($legacyEvidence -and (!$iris -or $Clients -le 127)) -or $connectionsVerified) -and
        [int]$finished.Matches[0].Groups[1].Value -eq $Clients -and [int]$finished.Matches[0].Groups[2].Value -eq $Clients
    # Keep the fixture outcome separate from optional capacity budgets.
    $healthCohortVerified = $passed -and $runtimeComparable -and $connectionsVerified
    if ($MaxBurstTickIntervalP95Ms) {
        $tickWithinBudget = $null -ne $burst.tickIntervalMs -and $burst.tickIntervalMs.p95 -le $MaxBurstTickIntervalP95Ms
        $passed = $passed -and $tickWithinBudget
    }
    $distinctMachines = $server.machine -and $generator.machine -and $server.machine -ine $generator.machine
    if ($MaxBurstOutBytesPerSecondPerClient) {
        $sendWithinBudget = $trafficObserved -and
            (1000 * [decimal]$outBytes) -le ($durationMs * $Clients * $MaxBurstOutBytesPerSecondPerClient)
        $passed = $passed -and $sendWithinBudget
    }
    if ($MaxConnectionPeakBps) {
        $peakWithinBudget = $null -ne $rates -and $rates.windows -ge 4 -and
            $rates.longestMs -ge 1000 -and $rates.longestMs -le 1250 -and
            $rates.p95PeakBytesPerSecond -gt 0 -and $rates.p95PeakBytesPerSecond -le $rates.maxPeakBytesPerSecond -and
            $rates.maxPeakBytesPerSecond -le $MaxConnectionPeakBps
        $passed = $passed -and $peakWithinBudget
    }
    if ($RequireSeparateHosts) {
        $passed = $passed -and $distinctMachines -and $runtimeComparable -and $artifactMatch -and
            (Test-PrivateAddress $server.localAddress) -and (Test-PrivateAddress $generator.localAddress) -and
            $server.localAddress -ne $generator.localAddress -and '127.0.0.1' -notin @($server.localAddress,$generator.localAddress)
    }
    [ordered]@{
        runtimeComparable = [bool]$runtimeComparable; artifactHashes = $evidence
        artifactHashesVerified = if (!$legacyEvidence) { [bool]$artifactMatch }
        failureMarker = [bool]$failure
        connectionEvidence = [ordered]@{
            verified = $connectionsVerified; required = !$legacyEvidence -or ($iris -and $Clients -gt 127)
            server = $serverConnections; generator = $generatorConnections
            finalBossHealthAcknowledgements = if ($closed) { [int]$closed.Matches[0].Groups[1].Value }
            finalHealthCohortVerified = $healthCohortVerified
            scope = 'Final boss health is acknowledged once per participant by the fixture. Logs contain totals and process-local connection lifetimes only. Individual hit delivery and cross-host ID mappings are unavailable.'
        }
        incomingCapacity = if ($capacity) { [int]$capacity.Matches[0].Groups[1].Value }
        rowsValid = $rowsValid; burstTrafficObserved = $trafficObserved; separateMachines = $distinctMachines
        topology = if ($server.localAddress -eq '127.0.0.1') { 'Loopback' }
            elseif ($distinctMachines -and $server.localAddress -ne $generator.localAddress) { 'DistinctHostNamesAndAddresses' }
            else { 'UnconfirmedHostSeparation' }
        passed = [bool]$passed; matchedRoles = [bool]$matchedRoles; metricsVerified = [bool]$metricsVerified
        scope = 'Dev-only field arena with the authored boss class, one measured client-owned melee attack per participant'
        clock = 'Server-only monotonic timing. Dispatch time includes client transport and ability playback. Cross-host one-way replication delay is unmeasured.'
        requested = $Clients; replication = $replication; arenaSpawnVerified = [bool]$arena
        highestParentId = if ($parents.Count -eq 1) { [int]$parents[0].Matches[0].Groups[1].Value }
        irisSlots = if ($parents.Count -eq 1) { [int]$parents[0].Matches[0].Groups[2].Value }
        requestedCrowdCap = if ($requestedCrowdCap) { $requestedCrowdCap } else { $null }
        observedCrowdMetrics = $crowdSnapshot
        crowdCapVerified = if ($requestedCrowdCap -or $VerifyCrowdCap) { [bool]$crowdVerified } else { $null }
        separateAddresses = $server.localAddress -ne $generator.localAddress
        maxBurstTickIntervalP95Ms = if ($MaxBurstTickIntervalP95Ms) { $MaxBurstTickIntervalP95Ms } else { $null }
        maxBurstOutBytesPerSecondPerClient = if ($MaxBurstOutBytesPerSecondPerClient) { $MaxBurstOutBytesPerSecondPerClient } else { $null }
        tickWithinBudget = if ($MaxBurstTickIntervalP95Ms) { $tickWithinBudget }
        meanSendWithinBudget = if ($MaxBurstOutBytesPerSecondPerClient) { $sendWithinBudget }
        connectionBurstRates = $rates
        maxConnectionPeakBytesPerSecond = if ($MaxConnectionPeakBps) { $MaxConnectionPeakBps }
        connectionPeakWithinBudget = if ($MaxConnectionPeakBps) { $peakWithinBudget }
        requireSeparateHosts = [bool]$RequireSeparateHosts
        burst = $burst; server = $server; generator = $generator
    }
}

function Verify-Cohort([string]$ServerDir, [string]$GeneratorDir) {
    $result = Get-CohortVerification $ServerDir $GeneratorDir
    $result | ConvertTo-Json -Depth 7 | Set-Content -LiteralPath "$report/verification.json" -Encoding utf8
    Get-Content -LiteralPath "$report/verification.json" -Raw
    if (!$result.passed) { exit 1 }
}

function Test-CohortSeries([string[]]$Names) {
    # Recompute every run from raw evidence. Never pool ticks across trials:
    # a slow trial must fail even if the other trials have many more samples.
    if (@($Names | Sort-Object -Unique).Count -ne $Names.Count) { throw 'Each run name must be unique.' }
    $reference = $null
    $allPassed = $true
    $trials = foreach ($RunName in $Names) {
        $path = Join-Path (Split-Path $report) "${RunName}_SplitHost"
        $result = Get-CohortVerification "$path/Server" "$path/Generator"
        $signature = @(
            $result.replication, $result.burst.netTickRate, $result.requestedCrowdCap, $result.burst.serverTimerRequestHonored
            foreach ($side in @($result.server,$result.generator)) {
                $side.machine, $side.localAddress, $side.runtimeSha, $side.editorSha, $side.arenaSha, $side.configSha,
                $side.headlessCoreLimit, $side.closeBatchSize, $side.serverTrace, $side.usePerfThreads, $side.thinClient
            }
        ) | ConvertTo-Json -Compress
        if (!$reference) { $reference = $signature }
        $matches = $signature -ceq $reference
        $ok = $result.passed -and $matches -and $result.artifactHashesVerified -and $result.runtimeComparable
        $allPassed = $allPassed -and $ok
        [ordered]@{ run = $RunName; passed = $ok; sameSetup = $matches; topology = $result.topology
            rowsValid = $result.rowsValid; failureMarker = $result.failureMarker; burstTrafficObserved = $result.burstTrafficObserved
            connectionsVerified = $result.connectionEvidence.verified
            finalBossHealthAcknowledgements = $result.connectionEvidence.finalBossHealthAcknowledgements
            finalHealthCohortVerified = $result.connectionEvidence.finalHealthCohortVerified
            tickWithinBudget = $result.tickWithinBudget; meanSendWithinBudget = $result.meanSendWithinBudget
            connectionBurstRates = $result.connectionBurstRates; connectionPeakWithinBudget = $result.connectionPeakWithinBudget
            crowdCapVerified = $result.crowdCapVerified; observedCrowdMetrics = $result.observedCrowdMetrics
            tickP95Ms = $result.burst.tickIntervalMs.p95; worldP95Ms = $result.burst.worldTickMs.p95
            outBytesPerSecondPerClient = $result.burst.outBytesPerSecondPerClient; evidence = $result.artifactHashes }
    }
    [ordered]@{ passed = $allPassed; clients = $Clients; requireSeparateHosts = [bool]$RequireSeparateHosts
        tickP95LimitMs = $MaxBurstTickIntervalP95Ms; meanSendLimitBytesPerSecond = $MaxBurstOutBytesPerSecondPerClient
        maxConnectionPeakBytesPerSecond = if ($MaxConnectionPeakBps) { $MaxConnectionPeakBps }
        trials = $trials } | ConvertTo-Json -Depth 5
    if (!$allPassed) { exit 1 }
}

if ($Role -eq 'Verify') {
    if ($AdditionalRuns) { Test-CohortSeries (@($RunName) + $AdditionalRuns); exit 0 }
    if (!$GeneratorReportDirectory) { $GeneratorReportDirectory = Join-Path $report 'Generator' }
    Verify-Cohort (Join-Path $report 'Server') $GeneratorReportDirectory
    exit 0
}

if ($Role -eq 'LocalSmoke') {
    if ($LocalAddress -or $PeerAddress) { throw 'LocalSmoke uses the exact loopback addresses.' }
    $LocalAddress = $PeerAddress = '127.0.0.1'
}
if (!(Test-PrivateAddress $LocalAddress) -or !(Test-PrivateAddress $PeerAddress) -or
    (($LocalAddress -eq '127.0.0.1') -ne ($PeerAddress -eq '127.0.0.1'))) {
    throw 'Provide two literal private IPv4 addresses, or the exact loopback pair for a local smoke.'
}
if ($LocalAddress -ne '127.0.0.1' -and !(Get-NetIPAddress -AddressFamily IPv4 -IPAddress $LocalAddress -ErrorAction SilentlyContinue)) {
    throw "The requested local address $LocalAddress is not assigned on this host."
}
$busy = @(Get-CimInstance Win32_Process | Where-Object Name -match '^(UnrealEditor|Project_J|UnrealBuildTool|dotnet|LiveCoding|MSBuild|ShaderCompileWorker|Uba).*')
if ($busy.Count) { throw 'An engine or build process is still active. Use LocalSmoke to start both local roles together.' }
if ($Role -in @('Server', 'LocalSmoke') -and (Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue)) {
    throw 'The requested server port is already bound locally.'
}

. "$root/Scripts/Audit/Continuation-ScratchPaths.ps1"
$scratch = (New-ContinuationScratchRun (Get-ContinuationScratchContext $root) "${RunName}_SplitHost_$Role").Root
New-Item -ItemType Directory -Force -Path $report | Out-Null
$fixtureSha = (Get-FileHash -LiteralPath "$root/Binaries/Win64/UnrealEditor-Project_J.dll" -Algorithm SHA256).Hash
$editorSha = (Get-FileHash -LiteralPath $UnrealEditor -Algorithm SHA256).Hash
$arenaSha = (Get-FileHash -LiteralPath "$root/Content/Maps/Test_MMO_Sandbox.umap" -Algorithm SHA256).Hash
$configSha = (Get-FileHash -LiteralPath "$root/Config/DefaultEngine.ini" -Algorithm SHA256).Hash
$runtimeSha = Get-CohortRuntimeSha
$replication = if ($LegacyReplication) { 'Generic' } else { 'Iris' }
$ownedProcesses = [Collections.Generic.List[object]]::new()

function Start-CohortProcess([string]$ProcessRole) {
    $dir = Join-Path $report $ProcessRole
    New-Item -ItemType Directory -Path $dir | Out-Null
    $log = Join-Path $dir "$ProcessRole.log"
    $launch = @("$root/Project_J.uproject", '-unattended', '-nosound', '-nop4', '-NullRHI', '-NoLiveCoding', '-NoDDCCleanup',
        '-DisablePlugins=EditorToolset,AutomationTestToolset,ToolsetRegistry',
        '-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False',
        "-multihome=$LocalAddress",
        '-ProjectJCohortSplitHost', "-ProjectJCohortPeerIpv4=$PeerAddress", "-ProjectJCohortRunId=$RunName",
        "-ProjectJCohort=$Clients", "-UserDir=$scratch/$ProcessRole", "-ABSLOG=$log")
    if ($LegacyReplication) { $launch += '-UseIrisReplication=0' }
    if ($HeadlessCoreLimit) { $launch += "-corelimit=$HeadlessCoreLimit" }
    if ($MemoryReserveMiB) { $launch += "-ProjectJCohortMemoryReserveMiB=$MemoryReserveMiB" }
    if ($ProcessRole -eq 'Server') {
        if (!$LegacyReplication -and $Clients -gt 127) {
            $launch += "-ini:Engine:[/Script/Project_J.Project_JIpNetDriver]:IrisServerConnectionSlots=288,[/Script/Project_J.Project_JIpNetDriver]:MaxBattlePlayers=$Clients"
        }
        $launch += @('/Game/Maps/Test_MMO_Sandbox?game=/Script/Project_J.Project_JLoopbackCohort', '-server', '-DisablePython', "-port=$Port",
            '-ProjectJCohortBossCombat', '-ProjectJCohortFieldArena', "-ProjectJCohortCombatMetrics=$dir", "-ProjectJCohortCloseBatchSize=$CloseBatchSize")
        if ($UsePerfThreads) { $launch += '-useperfthreads' }
        if ($DefaultServerTimer) { $launch += '-ProjectJDefaultServerTimer' }
        if ($VerifyCrowdCap) { $launch += @('-ProjectJCohortCrowdGroups', "-ExecCmds=ProjectJ.Net.MaxVisibleRemoteActors $VerifyCrowdCap") }
        if ($ServerTrace) { $launch += @('-trace=cpu,frame,bookmark', '-statnamedevents', "-tracefile=$dir/Server.utrace") }
    } else {
        $launch += @("-ExecutePythonScript=$root/Scripts/Validation/Start-LoopbackCohort.py", "-ProjectJCohortEndpoint=${PeerAddress}:$Port",
            '-ini:Engine:[/Script/EngineSettings.GameMapsSettings]:GameDefaultMap=/Engine/Maps/Entry', '-ProjectJCohortMeasuredClient', '-ProjectJCohortBossClient')
        if ($ThinClient) { $launch += '-ExecCmds=p.ClothPhysics 0,ProjectJ.ClothBudget.Enabled 0,a.URO.Enable 1,a.URO.ForceInterpolation 1,DDCvar.FootPlacementMode 0' }
    }
    $proc = Start-Process -FilePath $UnrealEditor -ArgumentList ($launch | ForEach-Object { '"' + $_ + '"' }) -PassThru -WindowStyle Hidden
    $null = $proc.Handle
    $ownedProcesses.Add($proc)
    return [pscustomobject]@{ Role = $ProcessRole; Directory = $dir; Log = $log; Process = $proc; Stopwatch = [Diagnostics.Stopwatch]::StartNew() }
}

function Complete-CohortProcess($run) {
    while (!$run.Process.HasExited -and $run.Stopwatch.Elapsed.TotalSeconds -lt 450) { Start-Sleep -Milliseconds 500 }
    if (!$run.Process.HasExited) { throw "$($run.Role) exceeded its process deadline. See $($run.Log)." }
    $run.Process.WaitForExit()
    $rolePattern = $run.Role.ToLowerInvariant()
    $bound = [bool](Read-Marker $run.Log ('COHORT_SPLIT_HOST role={0} local={1} peer={2} run={3}\s*$' -f
        $rolePattern, [regex]::Escape($LocalAddress), [regex]::Escape($PeerAddress), [regex]::Escape($RunName)))
    $pattern = if ($run.Role -eq 'Server') { "COHORT_FINISHED passed=1 peak=$Clients strikes=$Clients clients=\d+\s*$" }
        else { "COHORT_FINISHED passed=1 peak=0 strikes=0 clients=$Clients\s*$" }
    $passed = $run.Process.ExitCode -eq 0 -and $bound -and [bool](Read-Marker $run.Log $pattern) -and
        !(Select-String -LiteralPath $run.Log -Pattern $failurePattern -Quiet)
    [ordered]@{
        passed = [bool]$passed; processExit = $run.Process.ExitCode; role = $run.Role; run = $RunName; requested = $Clients
        localAddress = $LocalAddress; peerAddress = $PeerAddress; port = $Port; replication = $replication
        machine = [Environment]::MachineName; cpu = (Get-CimInstance Win32_Processor | Select-Object -First 1).Name
        fixtureSha = $fixtureSha; editorSha = $editorSha; arenaSha = $arenaSha; configSha = $configSha
        runtimeSha = $runtimeSha; logSha = (Get-FileHash -LiteralPath $run.Log).Hash
        ticksSha = if ($run.Role -eq 'Server' -and (Test-Path -LiteralPath "$($run.Directory)/combat-ticks.csv")) { (Get-FileHash -LiteralPath "$($run.Directory)/combat-ticks.csv").Hash }
        strikesSha = if ($run.Role -eq 'Server' -and (Test-Path -LiteralPath "$($run.Directory)/combat-strikes.csv")) { (Get-FileHash -LiteralPath "$($run.Directory)/combat-strikes.csv").Hash }
        headlessCoreLimit = $HeadlessCoreLimit; memoryReserveMiB = $MemoryReserveMiB
        closeBatchSize = $CloseBatchSize; serverTrace = [bool]$ServerTrace
        hostElapsedSeconds = [Math]::Round($run.Stopwatch.Elapsed.TotalSeconds, 3)
        requestedCrowdCap = if ($run.Role -eq 'Server' -and $VerifyCrowdCap) { $VerifyCrowdCap } else { $null }
        usePerfThreads = [bool]$UsePerfThreads; thinClient = [bool]$ThinClient
    } | ConvertTo-Json | Set-Content -LiteralPath "$($run.Directory)/role.json" -Encoding utf8
    Get-Content -LiteralPath "$($run.Directory)/role.json" -Raw | Write-Host
    return [bool]$passed
}

try {
    if ($Role -in @('Server', 'LocalSmoke')) {
        $serverRun = Start-CohortProcess Server
        $serverReady = $false
        while (!$serverRun.Process.HasExited -and $serverRun.Stopwatch.Elapsed.TotalSeconds -lt 60) {
            if ((Test-Path -LiteralPath $serverRun.Log) -and (Read-Marker $serverRun.Log "COHORT_READY count=$Clients capacity=\d+\s*$")) {
                $serverReady = $true
                Write-Host "Ready for the allowlisted generator at ${LocalAddress}:$Port. Run $RunName."
                break
            }
            Start-Sleep -Milliseconds 200
        }
        if (!$serverReady -and !$serverRun.Process.HasExited) { throw "Server never became ready. See $($serverRun.Log)." }
    }
    if ($Role -eq 'Generator' -or ($Role -eq 'LocalSmoke' -and $serverReady)) { $generatorRun = Start-CohortProcess Generator }
    $ok = $true
    if ($serverRun) { $ok = Complete-CohortProcess $serverRun }
    if ($generatorRun) { $generatorOk = Complete-CohortProcess $generatorRun; $ok = $ok -and $generatorOk }
    if ($Role -eq 'LocalSmoke' -and $generatorRun) { Verify-Cohort $serverRun.Directory $generatorRun.Directory }
    if (!$ok) { exit 1 }
} finally {
    foreach ($proc in $ownedProcesses) {
        if (!$proc.HasExited) { Stop-Process -InputObject $proc -ErrorAction SilentlyContinue }
    }
}
