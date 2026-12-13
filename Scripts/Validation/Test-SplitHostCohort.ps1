#requires -Version 7.4
# Runs only the verifier against a private tree. Deliberately rehash each
# mutation so a bad measurement cannot be rejected solely by SHA mismatch.
$ErrorActionPreference = 'Stop'
$workspace = [IO.Directory]::CreateTempSubdirectory('ProjectJCohort-').FullName
$runner = "$workspace/Scripts/Validation/Run-SplitHostCohort.ps1"
$report = "$workspace/Saved/Validation/Continuation_20261014/Synthetic_SplitHost"
$server = "$report/Server"
$generator = "$report/Generator"
$directories = @("$workspace/Scripts", "$workspace/Scripts/Validation", "$workspace/Saved",
    "$workspace/Saved/Validation", "$workspace/Saved/Validation/Continuation_20261014", $report, $server, $generator)
function Get-GeneratorClose([string]$Address, [int]$Id) {
    "LogNet: UNetConnection::Close: [UNetConnection] RemoteAddr: ${Address}:17976, Name: IpConnection_$($Id + 300), Driver: Name:GameNetDriver Def:GameNetDriver Project_JIpNetDriver_$Id, IsServer: NO, PC: Project_JCohortController_0, Owner: Project_JCohortController_0, UniqueId: INVALID"
}
function Test-SyntheticRun([string]$Case, [bool]$Expected) {
    $count = if ($Case -in @('red','impossibleCap')) { 70 } elseif ($Case -eq 'even') { 8 } else { 5 }
    if ($Case -in @('expanded','missingParents','badParent','reservedParent','wrongSlots','noHeadroom','wrongSeats','missingLimits')) { $count = 256 }
    $requested = if ($count -eq 70) { 60 } else { 2 }
    $cap = if ($Case -eq 'red') { 27 } elseif ($Case -eq 'impossibleCap') { 28 } else { 2 }
    $batch = [Math]::Min(8, $count)
    $pairs = if ($count -eq 8) { 'allowed=40 culled=32' } else { 'allowed=24 culled=6' }
    if ($Case -eq 'lostParty') { $pairs = 'allowed=23 culled=7' }
    if ($Case -eq 'missingPair') { $pairs = 'allowed=24 culled=5' }
    if ($Case -eq 'red') { $pairs = 'allowed=2100 culled=2870' }
    if ($Case -eq 'impossibleCap') { $pairs = 'allowed=2170 culled=2800' }
    if ($count -eq 256) { $pairs = 'allowed=1280 culled=64512' }
    $capacity = [Math]::Max(127, $count)
    $damage = if ($Case -eq 'noDamage') { '0.000' } else { '50.000' }
    $split = $Case -in @('split','differentPeer')
    $serverIP = if ($split) { '10.1.2.3' } else { '127.0.0.1' }
    $generatorIP = if ($split) { '10.1.2.4' } else { '127.0.0.1' }
    $confirmed = if ($Case -eq 'shortHealthCount') { $count - 1 } else { $count }
    @(
        "COHORT_SPLIT_HOST role=server local=$serverIP peer=$generatorIP run=Synthetic"
        'LogIris: Display: Iris ReplicationSystem[1] is created'
        'COHORT_FIELD_ARENA encounter=Sandbox_FieldBoss_01'
        if ($count -eq 256 -and $Case -ne 'missingLimits') {
            $slots = if ($Case -eq 'wrongSlots') { 128 } else { 288 }
            $seats = if ($Case -eq 'wrongSeats') { 127 } else { $count }
            $sockets = if ($Case -eq 'noHeadroom') { $count } else { $count + 31 }
            "COHORT_LIMITS slots=$slots players=$seats sockets=$sockets"
        }
        "COHORT_READY count=$count capacity=$capacity"
        for ($i = 0; $i -lt $count; ++$i) {
            $port = 40000 + $i
            $run = if ($Case -eq 'foreignJoin' -and $i -eq 0) { 'Other' } else { 'Synthetic' }
            "LogNet: AddClientConnection: Added client connection: [UNetConnection] RemoteAddr: ${generatorIP}:$port, Name: IpConnection_$i, Driver: Name:GameNetDriver Def:GameNetDriver Project_JIpNetDriver_1, IsServer: YES, PC: NULL, Owner: NULL, UniqueId: INVALID"
            "LogNet: Join request: /Engine/Maps/Entry?CohortRunId=$($run)?SplitscreenCount=1"
        }
        if ($count -eq 256 -and $Case -ne 'missingParents') {
            $highest = if ($Case -eq 'badParent') { 288 } elseif ($Case -eq 'reservedParent') { 255 } else { 256 }
            "COHORT_PARENTS unique=$count highest=$highest slots=288"
        }
        "COHORT_BOSS_AIM accepted=$count expected=$count"
        if ($Case -ne 'missingRate') {
            $peak = if ($Case -eq 'hotConnection') { 501 } else { 500 }
            "COHORT_BURST_RATES connections=$count windows=20 longest_ms=1110.000 p95_peak_Bps=200 max_peak_Bps=$peak"
        }
        "COHORT_SPLIT_CROWD ccu=$count tracked=$($count + 1) effective_cap=$cap $pairs"
        for ($i = $count - 1; $i -ge 0; --$i) {
            $port = 40000 + $i
            if ($Case -eq 'swappedPort' -and $i -eq 0) { ++$port }
            $owner = if ($Case -eq 'duplicateOwner' -and $i -eq 0) { 1 } else { $i }
            "LogNet: UNetDriver::RemoveClientConnection - Removed address ${generatorIP}:$port from MappedClientConnections for: [UNetConnection] RemoteAddr: ${generatorIP}:$port, Name: IpConnection_$i, Driver: Name:GameNetDriver Def:GameNetDriver Project_JIpNetDriver_1, IsServer: YES, PC: Project_JCohortController_$owner, Owner: Project_JCohortController_$owner, UniqueId: INVALID"
        }
        "COHORT_MEASURED accepted=$count expected=$count violations=0 net_tick_rate=30 samples=14 boss_health=24950"
        if ($Case -eq 'duplicateReceiptSummary') { "COHORT_CLOSED confirmed=1 released=$count closed=$count batch=$batch" }
        "COHORT_CLOSED confirmed=$confirmed released=$count closed=$count batch=$batch"
        "COHORT_BOSS pawns=$count ready=$count owner_only_peers=0 confirmed_damage=$damage"
        "COHORT_FINISHED passed=1 peak=$count strikes=$count clients=0"
    ) | Set-Content "$server/Server.log"
    @(
        "COHORT_SPLIT_HOST role=generator local=$generatorIP peer=$serverIP run=Synthetic"
        # Generator identities deliberately differ from the server's.
        $endpoint = if ($Case -eq 'differentPeer') { '10.1.2.5' } else { $serverIP }
        for ($i = 0; $i -lt $count; ++$i) {
            "LogNet: UPendingNetGame::SendInitialJoin: Sending hello. [UNetConnection] RemoteAddr: ${endpoint}:17976, Name: IpConnection_$($i + 300), Driver: Name:PendingNetDriver Def:GameNetDriver Project_JIpNetDriver_$i, IsServer: NO, PC: NULL, Owner: NULL, UniqueId: INVALID"
            if ($Case -eq 'earlyClose' -and $i -eq 0) { Get-GeneratorClose $endpoint 0 }
        }
        for ($i = 0; $i -lt $count; ++$i) {
            if ($Case -in @('missingClose','earlyClose') -and $i -eq 0) { continue }
            $id = if ($Case -eq 'duplicateClose' -and $i -eq 0) { 1 } else { $i }
            Get-GeneratorClose $endpoint $id
        }
        if ($Case -eq 'memoryStop') { 'COHORT_MEMORY_STOP launched=3 peak=3' }
        "COHORT_FINISHED passed=1 peak=0 strikes=0 clients=$count"
    ) | Set-Content "$generator/Generator.log"
    $rx = if ($Case -eq 'noInput') { 0 } else { 100 }
    $tx = if ($Case -eq 'noOutput') { 0 } else { 50 * $count }
    $ms = switch ($Case) {
        'roundedTick' { '500.000001' }
        'roundedRate' { '499.999999' }
        'clockGap' { '520.000000' }
        default { '500.000000' }
    }
    @(
        'phase,seconds,tick_interval_ms,world_tick_ms,engine_idle_ms,engine_idle_overshoot_ms,in_bytes,out_bytes,strikes,closed'
        'Idle,10.000000,0.000000,1.000000,0.000000,0.000000,1,1,0,0'
        for ($i = 1; $i -le 10; ++$i) {
            $stamp = (10 + $i / 2).ToString('F6', [cultureinfo]::InvariantCulture)
            $hits = if ($i -eq 1) { $count } else { 0 }
            "Burst,$stamp,$ms,1.000000,0.000000,0.000000,$rx,$tx,$hits,0"
        }
        'Drain,15.500000,500.000000,1.000000,0.000000,0.000000,1,1,0,0'
        'Verify,20.500000,5000.000000,1.000000,0.000000,0.000000,1,1,0,0'
        "Close,21.000000,500.000000,1.000000,0.000000,0.000000,1,1,0,$count"
    ) | Set-Content "$server/combat-ticks.csv"
    @(
        'phase,round_trip_ms,attack_to_hit_window_ms,server_authority_hit_ms,damage_replication_ms'
        for ($i = 0; $i -lt $count; ++$i) { 'Burst,100.000000,90.000000,10.000000,' }
    ) | Set-Content "$server/combat-strikes.csv"
    $sha = 'A' * 64
    foreach ($side in @('Server','Generator')) {
        @{
            run = 'Synthetic'; role = $side; machine = if ($split) { $side } else { 'Synthetic' }
            passed = $true; processExit = 0; requested = $count; port = 17976
            localAddress = if ($side -eq 'Server') { $serverIP } else { $generatorIP }
            peerAddress = if ($side -eq 'Server') { $generatorIP } else { $serverIP }
            closeBatchSize = 8; replication = 'Iris'; requestedCrowdCap = if ($side -eq 'Server') { $requested }
            runtimeSha = $sha; fixtureSha = $sha; editorSha = $sha; arenaSha = $sha; configSha = $sha
            logSha = (Get-FileHash "$report/$side/$side.log").Hash
            ticksSha = (Get-FileHash "$server/combat-ticks.csv").Hash
            strikesSha = (Get-FileHash "$server/combat-strikes.csv").Hash
        } | ConvertTo-Json | Set-Content "$report/$side/role.json"
    }
    $result = & $runner -Role Verify -RunName Synthetic -VerifyCrowdCap $requested -Clients $count `
        -RequireSeparateHosts:$split -MaxBurstTickIntervalP95Ms 500 -MaxBurstOutBytesPerSecondPerClient 100 -MaxConnectionPeakBps 500 | ConvertFrom-Json
    $badConnections = $Case -in @('differentPeer','foreignJoin','duplicateOwner','swappedPort','missingClose','duplicateClose','earlyClose',
        'missingParents','badParent','reservedParent','wrongSlots','noHeadroom','wrongSeats','missingLimits')
    if ($Case -eq 'duplicateReceiptSummary') {
        if ($null -ne $result.connectionEvidence.finalBossHealthAcknowledgements) { throw 'Ambiguous receipt count' }
    } elseif ($result.connectionEvidence.verified -eq $badConnections -or
        $result.connectionEvidence.finalBossHealthAcknowledgements -ne $confirmed) { throw "Unexpected connection evidence for $Case" }
    if ($result.connectionEvidence.finalHealthCohortVerified -ne ($Expected -or $Case -in @('roundedRate','roundedTick','hotConnection','missingRate'))) {
        throw "Unexpected final cohort outcome for $Case"
    }
    $tiers = $result.observedCrowdMetrics.compatibleTiers -join ','
    if (($Case -eq 'red' -and $tiers -ne 'Red') -or ($Case -eq 'even' -and $tiers -ne 'Green,Yellow,Red')) {
        throw "Unexpected compatible tiers for $Case. Got $tiers"
    }
    if (!$result.artifactHashesVerified -or $result.passed -ne $Expected -or $LASTEXITCODE -ne [int](!$Expected)) {
        throw "Unexpected verifier result for $Case. Expected $Expected, got $($result.passed) and exit $LASTEXITCODE"
    }
    "PASS $Case"
}
try {
    foreach ($dir in $directories) { [void][IO.Directory]::CreateDirectory($dir) }
    Copy-Item -LiteralPath "$PSScriptRoot/Run-SplitHostCohort.ps1" -Destination $runner
    Test-SyntheticRun odd $true
    Test-SyntheticRun even $true
    Test-SyntheticRun red $true
    Test-SyntheticRun expanded $true
    foreach ($case in @('badParent','reservedParent','missingParents','wrongSlots','noHeadroom','wrongSeats','missingLimits','hotConnection','missingRate')) {
        Test-SyntheticRun $case $false
    }
    Test-SyntheticRun impossibleCap $false
    Test-SyntheticRun split $true
    Test-SyntheticRun earlyClose $false
    foreach ($case in @('differentPeer','foreignJoin','duplicateOwner','swappedPort','missingClose','duplicateClose','shortHealthCount','duplicateReceiptSummary')) {
        Test-SyntheticRun $case $false
    }
    foreach ($case in @('noInput','noOutput','missingPair','lostParty','clockGap','roundedTick','roundedRate','noDamage','memoryStop')) {
        Test-SyntheticRun $case $false
    }
} finally {
    foreach ($file in @($runner, "$server/Server.log", "$generator/Generator.log", "$server/role.json", "$generator/role.json",
            "$server/combat-ticks.csv", "$server/combat-strikes.csv", "$report/verification.json")) { [IO.File]::Delete($file) }
    [array]::Reverse($directories)
    foreach ($dir in $directories) { if ([IO.Directory]::Exists($dir)) { [IO.Directory]::Delete($dir) } }
    [IO.Directory]::Delete($workspace)
}
