param(
    [Parameter(Mandatory)][string]$PostgresBin,
    [Parameter(Mandatory)][string]$NakamaExe,
    [string]$UnrealEditor,
    [switch]$VerifyGameLogin,
    [switch]$VerifyGameChat,
    [switch]$VerifyPartyApi,
    [switch]$RenderLoginClient,
    [switch]$VerifyServerDrain,
    [switch]$VerifyOnlineDungeon,
    [switch]$VerifyDungeonAdvancement,
    [switch]$VerifyAuthoredSandbox,
    [switch]$VerifyPublicRegions,
    [switch]$VerifyRegionBoundary,
    [switch]$VerifyBoundaryContinuity,
    [switch]$VerifyRollingRegion,
    [switch]$VerifyOccupiedPressure,
    [switch]$VerifyMarketScale,
    [ValidateRange(1026,65533)][int]$PostgresPort = 15432,
    [ValidateRange(1026,65533)][int]$NakamaPort = 17350
)
$ErrorActionPreference = 'Stop'
if ($VerifyOccupiedPressure) { $VerifyRollingRegion = $true }
if ($VerifyRollingRegion) { $VerifyBoundaryContinuity = $true }
if ($VerifyBoundaryContinuity) { $VerifyRegionBoundary = $true }
if ($VerifyRegionBoundary -and (!$UnrealEditor -or $VerifyGameChat -or $VerifyGameLogin -or $VerifyOnlineDungeon -or
    $VerifyDungeonAdvancement -or $VerifyServerDrain -or $VerifyAuthoredSandbox -or $VerifyPublicRegions)) {
    throw 'Run VerifyRegionBoundary alone with UnrealEditor. It assigns an exclusive region layout to Entry.'
}
Add-Type -AssemblyName System.Net.Http
$root = (Resolve-Path "$PSScriptRoot/../..").Path
. "$root/Scripts/Validation/EditorFixtureHost.ps1"
# No trace is collected in this runner. Parallel servers must not race to launch UTS.
$networkHost = (Get-ProjectJFixtureHost -Mode Network).Arguments + @('-NoTraceServer')
# Independent Mover sends one ordered input per frame. An uncapped NullRHI
# loop can starve inventory and quest RPCs on the same Iris connection.
$clientPacing = '-ExecCmds=t.MaxFPS 120'
. "$root/Scripts/Audit/Continuation-ScratchPaths.ps1"
$context = Get-ContinuationScratchContext $root
$scratch = (New-ContinuationScratchRun $context ('NativeBackend-' + [guid]::NewGuid().ToString('N'))).Root
$db = Join-Path $scratch 'db'
$pgLog = Join-Path $scratch 'postgres.log'
$pgControl = Join-Path $PostgresBin 'pg_ctl.exe'
$psql = Join-Path $PostgresBin 'psql.exe'
$uri = "http://127.0.0.1:$NakamaPort"
$dbPassword = [guid]::NewGuid().ToString('N')
$nakamaKey = [guid]::NewGuid().ToString('N')
$nakamaSocketKey = [guid]::NewGuid().ToString('N')
$passwordFile = Join-Path $scratch 'initdb-password.txt'
$config = Join-Path $scratch 'nakama.yml'
$previousPassword = $env:PGPASSWORD
$process = $null
$postgresStarted = $false
if ($PostgresPort -in @(($NakamaPort - 1), $NakamaPort, ($NakamaPort + 1))) { throw 'The loopback ports overlap.' }

function Invoke-Postgres([string[]]$Options) {
    $result = & $psql -h 127.0.0.1 -p $PostgresPort -U project_j -d postgres -X -At -v ON_ERROR_STOP=1 @Options
    if ($LASTEXITCODE -ne 0) { throw 'PostgreSQL command failed.' }
    return $result
}

function Start-Postgres {
    # Waiting on the launcher process avoids waiting on standard streams inherited by the Windows daemon.
    $arguments = @('-D', ('"' + $db + '"'), '-l', ('"' + $pgLog + '"'), '-o', ('"-h 127.0.0.1 -p ' + $PostgresPort + '"'), '-w', 'start')
    $launcher = Start-Process -FilePath $pgControl -ArgumentList $arguments -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput (Join-Path $scratch 'pg-ctl.log') -RedirectStandardError (Join-Path $scratch 'pg-ctl-error.log')
    $null = $launcher.Handle # Ensures ExitCode is populated on Windows PowerShell 5.1.
    $launcher.WaitForExit()
    if ($launcher.ExitCode -ne 0) { throw "PostgreSQL failed to start. See $pgLog" }
    $script:postgresStarted = $true
}

function Stop-Postgres {
    if (!$postgresStarted) { return }
    & $pgControl -D $db -m fast -w stop | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "PostgreSQL failed to stop. See $pgLog" }
    $script:postgresStarted = $false
}

function Start-Nakama {
    $nakamaArgs = @('--config', ('"' + $config + '"'))
    $script:process = Start-Process -FilePath $NakamaExe -ArgumentList $nakamaArgs -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput (Join-Path $scratch 'nakama.log') -RedirectStandardError (Join-Path $scratch 'nakama-error.log')
    $deadline = [DateTime]::UtcNow.AddSeconds(20)
    while ([DateTime]::UtcNow -lt $deadline -and !$process.HasExited) {
        try { if ((Invoke-RestMethod "$uri/healthcheck" -TimeoutSec 1).status -ne 'unhealthy') { return } } catch {}
        Start-Sleep -Milliseconds 200
    }
    throw "Nakama failed to start. See $scratch/nakama.log"
}

function Stop-Nakama {
    if ($process -and !$process.HasExited) { Stop-Process -InputObject $process; $process.WaitForExit() }
    $script:process = $null
}

function New-RpcBody($Intent, [string]$Key) {
    $json = ConvertTo-Json -InputObject $Intent -Depth 10 -Compress
    $payload = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($json))
    return @{ schema_version = 1; request_id = [guid]::NewGuid().ToString(); idempotency_key = $Key; payload_b64 = $payload } | ConvertTo-Json -Compress
}

function Invoke-HttpNoThrow([string]$Uri, [string]$Method = 'Get', [hashtable]$Headers = @{}, [string]$Body = $null, [int]$TimeoutSec = 8) {
    $http = [Net.Http.HttpClient]::new()
    $http.Timeout = [TimeSpan]::FromSeconds($TimeoutSec)
    $req = [Net.Http.HttpRequestMessage]::new([Net.Http.HttpMethod]::new($Method.ToUpperInvariant()), $Uri)
    foreach ($k in $Headers.Keys) { $null = $req.Headers.TryAddWithoutValidation($k, [string]$Headers[$k]) }
    if ($null -ne $Body) { $req.Content = [Net.Http.StringContent]::new($Body, [Text.Encoding]::UTF8, 'application/json') }
    try {
        $resp = $http.SendAsync($req).GetAwaiter().GetResult()
        try { return [pscustomobject]@{ StatusCode = [int]$resp.StatusCode; Content = $resp.Content.ReadAsStringAsync().GetAwaiter().GetResult() } }
        finally { $resp.Dispose() }
    } finally { $req.Dispose(); $http.Dispose() }
}

function Start-ProcessWithEnv([string]$FilePath, [string[]]$ArgumentList, [hashtable]$Environment = @{}) {
    $psi = [System.Diagnostics.ProcessStartInfo]::new()
    $psi.FileName = $FilePath
    $psi.Arguments = (($ArgumentList | ForEach-Object { '"' + $_ + '"' }) -join ' ')
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    foreach ($k in $Environment.Keys) {
        if ($null -eq $Environment[$k]) { $null = $psi.EnvironmentVariables.Remove([string]$k) }
        else { $psi.EnvironmentVariables[[string]$k] = [string]$Environment[$k] }
    }
    $proc = [System.Diagnostics.Process]::Start($psi)
    $null = $proc.Handle
    return $proc
}

function Invoke-CommandRpc([string]$Name, $Intent, [string]$Key) {
    $auth = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($nakamaKey + ':'))
    Invoke-RestMethod "$uri/v2/rpc/j_${Name}?unwrap" -Method Post -Headers @{ Authorization = "Basic $auth" } `
        -ContentType 'application/json' -Body (New-RpcBody $Intent $Key) -TimeoutSec 8
}

function Invoke-CompetingCommands([string]$Name, $Intent) {
    $http = [Net.Http.HttpClient]::new()
    $http.Timeout = [TimeSpan]::FromSeconds(8)
    $auth = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($nakamaKey + ':'))
    $http.DefaultRequestHeaders.Authorization = [Net.Http.Headers.AuthenticationHeaderValue]::new('Basic', $auth)
    $bodies = @(1..2 | ForEach-Object {
        [Net.Http.StringContent]::new((New-RpcBody $Intent ([guid]::NewGuid().ToString())), [Text.Encoding]::UTF8, 'application/json')
    })
    try {
        $pending = @($bodies | ForEach-Object { $http.PostAsync("$uri/v2/rpc/j_$($Name)?unwrap", $_) })
        foreach ($task in $pending) {
            $response = $task.GetAwaiter().GetResult()
            try {
                $null = $response.EnsureSuccessStatusCode()
                ($response.Content.ReadAsStringAsync().GetAwaiter().GetResult() | ConvertFrom-Json).status
            } finally { $response.Dispose() }
        }
    } finally {
        $bodies | ForEach-Object { $_.Dispose() }
        $http.Dispose()
    }
}

function Test-OnlineCommerce {
    # Isolate currency and item assertions from the login/restart fixtures above.
    $sellerId, $buyerId, $sale, $bank, $guild = 1..5 | ForEach-Object { [guid]::NewGuid().ToString() }
    $prepare = @"
INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
 VALUES ('$sellerId','$account','AuctionSeller','Test',1),('$buyerId','$account','AuctionBuyer','Test',1);
INSERT INTO pj_inventory_items(item_instance_id,owner_character_id,owner_scope,definition_id,slot_index)
 VALUES ('$sale','$sellerId','CHAR_INV','NativeAuction',0),('$bank',NULL,'GUILD_BANK','NativeBank',-1);
INSERT INTO pj_currency_balances(owner_id,currency_code,balance) VALUES ('$sellerId','GOLD',5),('$buyerId','GOLD',100);
INSERT INTO pj_guilds(guild_id,guild_name,master_char_id) VALUES ('$guild','TestBank','$buyerId');
INSERT INTO pj_guild_members(guild_id,character_id,rank_tier) VALUES ('$guild','$buyerId',3);
INSERT INTO pj_guild_bank_items(guild_id,slot_index,item_instance_id) VALUES ('$guild',0,'$bank');
"@
    Invoke-Postgres @('-c',$prepare) | Out-Null
    $list = @{ kind='list'; character_id=$sellerId; session_epoch='1'; expected_inventory_revision='1'
        item=$sale; price='100'; duration=60 }
    $key = [guid]::NewGuid().ToString()
    $listed = Invoke-CommandRpc world_commerce $list $key
    if ($listed.status -ne 'COMMITTED' -or $listed.deposit -ne '5' -or $listed.items.Count -ne 0 -or
        (Invoke-CommandRpc world_commerce $list $key).status -ne 'REPLAYED') { throw 'Auction registration or replay failed.' }
    $buy = @{ buyer_char_id=$buyerId; listing_id=$listed.listing_id; session_epoch='1'; expected_revision='1' }
    $winners = @(Invoke-CompetingCommands auction_buyout $buy)
    if (($winners | Sort-Object) -join ',' -ne 'COMMITTED,CONFLICT') { throw "Auction did not settle once: $winners" }
    $revision = Invoke-Postgres @('-c',"SELECT revision FROM pj_guild_bank_items WHERE guild_id='$guild' AND slot_index=0;")
    $withdraw = @{ kind='withdraw'; character_id=$buyerId; session_epoch='1'; guild=$guild; slot=0; expected_revision=[string]$revision }
    $outcomes = @(Invoke-CompetingCommands world_commerce $withdraw)
    if (($outcomes | Sort-Object) -join ',' -ne 'COMMITTED,STALE') { throw "Guild item did not settle once: $outcomes" }
    $inbox = Invoke-CommandRpc mail_inbox @{character_id=$buyerId; session_epoch='1'; limit=10} ''
    if ($inbox.mail.Count -ne 2) { throw 'Expected two independently claimable deliveries.' }
    Write-Output 'Auction listing, competing buyout and competing guild withdrawal passed.'
}

function New-NakamaPlayer {
    $auth = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($nakamaSocketKey + ':'))
    $custom = @{ id = [guid]::NewGuid().ToString('N') } | ConvertTo-Json -Compress
    $session = Invoke-RestMethod "$uri/v2/account/authenticate/custom?create=true" -Method Post -Headers @{ Authorization = "Basic $auth" } `
        -ContentType 'application/json' -Body $custom -TimeoutSec 8
    $account = Invoke-RestMethod "$uri/v2/account" -Headers @{ Authorization = "Bearer $($session.token)" } -TimeoutSec 8
    return @{ token = $session.token; id = $account.user.id }
}

function Request-WorldLogin([string]$Token, [string]$Character, [int]$Channel, [string]$Zone = 'LocalWorld') {
    $json = @{ character_id = $Character; zone = $Zone; channel = $Channel } | ConvertTo-Json -Compress
    Invoke-RestMethod "$uri/v2/rpc/j_world_login_ticket?unwrap" -Method Post -Headers @{ Authorization = "Bearer $Token" } `
        -ContentType 'application/json' -Body $json -TimeoutSec 8
}

function Test-OnlineAdvancementLifecycle([string]$Account, [string]$Token) {
    $character = [guid]::NewGuid().ToString()
    $instance = [guid]::NewGuid().ToString()
    $firstWorker = [guid]::NewGuid().ToString()
    $secondWorker = [guid]::NewGuid().ToString()
    $dungeonWorker = [guid]::NewGuid().ToString()
    $field = 'AdvancementField'
    $dungeon = 'AdvancementDungeon'
    Invoke-Postgres @('-c', "INSERT INTO pj_characters(character_id, account_id, char_name, class_id) VALUES ('$character', '$Account', 'Advancement test', 'GreatSword');") | Out-Null
    foreach ($channel in @(
        @{worker=$firstWorker;zone=$field;channel=1;endpoint='127.0.0.1:17980';is_dungeon=$false},
        @{worker=$secondWorker;zone=$field;channel=2;endpoint='127.0.0.1:17981';is_dungeon=$false},
        @{worker=$dungeonWorker;zone=$dungeon;channel=1;endpoint='127.0.0.1:17982';is_dungeon=$true}
    )) {
        $channel += @{capacity=10;population=0;draining=$false}
        if ((Invoke-CommandRpc world_channel_heartbeat $channel '').status -ne 'OK') { throw 'Advancement channel lease failed.' }
    }
    function Redeem([string]$Zone, [int]$Channel, [string]$Worker, [hashtable]$Extra = @{}) {
        $ticket = Request-WorldLogin $Token $character $Channel $Zone
        if ($ticket.status -ne 'OK') { throw "Advancement login ticket failed for $Zone/$Channel." }
        Invoke-CommandRpc world_redeem_login (@{ticket=$ticket.ticket;zone=$Zone;channel=$Channel;worker=$Worker} + $Extra) $ticket.ticket
    }
    $login = Redeem $field 1 $firstWorker
    if ($login.epoch -ne '1' -or $login.profile_revision -ne '1' -or $login.advancement_history.Count -ne 0) {
        throw 'An empty profile did not log in.'
    }
    $first = @{character_id=$character;session_epoch=$login.epoch;expected_profile_revision=$login.profile_revision;class='GreatSword';advancement='NativeAddOne'}
    $firstKey = [guid]::NewGuid().ToString()
    $unauthorized = Invoke-HttpNoThrow "$uri/v2/rpc/j_world_advancement?unwrap" 'Post' @{Authorization="Bearer $Token"} (New-RpcBody $first $firstKey) 8
    if ($unauthorized.StatusCode -lt 400) { throw 'A player JWT reached the server-only advancement RPC.' }
    $added = Invoke-CommandRpc world_advancement $first $firstKey
    if ($added.status -ne 'COMMITTED' -or $added.profile_revision -ne '2' -or $added.inventory_revision -ne $login.inventory_revision -or
        ($added.advancement_history -join ',') -ne 'NativeAddOne') { throw 'Advancement did not commit independently of inventory.' }
    $replay = Invoke-CommandRpc world_advancement $first $firstKey
    $different = $first.Clone(); $different.advancement = 'NativeDifferent'
    if ($replay.status -ne 'REPLAYED' -or $replay.receipt.committed_profile_revision -ne '2' -or
        (Invoke-CommandRpc world_advancement $different $firstKey).status -ne 'KEY_REUSED' -or
        (Invoke-CommandRpc world_advancement $different ([guid]::NewGuid().ToString())).status -ne 'STALE') {
        throw 'Advancement replay, payload identity, or profile CAS failed.'
    }
    $second = $first.Clone(); $second.expected_profile_revision = '2'; $second.advancement = 'NativeAddTwo'
    $outcomes = @(Invoke-CompetingCommands world_advancement $second | Sort-Object)
    if (($outcomes -join ',') -ne 'COMMITTED,STALE') { throw "Unexpected concurrent advancement outcomes $outcomes." }
    $otherChannel = Redeem $field 2 $secondWorker
    if ($otherChannel.epoch -ne '2' -or $otherChannel.profile_revision -ne '3' -or
        ($otherChannel.advancement_history -join ',') -ne 'NativeAddOne,NativeAddTwo' -or
        (Invoke-CommandRpc world_advancement $first $firstKey).status -ne 'CONFLICT') {
        throw 'Channel login lost order or admitted a retired session replay.'
    }
    $late = $second.Clone(); $late.expected_profile_revision = '3'; $late.advancement = 'NativeRetired'
    if ((Invoke-CommandRpc world_advancement $late ([guid]::NewGuid().ToString())).status -ne 'CONFLICT') {
        throw 'An old epoch could append with the current profile revision.'
    }
    Invoke-Postgres @('-c', "INSERT INTO pj_dungeon_instances(instance_id,dungeon_id,server_endpoint,state,expires_at,join_until,worker_incarnation) VALUES ('$instance','$dungeon','127.0.0.1:17982','READY',NOW()+interval '5 minutes',NOW()+interval '2 minutes','$dungeonWorker'); INSERT INTO pj_dungeon_members(instance_id,character_id,return_anchor) VALUES ('$instance','$character','{}');") | Out-Null
    $entered = Redeem $dungeon 1 $dungeonWorker @{dungeon_instance=$instance}
    if ($entered.epoch -ne '3' -or ($entered.advancement_history -join ',') -ne 'NativeAddOne,NativeAddTwo') {
        throw 'Dungeon admission did not restore the committed character history.'
    }
    $replace = $second.Clone(); $replace.session_epoch = $entered.epoch
    $replace.expected_profile_revision = $entered.profile_revision; $replace.advancement = 'NativeReplace'
    if ((Invoke-CommandRpc world_advancement $replace ([guid]::NewGuid().ToString())).status -ne 'COMMITTED') {
        throw 'Dungeon session could not commit the next advancement.'
    }
    Invoke-Postgres @('-c', "UPDATE pj_dungeon_instances SET cleared_at=NOW() WHERE instance_id='$instance';") | Out-Null
    $returned = Redeem $field 2 $secondWorker @{
        return_instance=$instance;return_character=$character;return_nonce=[guid]::NewGuid().ToString()
        return_expires=[DateTimeOffset]::UtcNow.ToUnixTimeSeconds()+55
    }
    $history = 'NativeAddOne,NativeAddTwo,NativeReplace'
    if ($returned.epoch -ne '4' -or $returned.profile_revision -ne '4' -or ($returned.advancement_history -join ',') -ne $history) {
        throw 'Dungeon return did not restore the full ordered history.'
    }
    $channelAfterReplace = Redeem $field 1 $firstWorker
    if ($channelAfterReplace.epoch -ne '5' -or ($channelAfterReplace.advancement_history -join ',') -ne $history) {
        throw 'A channel switch after replacement lost the earlier acquisition history.'
    }
    return @{character=$character;epoch=$channelAfterReplace.epoch;history=$history;worker=$firstWorker;zone=$field}
}

function Invoke-UnrealClaim([string]$Character, [string]$Mail, [string]$Key) {
    $environment = @{
        PROJECT_J_NAKAMA_HTTP_KEY = $nakamaKey
        PROJECT_J_TEST_MAIL_CHARACTER = $Character
        PROJECT_J_TEST_MAIL_ID = $Mail
        PROJECT_J_TEST_MAIL_KEY = $Key
    }
    $savedEnvironment = @{}
    foreach ($entry in $environment.GetEnumerator()) {
        $savedEnvironment[$entry.Key] = [Environment]::GetEnvironmentVariable($entry.Key)
        [Environment]::SetEnvironmentVariable($entry.Key, $entry.Value)
    }
    try {
        $report = Join-Path $scratch 'UnrealReport'
        $arguments = @("$root/Project_J.uproject", '-unattended', '-nop4', '-nosound', '-NullRHI', '-NoLiveCoding', '-NoDDCCleanup',
            "-UserDir=$scratch/UnrealUser", "-ABSLOG=$scratch/Unreal.log", "-ReportExportPath=$report",
            "-ini:Game:[/Script/Project_J.Project_JGatewaySubsystem]:GatewayUrl=$uri",
            '-TestExit=Automation Test Queue Empty', '-ExecCmds=Automation RunTests ProjectJ.MMO.Integration.NakamaRealMailClaim; Quit') + (Get-ProjectJFixtureHost -Mode Automation).Arguments
        $editor = Start-Process -FilePath $UnrealEditor -ArgumentList ($arguments | ForEach-Object { '"' + $_ + '"' }) -PassThru -WindowStyle Hidden
        $editor.WaitForExit()
        $result = Get-Content -Raw -LiteralPath (Join-Path $report 'index.json') | ConvertFrom-Json
        if ($editor.ExitCode -ne 0 -or $result.succeeded -ne 1 -or $result.failed -ne 0) {
            throw "Unreal Nakama integration failed. See $scratch/Unreal.log"
        }
    } finally {
        foreach ($entry in $savedEnvironment.GetEnumerator()) { [Environment]::SetEnvironmentVariable($entry.Key, $entry.Value) }
    }
}

function Invoke-ChannelRouting([string]$Account, [string]$Token) {
    $zone = 'LocalNativeRouting'
    $first = [guid]::NewGuid().ToString()
    $second = [guid]::NewGuid().ToString()
    $waiting = [guid]::NewGuid().ToString()
    Invoke-Postgres @('-c', "INSERT INTO pj_characters(character_id, account_id, char_name, class_id) VALUES ('$first', '$Account', 'Route primary', 'Test'), ('$second', '$Account', 'Route overflow', 'Test'), ('$waiting', '$Account', 'Route queue', 'Test');") | Out-Null
    foreach ($channel in 1..2) {
        $lease = @{ worker = [guid]::NewGuid().ToString(); zone = $zone; channel = $channel
            endpoint = "127.0.0.1:17993"; capacity = 1; population = 0; draining = $false }
        if ((Invoke-CommandRpc world_channel_heartbeat $lease '').status -ne 'OK') { throw 'Route fixture lease failed.' }
    }
    $route = @{ account_id = $Account; character_id = $first; zone = $zone; preferred_channel = 1 }
    $unauthorized = Invoke-HttpNoThrow "$uri/v2/rpc/j_world_channel_route?unwrap" 'Post' @{ Authorization = "Bearer $Token" } (New-RpcBody $route '') 8
    if ($unauthorized.StatusCode -lt 400) { throw 'A player token reached the server-only routing RPC.' }
    $primary = Invoke-CommandRpc world_channel_route $route ''
    $route.character_id = $second
    $direct = Request-WorldLogin $Token $second 1 $zone
    $overflow = Invoke-CommandRpc world_channel_route $route ''
    $route.character_id = $waiting
    $queued = Invoke-CommandRpc world_channel_route $route ''
    if ($primary.status -ne 'ROUTED' -or $primary.channel -ne 1 -or !$primary.ticket -or
        $direct.status -ne 'UNAVAILABLE' -or $overflow.status -ne 'ROUTED' -or $overflow.channel -ne 2 -or
        !$overflow.ticket -or $queued.status -ne 'QUEUED' -or $queued.position -ne 1) {
        throw 'Nakama HTTP routing failed to share reservations with direct login.'
    }
    $playerRoute = @{ character_id = $waiting; zone = $zone; channel = 1 }
    function Send-PlayerRoute {
        Invoke-RestMethod "$uri/v2/rpc/j_world_player_route?unwrap" -Method Post -Headers @{ Authorization = "Bearer $Token" } `
            -ContentType 'application/json' -Body ($playerRoute | ConvertTo-Json -Compress) -TimeoutSec 8
    }
    $head = Send-PlayerRoute
    if ($head.status -ne 'QUEUED' -or $head.position -ne 1 -or !$head.slot) { throw 'Player route did not return a FIFO slot.' }
    $playerRoute.slot = $head.slot
    if ((Send-PlayerRoute).slot -ne $head.slot) { throw 'Polling changed the queue slot.' }
    $playerRoute.cancel = $true
    if ((Send-PlayerRoute).status -ne 'CANCELLED') { throw 'Queue cancellation failed.' }
    $playerRoute.Remove('cancel')
    if ((Send-PlayerRoute).status -ne 'EXPIRED') { throw 'Stale poll resurrected a cancelled queue slot.' }
    $playerRoute.Remove('slot')
    $nextSlot = (Send-PlayerRoute).slot
    Invoke-Postgres @('-c', "DELETE FROM pj_world_login_tickets WHERE zone_id = '$zone' AND channel_id = 2;") | Out-Null
    if ((Request-WorldLogin $Token $second 2 $zone).status -ne 'UNAVAILABLE') { throw 'Exact login bypassed the FIFO queue.' }
    $playerRoute.slot = $nextSlot
    $admitted = Send-PlayerRoute
    if ($admitted.status -ne 'ROUTED' -or $admitted.channel -ne 2 -or !$admitted.ticket) { throw 'Queued player did not receive an overflow ticket.' }

    # Public region A -> B -> A uses routed admission and a fresh fenced session at each destination.
    # These are disposable service leases. The authored dungeon check below also runs actual UE servers.
    $traveler = [guid]::NewGuid().ToString()
    Invoke-Postgres @('-c', "INSERT INTO pj_characters(character_id, account_id, char_name, class_id) VALUES ('$traveler','$Account','Region traveler','Test');") | Out-Null
    $regions = @(
        @{zone='FieldNorth';channel=1;worker=[guid]::NewGuid().ToString();endpoint='127.0.0.1:17994';capacity=4;population=0;draining=$false},
        @{zone='FieldSouth';channel=1;worker=[guid]::NewGuid().ToString();endpoint='127.0.0.1:17995';capacity=4;population=0;draining=$false}
    )
    foreach ($region in $regions) {
        if ((Invoke-CommandRpc world_channel_heartbeat $region '').status -ne 'OK') { throw 'Public region lease failed.' }
    }
    $epoch = 0
    foreach ($region in @($regions[0],$regions[1],$regions[0])) {
        $playerRoute = @{character_id=$traveler;zone=$region.zone;channel=$region.channel}
        $hop = Send-PlayerRoute
        if ($hop.status -ne 'ROUTED' -or $hop.endpoint -ne $region.endpoint -or !$hop.ticket) { throw 'Public region route returned the wrong destination.' }
        $intent = @{ticket=$hop.ticket;zone=$region.zone;channel=$region.channel;worker=$region.worker}
        $session = Invoke-CommandRpc world_redeem_login $intent $hop.ticket
        ++$epoch
        if ($session.status -ne 'OK' -or $session.character -ne $traveler -or [long]$session.epoch -ne $epoch) { throw 'Public region transfer did not advance the character session.' }
        [long]$session.epoch
    }
}

function Invoke-GameLogin([string]$Character, [string]$AccessToken, [string]$ItemId, [switch]$Drain) {
    if (!$UnrealEditor) { throw 'VerifyGameLogin requires an existing Unreal Editor executable.' }
    $port = if ($Drain) { 17991 } else { 17989 }
    $channel = if ($Drain) { 4 } else { 1 }
    $role = if ($Drain) { 'Drain' } else { 'Login' }
    $map = '/Engine/Maps/Entry?game=/Script/Project_J.Project_JOnlineLoginFixture'
    $common = @("$root/Project_J.uproject", $map, '-unattended', '-nop4', '-nosound', '-NullRHI', '-NoLiveCoding', '-NoDDCCleanup',
        '-multihome=127.0.0.1', '-ProjectJOnlineLoginFixture') + $networkHost
    if ($Drain) { $common += '-ProjectJOnlineDrainFixture' }
    else { $common += '-ProjectJVerifyOnlineQuest' }
    $serverArgs = $common + @('-server', '-useperfthreads', "-port=$port", "-UserDir=$scratch/${role}Server", "-ABSLOG=$scratch/${role}Server.log",
        "-ProjectJOnlineOutboxPath=$scratch/${role}Outbox.sqlite",
        "-ini:Game:[/Script/Project_J.Project_JGatewaySubsystem]:GatewayUrl=$uri",
        '-ini:Game:[/Script/Project_J.Project_JNakamaServicePortSubsystem]:RuntimeMode=LocalDockerNakama',
        "-ini:Game:[/Script/Project_J.Project_JGameMode]:OnlineAdvertisedEndpoint=127.0.0.1:$port",
        "-ini:Game:[/Script/Project_J.Project_JGameMode]:OnlineChannelId=$channel")
    $health = 'http://127.0.0.1:17992/healthz'
    if ($Drain) { $serverArgs += '-ProjectJMetricsPort=17992' }
    $server = Start-ProcessWithEnv $UnrealEditor $serverArgs @{ PROJECT_J_NAKAMA_HTTP_KEY = $nakamaKey; PGPASSWORD = $null }
    $deadline = [DateTime]::UtcNow.AddSeconds(45)
    do {
        if ($server.HasExited -or [DateTime]::UtcNow -ge $deadline) { throw "Online Unreal server was not ready. See $scratch/${role}Server.log" }
        Start-Sleep -Milliseconds 300
        $registry = Invoke-CommandRpc world_channel_list @{ zone = 'Entry' } ''
        $channelListed = @($registry.channels | Where-Object channel_id -eq $channel).Count -eq 1
        $inService = !$Drain
        if ($Drain -and $channelListed) {
            # The channel lease can publish while the world is still loading and the metrics ticker is idle.
            try { $inService = (Invoke-HttpNoThrow $health 'Get' @{} $null 1).StatusCode -eq 200 } catch {}
        }
    } until ($channelListed -and $inService)
    $authProbe = Request-WorldLogin $AccessToken $Character $channel Entry
    if ($authProbe.status -ne 'OK') { throw "Online world credential preflight failed with status $($authProbe.status)." }
    if (!$Drain) {
        # Seed just the queue head. The real UE login must receive a position and poll for its ticket.
        $queueHead = [guid]::NewGuid().ToString()
        Invoke-Postgres @('-c', "INSERT INTO pj_characters(character_id,account_id,char_name,class_id) SELECT '$queueHead',account_id,'Queue head probe','Test' FROM pj_characters WHERE character_id='$Character'; INSERT INTO pj_world_login_queue(account_id,character_id,zone_id) SELECT account_id,character_id,'Entry' FROM pj_characters WHERE character_id='$queueHead';") | Out-Null
    }
    $clientArgs = $common + @('-game', $clientPacing, "-UserDir=$scratch/${role}Client", "-ABSLOG=$scratch/${role}Client.log",
        "-ini:Game:[/Script/Project_J.Project_JOnlineWorldSubsystem]:NakamaClientUrl=$uri")
    if ($RenderLoginClient -and !$Drain) {
        $clientArgs = @($clientArgs | Where-Object { $_ -ne '-NullRHI' }) +
            @('-d3d12','-RenderOffscreen','-windowed','-ResX=1280','-ResY=720',"-ProjectJQueueScreenshot=$scratch/LoginQueue.png")
    }
    $client = Start-ProcessWithEnv $UnrealEditor $clientArgs @{ PROJECT_J_NAKAMA_HTTP_KEY = $null; PGPASSWORD = $null; PROJECT_J_TEST_LOGIN_CHARACTER = $Character
        PROJECT_J_TEST_LOGIN_ACCESS = $AccessToken; PROJECT_J_TEST_LOGIN_ITEM = $ItemId; PROJECT_J_TEST_CHAT_TARGET = $queueHead }
    $drainingObserved = $false
    if (!$Drain) {
        $deadline = [DateTime]::UtcNow.AddSeconds(40)
        $clientLogPath = "$scratch/${role}Client.log"
        do {
            Start-Sleep -Milliseconds 200
            $queued = (Test-Path -LiteralPath $clientLogPath) -and (Select-String -LiteralPath $clientLogPath -SimpleMatch 'ONLINE_FIXTURE_QUEUE_POSITION 2' -Quiet)
        } until ($queued -or $client.HasExited -or [DateTime]::UtcNow -ge $deadline)
        Invoke-Postgres @('-c', "DELETE FROM pj_world_login_queue WHERE character_id='$queueHead' AND zone_id='Entry';") | Out-Null
        if (!$queued) { throw "UE did not observe its FIFO position. See $clientLogPath" }
    }
    if ($Drain) {
        $deadline = [DateTime]::UtcNow.AddSeconds(55)
        while (!$server.HasExited -and [DateTime]::UtcNow -lt $deadline) {
            try {
                $response = Invoke-HttpNoThrow $health 'Get' @{} $null 1
                if ($response.StatusCode -eq 503 -and (ConvertFrom-Json $response.Content).draining) {
                    $drainingObserved = $true
                    break
                }
            } catch {}
            Start-Sleep -Milliseconds 100
        }
    }
    $server.WaitForExit()
    $client.WaitForExit()
    if ($RenderLoginClient -and !$Drain -and !(Test-Path -LiteralPath "$scratch/LoginQueue.png")) {
        throw "Rendered queue frame missing. See $scratch/LoginClient.log"
    }
    if ($server.ExitCode -ne 0 -or $client.ExitCode -ne 0) {
        throw "Online fixture process failed. See $scratch/${role}Server.log and ${role}Client.log"
    }
    if ($Drain) {
        $drainLog = Get-Content -LiteralPath "$scratch/DrainServer.log" -Raw
        $clientLog = Get-Content -LiteralPath "$scratch/DrainClient.log" -Raw
        if (!$drainingObserved -or $drainLog -notmatch 'Graceful Server Drain started.*players=1' -or
            !$drainLog.Contains('ONLINE_DRAIN_AUTHORIZED_LOGOUT') -or
            !$drainLog.Contains('Graceful Server Drain completed (evacuated=1 outboxSettled=1)') -or
            !$clientLog.Contains('ONLINE_DRAIN_CLIENT_POSSESSED') -or !$clientLog.Contains('ONLINE_DRAIN_CLIENT_DISCONNECTED') -or
            !$clientLog.Contains('ONLINE_DRAIN_CLIENT_IDLE')) {
            throw "Connected-player drain failed. See $scratch/DrainServer.log and DrainClient.log"
        }
    } elseif (!(Select-String -LiteralPath "$scratch/LoginClient.log" -SimpleMatch 'ONLINE_FIXTURE_INVENTORY_REPLICATED' -Quiet)) {
        throw "Replicated inventory failed. See $scratch/LoginClient.log"
    } elseif ((Invoke-Postgres @('-c', "SELECT EXISTS(SELECT 1 FROM pj_social_relations WHERE owner_char_id='$Character' AND target_char_id='$queueHead' AND relation_type='BLOCKED');")) -ne 't' -or
        !(Select-String -LiteralPath "$scratch/LoginClient.log" -SimpleMatch 'ONLINE_FIXTURE_CHAT_BLOCK_ROUND_TRIP' -Quiet)) {
        throw 'The client did not complete block, unblock and re-block through the authoritative server.'
    }
}

function Invoke-GameChat([string]$Sender, [string]$SenderToken, [string]$Receiver, [string]$ReceiverToken) {
    if (!$UnrealEditor) { throw 'VerifyGameChat requires an existing Unreal Editor executable.' }
    $listing = [guid]::NewGuid().ToString()
    $vendor = [guid]::NewGuid().ToString()
    $goods = [guid]::NewGuid().ToString()
    $chatGuild = [guid]::NewGuid().ToString()
    # Only the disposable test DB gets this witness. A successful local
    # delivery alone cannot prove the durable roster authorized it.
    $setupMarket = @"
INSERT INTO pj_guilds(guild_id,guild_name,master_char_id) VALUES ('$chatGuild','RelayTest','$Sender');
INSERT INTO pj_guild_members(guild_id,character_id,rank_tier) VALUES
    ('$chatGuild','$Sender',3),('$chatGuild','$Receiver',1);
CREATE UNLOGGED TABLE fixture_guild_delivery (sender UUID, recipient UUID, author UUID, member UUID);
CREATE RULE fixture_record_guild AS ON INSERT TO pj_chat_transit
    WHERE NEW.guild='$chatGuild' AND NEW.body='Guild'
    DO ALSO INSERT INTO fixture_guild_delivery VALUES(NEW.sender,NEW.recipient,NEW.sender_membership,NEW.recipient_membership);
INSERT INTO pj_characters(character_id,account_id,char_name,class_id)
    SELECT '$vendor',account_id,'Chat vendor','GreatSword' FROM pj_characters WHERE character_id='$Sender';
INSERT INTO pj_inventory_items(item_instance_id,owner_character_id,owner_scope,definition_id)
    VALUES('$goods','$vendor','AUCTION_ESCROW','HealthPotion');
INSERT INTO pj_auction_listings(listing_id,seller_char_id,item_instance_id,definition_id,buyout_price,expires_at)
    VALUES('$listing','$vendor','$goods','HealthPotion',10,now()+interval '30 minutes');
INSERT INTO pj_currency_balances(owner_id,currency_code,balance) VALUES('$Sender','GOLD',10);
"@
    Invoke-Postgres @('-c',$setupMarket) | Out-Null
    $channel = 5
    $port = 17993
    $map = '/Engine/Maps/Entry?game=/Script/Project_J.Project_JOnlineLoginFixture'
    $common = @("$root/Project_J.uproject", $map, '-unattended', '-nop4', '-nosound', '-NullRHI', '-NoLiveCoding', '-NoDDCCleanup',
        '-multihome=127.0.0.1',
        '-ProjectJOnlineLoginFixture', '-ProjectJOnlineChatFixture', '-ProjectJMarketFixture', '-ProjectJChatRelay', '-ExecCmds=t.MaxFPS 30') + $networkHost
    $serverArgs = $common + @('-server', '-useperfthreads', "-port=$port", "-UserDir=$scratch/ChatServer", "-ABSLOG=$scratch/ChatServer.log",
        "-ProjectJChatSender=$Sender", "-ProjectJChatReceiver=$Receiver", "-ProjectJOnlineOutboxPath=$scratch/ChatOutbox.sqlite",
        '-ProjectJHosted')
    $children = @()
    try {
        $server = Start-ProcessWithEnv $UnrealEditor $serverArgs @{ PROJECT_J_NAKAMA_HTTP_KEY = $nakamaKey; PGPASSWORD = $null
            PROJECT_J_GATEWAY_URL = $uri; PROJECT_J_CHANNEL = "$channel"; PROJECT_J_ENDPOINT = "127.0.0.1:$port" }
        $children += $server
        $deadline = [DateTime]::UtcNow.AddSeconds(90)
        do {
            if ($server.HasExited -or [DateTime]::UtcNow -ge $deadline) { throw "Chat server was not ready. See $scratch/ChatServer.log" }
            Start-Sleep -Milliseconds 300
            $registry = Invoke-CommandRpc world_channel_list @{ zone = 'Entry' } ''
        } until (@($registry.channels | Where-Object channel_id -eq $channel).Count -eq 1)
        foreach ($peer in @(@{ Role = 'ChatSender'; Character = $Sender; Token = $SenderToken },
                            @{ Role = 'ChatReceiver'; Character = $Receiver; Token = $ReceiverToken })) {
            $clientArgs = $common + @('-game', "-UserDir=$scratch/$($peer.Role)", "-ABSLOG=$scratch/$($peer.Role).log",
                "-ini:Game:[/Script/Project_J.Project_JOnlineWorldSubsystem]:NakamaClientUrl=$uri")
            $client = Start-ProcessWithEnv $UnrealEditor $clientArgs @{ PROJECT_J_NAKAMA_HTTP_KEY = $null; PGPASSWORD = $null
                PROJECT_J_TEST_LOGIN_CHARACTER = $peer.Character; PROJECT_J_TEST_LOGIN_ACCESS = $peer.Token
                PROJECT_J_TEST_CHAT_SENDER = $Sender; PROJECT_J_TEST_LISTING = $listing }
            $children += $client
            $null = $client.Handle
        }
        $serverLogPath = Join-Path $scratch 'ChatServer.log'
        $startupTime = [System.Diagnostics.Stopwatch]::StartNew()
        do {
            if (($children | Where-Object HasExited) -or $startupTime.Elapsed.TotalSeconds -ge 120) {
                throw "Both chat clients did not become ready in the same world. See $scratch/Chat*.log"
            }
            Start-Sleep -Milliseconds 200
            $chatStarted = (Test-Path -LiteralPath $serverLogPath) -and
                (Select-String -LiteralPath $serverLogPath -SimpleMatch 'ONLINE_CHAT_SAME_WORLD_STARTED' -Quiet)
        } until ($chatStarted)
        # A simulated second worker sends an addressed whisper to the live UE poller.
        $peerWorker = [guid]::NewGuid().ToString()
        $heartbeat = @{ zone='RelaySmoke';channel=1;worker=$peerWorker;population=1;capacity=2;endpoint='127.0.0.1:17994';draining=$false }
        if ((Invoke-CommandRpc world_channel_heartbeat $heartbeat '').status -ne 'OK' -or
            (Invoke-CommandRpc world_chat_receive @{worker=$peerWorker} '').status -ne 'OK') { throw 'Chat peer registration failed' }
        Invoke-Postgres @('-c',"UPDATE pj_characters SET session_epoch=1,chat_worker='$peerWorker',chat_epoch=1 WHERE character_id='$vendor';") | Out-Null
        $relay = @{worker=$peerWorker;character_id=$vendor;session_epoch='1';kind='whisper';target=$Sender;message='RelaySmoke'}
        if ((Invoke-CommandRpc world_chat_send $relay ([guid]::NewGuid().ToString())).status -ne 'OK') { throw 'Relay admission failed' }
        $exerciseTime = [System.Diagnostics.Stopwatch]::StartNew()
        while ($children | Where-Object { !$_.HasExited }) {
            if (($children | Where-Object { $_.HasExited -and $_.ExitCode -ne 0 }) -or $exerciseTime.Elapsed.TotalSeconds -ge 90) {
                throw "The two-client chat exchange failed or timed out. See $scratch/Chat*.log"
            }
            Start-Sleep -Milliseconds 200
        }
        if ($children | Where-Object ExitCode -ne 0) { throw "A chat process failed. See $scratch/Chat*.log" }
        $senderLog = Get-Content -LiteralPath "$scratch/ChatSender.log" -Raw
        $receiverLog = Get-Content -LiteralPath "$scratch/ChatReceiver.log" -Raw
        if ($senderLog -notmatch 'ONLINE_MARKET_UI_PURCHASED' -or $senderLog -notmatch 'ONLINE_CHAT_RELAY_RECEIVED' -or
            $receiverLog -match 'ONLINE_CHAT_RELAY_RECEIVED' -or
            (Invoke-Postgres @('-c',"SELECT count(*) FROM pj_mail_messages WHERE recipient_char_id='$Sender' AND attached_item_id='$goods'")) -ne '1') {
            throw 'Missing market purchase, single mail delivery or directed cross-worker receipt.'
        }
        Write-Output 'UE market page, confirmed purchase, single mail delivery and addressed peer relay passed.'
        $received = '(?m)ONLINE_CHAT_WORLD_RECEIVED (Before|WhileBlocked|After)\s*$'
        $senderMessages = ([regex]::Matches($senderLog, $received) | ForEach-Object { $_.Groups[1].Value }) -join ','
        $receiverMessages = ([regex]::Matches($receiverLog, $received) | ForEach-Object { $_.Groups[1].Value }) -join ','
        if ($senderMessages -ne 'Before,WhileBlocked,After' -or $receiverMessages -ne 'Before,After' -or
            $senderLog -notmatch 'ONLINE_CHAT_INDEXED_ROUTES commerce=1' -or $receiverLog -notmatch 'ONLINE_CHAT_INDEXED_ROUTES commerce=1' -or
            $receiverLog -notmatch '(?s)ONLINE_CHAT_ACK Block.*ONLINE_CHAT_MUTED_CHECKPOINT.*ONLINE_CHAT_ACK Unblock' -or
            !(Select-String -LiteralPath "$scratch/ChatServer.log" -SimpleMatch 'ONLINE_CHAT_SAME_WORLD_COMPLETE' -Quiet)) {
            throw "World chat receipt or block/unblock evidence was incomplete. See $scratch/Chat*.log"
        }
        $blockRemains = Invoke-Postgres @('-c', "SELECT EXISTS (SELECT 1 FROM pj_social_relations WHERE owner_char_id='$Receiver' AND target_char_id='$Sender' AND relation_type='BLOCKED');")
        if ($blockRemains -ne 'f') { throw 'The chat fixture unblock did not clear the durable relation.' }
        $witness = @"
SELECT count(*)=2 AND count(DISTINCT d.recipient)=2 AND
       bool_and(a.character_id IS NOT NULL AND b.character_id IS NOT NULL AND d.sender='$Sender')
FROM fixture_guild_delivery d
LEFT JOIN pj_guild_members a ON a.guild_id='$chatGuild' AND a.character_id=d.sender AND a.membership_id=d.author
LEFT JOIN pj_guild_members b ON b.guild_id='$chatGuild' AND b.character_id=d.recipient AND b.membership_id=d.member;
"@
        if ((Invoke-Postgres @('-c',$witness)) -ne 't') {
            throw 'Expected exactly one DB-authorized guild recipient and one sender echo.'
        }
        Write-Output 'DB-authorized guild route and sender echo passed.'
    } finally {
        foreach ($child in $children) {
            if (!$child.HasExited) { Stop-Process -InputObject $child; $child.WaitForExit() }
            $child.Dispose()
        }
    }
}

function Test-IndependentRegionAdmission([string]$Account, [string]$Traveler) {
    # Hold a real admission uncommitted on the west worker. The east worker
    # must route a different player while the west FIFO lock is still held.
    $app = 'region-' + [guid]::NewGuid().ToString('N')
    $other = [guid]::NewGuid().ToString()
    $west = @"
BEGIN;
SELECT pj_player_channel_route(external_sub,'$Traveler','Entry',1,NULL,false)->>'status'
FROM pj_accounts WHERE account_id='$Account';
SELECT pg_sleep(3);
ROLLBACK;
"@
    $east = @"
BEGIN;
SET LOCAL lock_timeout='500ms';
INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
    VALUES ('$other','$Account','East probe','GreatSword',1);
INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
    SELECT '$other',zone_id,channel_id,incarnation,1,'{}'::jsonb FROM pj_world_channels WHERE zone_id='Entry' AND channel_id=2;
SELECT pj_player_channel_route(external_sub,'$other','Entry',1,NULL,false)->>'channel'
FROM pj_accounts WHERE account_id='$Account';
SELECT pg_try_advisory_xact_lock(hashtextextended('pj_world_login_queue:Entry:1',0));
ROLLBACK;
"@
    $holder = Start-ProcessWithEnv $psql @('-h','127.0.0.1','-p',"$PostgresPort",'-U','project_j','-d','postgres',
        '-X','-qAt','-v','ON_ERROR_STOP=1','-c',$west) @{PGAPPNAME=$app}
    try {
        $deadline = [DateTime]::UtcNow.AddSeconds(6)
        do {
            if ($holder.HasExited -or [DateTime]::UtcNow -gt $deadline) { throw 'No concurrent west transaction.' }
            $held = Invoke-Postgres @('-c',"SELECT EXISTS(SELECT FROM pg_stat_activity WHERE application_name='$app' AND wait_event='PgSleep');")
        } until ($held -eq 't')
        $route = @(Invoke-Postgres @('-q','-c',$east))
        if (($route -join ',') -ne '2,f') { throw 'East admission did not complete under the west FIFO lock.' }
        $holder.WaitForExit()
        if ($holder.ExitCode -ne 0) { throw 'Concurrent west transaction failed.' }
        Write-Host 'East login routed with a live west admission transaction.'
    } finally {
        $holder.WaitForExit()
        $holder.Dispose()
    }
}

function Test-OpposingBoundaryReservations {
    # A separate zone in this disposable DB lets both connections overlap
    # without introducing synthetic players into the UE traveler cohort.
    $tag = [guid]::NewGuid().ToString('N')
    $west = [guid]::NewGuid().ToString()
    $east = [guid]::NewGuid().ToString()
    $a = [guid]::NewGuid().ToString()
    $b = [guid]::NewGuid().ToString()
    $origin = "jsonb_build_object('x',-150,'y',0,'z',80,'yaw',0)"
    $target = "jsonb_build_object('x',125,'y',0,'z',80,'yaw',0)"
    $left = "jsonb_build_object('zone','Opposing','channel',11,'worker','$west','endpoint','127.0.0.1:7791','population',1,'capacity',10,'draining',false,'region_version',1,'population_seq','1')"
    $right = "($left || jsonb_build_object('channel',12,'worker','$east','endpoint','127.0.0.1:7792'))"
    Invoke-Postgres @('-c',@"
INSERT INTO pj_accounts(account_id,external_sub) VALUES('$a','race-a'),('$b','race-b');
INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
    VALUES('$a','$a','RaceAlpha','Test',1),('$b','$b','RaceBeta','Test',1);
INSERT INTO pj_world_regions(zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z,is_entry)
    VALUES('Opposing',11,-5000,-5000,0,5000,-150,0,80,true),('Opposing',12,0,-5000,5000,5000,125,0,80,false);
SELECT pj_region_heartbeat($left);
SELECT pj_region_heartbeat($right);
INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
    VALUES('$a','Opposing',11,'$west',1,$origin),('$b','Opposing',12,'$east',1,$target);
"@) | Out-Null
    $outbound = "pj_region_transfer_coordinated(gen_random_uuid(),$left || jsonb_build_object('action','prepare','character_id','$a','session_epoch','1','position',$target))"
    $inbound = "pj_region_transfer_coordinated(gen_random_uuid(),$right || jsonb_build_object('action','prepare','character_id','$b','session_epoch','1','position',$origin))"
    $argsBase = @('-h','127.0.0.1','-p',"$PostgresPort",'-U','project_j','-d','postgres','-X','-qAt','-v','ON_ERROR_STOP=1','-c')
    $first = Start-ProcessWithEnv $psql ($argsBase + "BEGIN; SELECT $outbound->>'status'; SELECT pg_sleep(3); COMMIT;") @{PGAPPNAME="donor-$tag"}
    $second = $null
    try {
        $until = [DateTime]::UtcNow.AddSeconds(6)
        do {
            if ($first.HasExited -or [DateTime]::UtcNow -ge $until) { throw 'Missing uncommitted outbound reservation.' }
            $ready = Invoke-Postgres @('-c',"SELECT EXISTS(SELECT FROM pg_stat_activity WHERE application_name='donor-$tag' AND wait_event='PgSleep');")
        } until ($ready -eq 't')
        $reverse = "SET statement_timeout='6s'; DO `$`$ BEGIN IF $inbound->>'reason' IS DISTINCT FROM 'BOUNDARY_ARRIVAL' THEN RAISE EXCEPTION 'Opposing transfer accepted'; END IF; END `$`$;"
        $second = Start-ProcessWithEnv $psql ($argsBase + $reverse) @{PGAPPNAME="receiver-$tag"}
        do {
            $blocked = Invoke-Postgres @('-c',"SELECT EXISTS(SELECT FROM pg_stat_activity a JOIN pg_stat_activity b ON a.pid=ANY(pg_blocking_pids(b.pid)) WHERE a.application_name='donor-$tag' AND b.application_name='receiver-$tag');")
        } until ($blocked -eq 't' -or $first.HasExited -or $second.HasExited -or [DateTime]::UtcNow -ge $until)
        $first.WaitForExit()
        $second.WaitForExit()
        $outcome = Invoke-Postgres @('-c',"SELECT count(*) FROM pj_region_sessions WHERE zone_id='Opposing' AND session_epoch=1 AND ((character_id='$a' AND pending_ticket IS NOT NULL) OR (character_id='$b' AND pending_ticket IS NULL));")
        if ($blocked -ne 't' -or $first.ExitCode -ne 0 -or $second.ExitCode -ne 0 -or $outcome -ne '2') {
            throw 'Opposing reservations did not serialize to a single pending owner.'
        }
        Write-Host 'Two concurrent PostgreSQL crossing requests yielded one reservation.'
    } finally {
        foreach ($child in @($first,$second)) { if ($child) { $child.WaitForExit(); $child.Dispose() } }
    }
}

function Request-FixtureRegionCut([switch]$AllowRecovery) {
    # A live frame can hold the shared layout lock. Only this exact refusal
    # proves that no plan has been created and a new attempt is safe.
    $limit = if ($AllowRecovery) { ',1' } else { '' }
    $sql = "SELECT pj_begin_live_region_cut('Entry',1,2,'x',-100,0,0$limit)::text;"
    for ($attempt = 1; $attempt -le 6; ++$attempt) {
        $reply = (Invoke-Postgres @('-c',$sql)) | ConvertFrom-Json
        if ($reply.status -cne 'BUSY' -or $reply.reason -cne 'LAYOUT_IN_USE') { return $reply }
        if ($attempt -lt 6) { Start-Sleep -Milliseconds (Get-Random -Minimum 30 -Maximum 140) }
    }
    throw 'Live cut could not acquire the layout lock after six attempts.'
}

function Invoke-BoundaryRoundTrip([string]$Account, [string]$AccessToken) {
    $traveler = [guid]::NewGuid().ToString()
    $westSpawn = if ($VerifyRollingRegion) { -3000 } else { -200 }
    $eastSpawn = if ($VerifyRollingRegion) { 5000 } else { 200 }
    $layout = @"
INSERT INTO pj_characters(character_id,account_id,char_name,class_id)
    VALUES ('$traveler','$Account','Boundary traveler','GreatSword');
INSERT INTO pj_world_regions(zone_id,channel_id,min_x,min_y,max_x,max_y,spawn_x,spawn_y,spawn_z,is_entry)
    VALUES ('Entry',1,-10000,-5000,0,5000,$westSpawn,0,5000,true),('Entry',2,0,-5000,10000,5000,$eastSpawn,0,5000,false);
"@
    Invoke-Postgres @('-c',$layout) | Out-Null
    $common = @("$root/Project_J.uproject", '/Engine/Maps/Entry?game=/Script/Project_J.Project_JOnlineLoginFixture',
        '-unattended','-nop4','-nosound','-NullRHI','-NoLiveCoding','-NoDDCCleanup',
        '-ProjectJOnlineLoginFixture','-ProjectJBoundaryFixture','-multihome=127.0.0.1','-ExecCmds=t.MaxFPS 30') + $networkHost
    if ($VerifyBoundaryContinuity) { $common += '-ProjectJBoundaryContinuityFixture' }
    if ($VerifyRollingRegion) {
        Invoke-Postgres @('-c',"INSERT INTO pj_region_corridors(zone_id,receiver,donor,axis,direction,limit_cm,step_cm) VALUES('Entry',1,2,'x',1,1800,2000);") | Out-Null
        $common += @('-ProjectJRegionApproach','-ProjectJRollingRegionFixture','-ProjectJRegionEngagement')
    }
    $children = @()
    try {
        foreach ($channel in 1..2) {
            $port = 17995 + $channel
            $visits = 3 - $channel
            $serverArgs = $common + @('-ProjectJHosted','-ProjectJRegionWorker','-server', '-useperfthreads',"-port=$port",
                "-ProjectJPublicVisits=$visits","-UserDir=$scratch/Boundary$channel","-ABSLOG=$scratch/Boundary$channel.log",
                "-ProjectJOnlineOutboxPath=$scratch/Boundary$channel.sqlite")
            if ($VerifyOccupiedPressure -and $channel -eq 1) { $serverArgs += '-ProjectJRegionPressureFixture' }
            if ($VerifyBoundaryContinuity) { $serverArgs += @('-ProjectJRegionBoundary','-FORCELOGFLUSH') }
            $children += Start-ProcessWithEnv $UnrealEditor $serverArgs @{ PROJECT_J_NAKAMA_HTTP_KEY=$nakamaKey; PGPASSWORD=$null
                PROJECT_J_GATEWAY_URL=$uri; PROJECT_J_CHANNEL="$channel"; PROJECT_J_ENDPOINT="127.0.0.1:$port" }
        }
        # A first publication alone cannot prove that the worker renews its
        # lease. Check renewal before timing the independent frame exchange.
        $renewal = if ($VerifyBoundaryContinuity) { 'AND population_seq>1' } else { '' }
        $deadline = [DateTime]::UtcNow.AddSeconds(90)
        do {
            if (($children.HasExited -contains $true) -or [DateTime]::UtcNow -ge $deadline) {
                $progress = Invoke-Postgres @('-c',"SELECT string_agg(channel_id::text||':'||population_seq,',') FROM pj_world_channels WHERE zone_id='Entry';")
                throw "Region servers were not ready (channel:heartbeat $progress). See $scratch/Boundary*.log"
            }
            Start-Sleep -Milliseconds 350
            $leases = Invoke-Postgres @('-c',"SELECT count(*) FROM pj_world_channels WHERE zone_id='Entry' AND channel_id IN (1,2) AND leased_until>clock_timestamp() AND NOT draining $renewal;")
        } until ($leases -eq '2')
        Test-IndependentRegionAdmission $Account $traveler
        if ($VerifyBoundaryContinuity) {
            # Initial publication can precede the first game tick. Require
            # both worker loops and the neighbor exchange to be live first.
            $deadline = [DateTime]::UtcNow.AddSeconds(35)
            $probe = "SELECT string_agg(w.channel_id::text||':'||w.population_seq||':'||COALESCE(f.seq,0),',' ORDER BY w.channel_id) FROM pj_world_channels w LEFT JOIN pj_region_boundary_frames f USING(zone_id,channel_id) WHERE w.zone_id='Entry' AND w.channel_id IN (1,2);"
            do {
                $ready = Invoke-Postgres @('-c',"SELECT count(*) FROM pj_world_channels w JOIN pj_region_boundary_frames f USING(zone_id,channel_id) WHERE w.zone_id='Entry' AND w.channel_id IN (1,2) AND w.population_seq>1 AND f.generation=0 AND f.worker=w.incarnation AND f.expires_at>clock_timestamp();")
                if ($children.HasExited -contains $true -or [DateTime]::UtcNow -gt $deadline) {
                    throw "Missing active lease/neighbor exchanges ($(Invoke-Postgres @('-c',$probe))). See $scratch/Boundary*.log"
                }
                if ($ready -ne '2') { Start-Sleep -Milliseconds 250 }
            } until ($ready -eq '2')
            Write-Host "Worker heartbeat + boundary frame sequences $(Invoke-Postgres @('-c',$probe))"
            if (!$VerifyRollingRegion) {
                # Exercise the real donor's release check with an offline recovery
                # inside the strip, separate from the active round-trip traveler.
                $saved = [guid]::NewGuid().ToString()
                $point = "jsonb_build_object('x',-50,'y',0,'z',5000,'yaw',0)"
                Invoke-Postgres @('-c',@"
INSERT INTO pj_characters(character_id,account_id,char_name,class_id,session_epoch)
    VALUES ('$saved','$Account','Boundary recovery','GreatSword',9);
INSERT INTO pj_region_sessions(character_id,zone_id,channel_id,worker,session_epoch,position)
    SELECT '$saved','Entry',1,incarnation,9,$point FROM pj_world_channels WHERE zone_id='Entry' AND channel_id=1;
"@) | Out-Null
                $blocked = Request-FixtureRegionCut
                if ($blocked.status -cne 'BUSY' -or $blocked.reason -cne 'RECOVERY_IN_STRIP') {
                    throw "Unapproved recovery move was not refused ($blocked)"
                }
                $cut = Request-FixtureRegionCut -AllowRecovery
                if ($cut.status -cne 'PENDING' -or !$cut.cut_id) { throw "Live cut rejected ($cut)" }
                $deadline = [DateTime]::UtcNow.AddSeconds(25)
                do {
                    Start-Sleep -Milliseconds 350
                    $state = Invoke-Postgres @('-c',"SELECT state FROM pj_region_live_cuts WHERE zone_id='Entry' AND cut_id='$($cut.cut_id)';")
                    if ($children.HasExited -contains $true -or $state -notin 'PENDING','APPLIED' -or [DateTime]::UtcNow -ge $deadline) {
                        $ack = Invoke-Postgres @('-c',"SELECT donor_ready,receiver_ready FROM pj_region_live_cuts WHERE zone_id='Entry';")
                        throw "Live cut not applied ($state, ACK $ack, sequences $(Invoke-Postgres @('-c',$probe))). See $scratch"
                    }
                } until ($state -eq 'APPLIED')
                $ready = Invoke-Postgres @('-c',"SELECT count(*) FROM pj_world_regions WHERE zone_id='Entry' AND layout_generation=1 AND ((channel_id=1 AND max_x=-100) OR (channel_id=2 AND min_x=-100));")
                if ($ready -ne '2') { throw 'The two new region halves disagree.' }
                $moved = Invoke-Postgres @('-c',"SELECT count(*) FROM pj_region_sessions s JOIN pj_region_live_cuts c USING(zone_id) WHERE s.character_id='$saved' AND s.channel_id=2 AND s.worker IS NULL AND s.session_epoch=9 AND s.position=$point AND c.recoveries_moved=1 AND c.recovery_plan IS NULL;")
                if ($moved -ne '1') { throw 'Offline recovery was not transferred intact.' }
                Write-Host 'Live UE workers moved the shared edge to -100cm at generation 1.'
            }
        }
        $clientArgs = $common + @('-game', "-UserDir=$scratch/BoundaryClient","-ABSLOG=$scratch/BoundaryClient.log",
            "-ini:Game:[/Script/Project_J.Project_JOnlineWorldSubsystem]:NakamaClientUrl=$uri")
        $children += Start-ProcessWithEnv $UnrealEditor $clientArgs @{ PROJECT_J_TEST_LOGIN_CHARACTER=$traveler
            PROJECT_J_TEST_LOGIN_ACCESS=$AccessToken; PROJECT_J_NAKAMA_HTTP_KEY=$null; PGPASSWORD=$null }
        if ($VerifyRollingRegion) {
            $deadline = [DateTime]::UtcNow.AddSeconds(155)
            do {
                if ($children.HasExited -contains $true -or [DateTime]::UtcNow -gt $deadline) {
                    throw "No continuous traversal with a confirmed checkpoint on the new strip. See $scratch/Boundary*.log"
                }
                Start-Sleep -Milliseconds 500
                $settled = Invoke-Postgres @('-c',@"
SELECT EXISTS(SELECT FROM pj_region_sessions s JOIN pj_region_live_cuts c USING(zone_id)
    JOIN pj_world_regions r ON r.zone_id=s.zone_id AND r.channel_id=s.channel_id
    WHERE s.character_id='$traveler' AND s.channel_id=1 AND s.session_epoch=1 AND s.pending_ticket IS NULL
      AND s.checkpoint_seq>0 AND abs((s.position->>'x')::float8-1400)<1
      AND c.state='APPLIED' AND c.expires_at<=clock_timestamp() AND r.max_x=1800 AND r.layout_generation=1);
"@)
            } until ($settled -eq 't')
            # Reverse the move under occupancy, not until the old lease barrier
            # has elapsed. The server must hand over the active character.
            foreach ($attempt in 1..6) {
                $policy = if ($VerifyOccupiedPressure) {
                    "SELECT pj_start_region_balance('Entry',1,2,'x',-100,1,1,1,1,3000,1500,90,2)::text;"
                } else { "SELECT pj_begin_occupied_region_cut('Entry',1,2,'x',-100,1,1,1,1)::text;" }
                $plan = (Invoke-Postgres @('-c',$policy)) | ConvertFrom-Json
                if ($plan.status -ne 'BUSY' -or $plan.reason -ne 'LAYOUT_IN_USE') { break }
                Start-Sleep -Milliseconds (Get-Random -Minimum 30 -Maximum 140)
            }
            $expected = if ($VerifyOccupiedPressure) { 'PROBING' } else { 'PENDING' }
            if ($plan.status -ne $expected -or !$plan.cut_id) { throw "Occupied shift refused ($plan)" }
        }
        $deadline = [DateTime]::UtcNow.AddSeconds(165)
        do {
            foreach ($child in $children) {
                if (($child.HasExited -and $child.ExitCode -ne 0) -or [DateTime]::UtcNow -ge $deadline) {
                    throw "Region fixture failed. See $scratch/Boundary*.log"
                }
            }
            Start-Sleep -Milliseconds 350
        } until ($children.HasExited -notcontains $false)
        $west = Get-Content -Raw "$scratch/Boundary1.log"
        $east = Get-Content -Raw "$scratch/Boundary2.log"
        if ($VerifyBoundaryContinuity -and (($west + $east) -match 'HTTP request timed out[^\r\n]*j_world_channel_heartbeat')) {
            throw "A worker timed out while publishing its lease. See $scratch/Boundary*.log"
        }
        $client = Get-Content -Raw "$scratch/BoundaryClient.log"
        if (($west, $east, $client) -match 'LogIrisRpc: Error:') {
            throw "A boundary crossing rejected an RPC. See $scratch/Boundary*.log"
        }
        if ($VerifyRollingRegion) {
            $complete = Invoke-Postgres @('-c',"SELECT count(*) FROM pj_region_live_cuts c JOIN pj_world_regions r USING(zone_id) WHERE c.cut_id='$($plan.cut_id)' AND c.state='APPLIED' AND c.active_moved=1 AND c.receiver_synced AND r.layout_generation=2 AND ((r.channel_id=1 AND r.max_x=-100) OR (r.channel_id=2 AND r.min_x=-100));")
            if ($VerifyOccupiedPressure) {
                $pressure = Invoke-Postgres @('-c',"SELECT pressure::text FROM pj_region_live_cuts WHERE cut_id='$($plan.cut_id)' AND state='APPLIED';") | ConvertFrom-Json
                if ($plan.edge_cm -ne -100 -or $plan.candidate_count -ne 1 -or $plan.recovery_count -ne 1) {
                    throw 'Pressure planner did not select the expected occupied strip.'
                }
                if ($pressure.streak -lt 3 -or $pressure.donor.p95_us -lt 3000 -or $pressure.receiver.p95_us -ge 3000 -or
                    ($pressure.donor.p95_us - $pressure.receiver.p95_us) -lt 1500) { throw 'Unproven occupied pressure transfer.' }
                $script:verifiedRegionPressure = $pressure
            }
            if ($complete -ne '2' -or $west -notmatch 'ROLLING_REGION_WALK_OK channel=1 epoch=1 x=1400\.0' -or
                $east -notmatch 'BOUNDARY_ARRIVAL channel=2 epoch=3 x=1400\.0' -or
                $east -notmatch 'BOUNDARY_CONTINUITY channel=2 epoch=3 x=-125\.0 ' -or
                $west -notmatch 'BOUNDARY_ARRIVAL channel=1 epoch=4 x=-500\.0') {
                throw "Missing connected traversal, occupied handoff or return. See $scratch/Boundary*.log"
            }
        } elseif ($VerifyBoundaryContinuity -and (
            $west -notmatch 'BOUNDARY_CONTINUITY channel=1 epoch=1 x=125\.0 ' -or
            $east -notmatch 'BOUNDARY_CONTINUITY channel=2 epoch=2 x=-125\.0 ' -or
            $east -notmatch 'BOUNDARY_ARRIVAL channel=2 epoch=2 x=350\.0' -or
            $west -notmatch 'BOUNDARY_ARRIVAL channel=1 epoch=3 x=-350\.0')) {
            throw "Missing continuous shallow crossing or deep transfer. See $scratch/Boundary*.log"
        }
        $route = Invoke-Postgres @('-c',"SELECT session_epoch || ':' || channel_id FROM pj_region_sessions WHERE character_id='$traveler' AND zone_id='Entry';")
        $eastEpoch = if ($VerifyRollingRegion) { 3 } else { 2 }
        $returnEpoch = $eastEpoch + 1
        if ($west -notmatch 'BOUNDARY_ARRIVAL channel=1 epoch=1 ' -or $east -notmatch "BOUNDARY_ARRIVAL channel=2 epoch=$eastEpoch " -or
            $west -notmatch "BOUNDARY_ARRIVAL channel=1 epoch=$returnEpoch " -or $client -notmatch 'BOUNDARY_ROUND_TRIP_COMPLETE' -or
            $client -notmatch 'BOUNDARY_CLIENT_IDLE' -or [regex]::Matches($client, 'BOUNDARY_POSSESSED').Count -ne 3 -or $route -ne "${returnEpoch}:1") {
            throw "Missing authority, possession or position evidence. See $scratch/Boundary*.log"
        }
    } finally {
        foreach ($child in $children) {
            if (!$child.HasExited) { Stop-Process -InputObject $child; $child.WaitForExit() }
            $child.Dispose()
        }
    }
}

function Invoke-PublicRegionTravel([string]$Character, [string]$AccessToken) {
    if (!$UnrealEditor) { throw 'Public region travel requires the local Unreal executable.' }
    $regions = @(
        @{zone='Test_MMO_Sandbox';map='/Game/Maps/Test_MMO_Sandbox';port=17994;visits=2},
        @{zone='L_RidgeRoute03';map='/Game/World/Validation/RidgeRoute03/L_RidgeRoute03';port=17995;visits=1}
    )
    $common = @("$root/Project_J.uproject", '-unattended', '-nop4', '-nosound', '-NullRHI', '-NoLiveCoding', '-NoDDCCleanup',
        '-ProjectJOnlineLoginFixture', '-multihome=127.0.0.1') + $networkHost
    function Start-PublicRole([string]$Role, [string[]]$Options, [hashtable]$Environment) {
        $arguments = $common + $Options + @("-UserDir=$scratch/Public$Role", "-ABSLOG=$scratch/Public$Role.log")
        return Start-ProcessWithEnv $UnrealEditor $arguments $Environment
    }
    $epochSQL = "SELECT session_epoch FROM pj_characters WHERE character_id='$Character';"
    $before = [long](Invoke-Postgres @('-c', $epochSQL))
    $servers = @()
    $client = $null
    try {
        foreach ($region in $regions) {
            $servers += Start-PublicRole $region.zone @("$($region.map)?game=/Script/Project_J.Project_JOnlineLoginFixture",
                '-server', '-useperfthreads', "-port=$($region.port)", "-ProjectJPublicVisits=$($region.visits)", "-ProjectJOnlineOutboxPath=$scratch/$($region.zone).sqlite",
                "-ini:Game:[/Script/Project_J.Project_JGameMode]:OnlineAdvertisedEndpoint=127.0.0.1:$($region.port)",
                "-ini:Game:[/Script/Project_J.Project_JGatewaySubsystem]:GatewayUrl=$uri",
                '-ini:Game:[/Script/Project_J.Project_JNakamaServicePortSubsystem]:RuntimeMode=LocalDockerNakama') `
                @{PROJECT_J_NAKAMA_HTTP_KEY=$nakamaKey;PGPASSWORD=$null}
        }
        $deadline = [DateTime]::UtcNow.AddSeconds(45)
        do {
            if (($servers | Where-Object HasExited) -or [DateTime]::UtcNow -gt $deadline) { throw "Public region workers failed to register. $scratch" }
            Start-Sleep -Milliseconds 250
            $leases = Invoke-Postgres @('-c', "SELECT COUNT(*) FROM pj_world_channels WHERE (zone_id,endpoint) IN (('Test_MMO_Sandbox','127.0.0.1:17994'),('L_RidgeRoute03','127.0.0.1:17995')) AND NOT is_dungeon AND leased_until>NOW();")
        } until ($leases -eq '2')
        $client = Start-PublicRole Client @('/Engine/Maps/Entry?game=/Script/Project_J.Project_JOnlineLoginFixture', '-game', $clientPacing,
            '-ProjectJPublicRoute=Test_MMO_Sandbox,L_RidgeRoute03,Test_MMO_Sandbox',
            "-ini:Game:[/Script/Project_J.Project_JOnlineWorldSubsystem]:NakamaClientUrl=$uri") `
            @{PROJECT_J_TEST_LOGIN_CHARACTER=$Character;PROJECT_J_TEST_LOGIN_ACCESS=$AccessToken;PROJECT_J_NAKAMA_HTTP_KEY=$null;PGPASSWORD=$null}
    } finally {
        # Each owned fixture has its own normal engine watchdog, including startup failures.
        foreach ($role in @($client) + $servers) { if ($role) { $role.WaitForExit() } }
    }
    if ($client.ExitCode -ne 0 -or ($servers | Where-Object ExitCode -ne 0)) { throw "Public region process failed. $scratch" }
    $hops = @(Select-String -LiteralPath "$scratch/PublicClient.log" -Pattern 'PUBLIC_REGION_POSSESSED hop=(\d+) zone=(\w+)' |
        ForEach-Object {$_.Matches[0].Groups[2].Value})
    $epochs = @(foreach ($region in $regions) {
        Select-String -LiteralPath "$scratch/Public$($region.zone).log" -Pattern 'PUBLIC_REGION_ADMISSION zone=(\w+) epoch=(\d+)' |
            ForEach-Object {[long]$_.Matches[0].Groups[2].Value}
    })
    if (($hops -join ',') -ne 'Test_MMO_Sandbox,L_RidgeRoute03,Test_MMO_Sandbox' -or
        ($epochs -join ',') -ne (@(($before+1),($before+3),($before+2)) -join ',') -or [long](Invoke-Postgres @('-c', $epochSQL)) -ne $before+3) {
        throw "Public region possession or session fencing mismatch. $scratch"
    }
    return @{zones=$hops;epochs=@($epochs[0],$epochs[2],$epochs[1]);clientExit=$client.ExitCode;serverExits=@($servers.ExitCode)}
}

function Invoke-OnlineDungeon([string]$Character, [string]$AccessToken) {
    if (!$UnrealEditor) { throw 'VerifyOnlineDungeon requires an existing Unreal Editor executable.' }
    $sourcePort = 17987
    $destinationPort = 17990
    $signingKey = [guid]::NewGuid().ToString('N') + [guid]::NewGuid().ToString('N')
    $fixtureMode = '?game=/Script/Project_J.Project_JOnlineLoginFixture'
    $sourceMap = if ($VerifyAuthoredSandbox) { "/Game/Maps/Test_MMO_Sandbox$fixtureMode" } else { "/Engine/Maps/Entry$fixtureMode" }
    $destinationMap = if ($VerifyAuthoredSandbox) { "/Game/Maps/Test_MMO_Dungeon$fixtureMode" } else { $sourceMap }
    $dungeonId = if ($VerifyAuthoredSandbox) { 'Dungeon_Starter' } else { 'LocalOnlineDungeon' }
    $common = @("$root/Project_J.uproject",
        '-unattended', '-nop4', '-nosound', '-NullRHI', '-NoLiveCoding', '-NoDDCCleanup',
        '-multihome=127.0.0.1', '-ProjectJOnlineLoginFixture') + $networkHost
    if ($VerifyDungeonAdvancement) { $common += '-ProjectJVerifyDungeonAdvancement' }
    if ($VerifyAuthoredSandbox) {
        $common += '-ProjectJOnlineAuthoredSandbox'
    }
    $serverSettings = @('-server', '-useperfthreads', "-ini:Game:[/Script/Project_J.Project_JGatewaySubsystem]:GatewayUrl=$uri",
        '-ini:Game:[/Script/Project_J.Project_JNakamaServicePortSubsystem]:RuntimeMode=LocalDockerNakama')
    function Start-DungeonRole([string]$Role, [string[]]$Arguments, [hashtable]$Environment) {
        $all = $common + @("-UserDir=$scratch/Dungeon$Role", "-ABSLOG=$scratch/Dungeon$Role.log") + $Arguments
        return Start-ProcessWithEnv $UnrealEditor $all $Environment
    }
    $serverEnv = @{ PROJECT_J_NAKAMA_HTTP_KEY = $nakamaKey; PROJECT_J_DUNGEON_TICKET_KEY = $signingKey; PGPASSWORD = $null }
    $source = Start-DungeonRole Source (@($sourceMap) + $serverSettings + @("-port=$sourcePort", '-ProjectJOnlineDungeonSource',
        "-ProjectJOnlineOutboxPath=$scratch/SourceOutbox.sqlite",
        "-ini:Game:[/Script/Project_J.Project_JGameMode]:OnlineAdvertisedEndpoint=127.0.0.1:$sourcePort",
        '-ini:Game:[/Script/Project_J.Project_JGameMode]:MaxTrustedSessions=48')) $serverEnv
    $destination = Start-DungeonRole Destination (@($destinationMap) + $serverSettings + @("-port=$destinationPort", '-ProjectJOnlineDungeonDestination',
        "-ProjectJOnlineOutboxPath=$scratch/DestinationOutbox.sqlite",
        "-ini:Game:[/Script/Project_J.Project_JGameMode]:OnlineAdvertisedEndpoint=127.0.0.1:$destinationPort",
        '-ini:Game:[/Script/Project_J.Project_JGameMode]:OnlineChannelId=3',
        '-ini:Game:[/Script/Project_J.Project_JGameMode]:MaxTrustedSessions=256',
        "-ini:Game:[/Script/Project_J.Project_JGameMode]:OnlineDungeonId=$dungeonId")) $serverEnv
    $deadline = [DateTime]::UtcNow.AddSeconds(40)
    do {
        if ($source.HasExited -or $destination.HasExited -or [DateTime]::UtcNow -ge $deadline) {
            throw "The online dungeon servers did not register. See $scratch/DungeonSource.log and DungeonDestination.log"
        }
        Start-Sleep -Milliseconds 250
        $ready = Invoke-Postgres @('-c', "SELECT EXISTS (SELECT 1 FROM pj_dungeon_workers WHERE endpoint = '127.0.0.1:$destinationPort' AND leased_until > NOW()) AND EXISTS (SELECT 1 FROM pj_world_channels WHERE endpoint = '127.0.0.1:$sourcePort' AND leased_until > NOW());")
    } until ($ready -eq 't')
    $capacities = Invoke-Postgres @('-c', "SELECT string_agg(channel_id || ':' || capacity, ',' ORDER BY channel_id) FROM pj_world_channels WHERE endpoint IN ('127.0.0.1:$sourcePort', '127.0.0.1:$destinationPort') AND leased_until > NOW();")
    if ($capacities -ne '1:48,3:127') { throw "The two real channel leases did not advertise their configured and Iris-clamped capacities. Observed $capacities." }
    $beforeEpoch = [long](Invoke-Postgres @('-c', "SELECT session_epoch FROM pj_characters WHERE character_id = '$Character';"))
    $fieldRewardQuery = "SELECT count(*) FROM pj_boss_reward_receipts r WHERE r.character_id = '$Character' AND NOT EXISTS (SELECT 1 FROM pj_dungeon_instances i WHERE i.instance_id = r.defeat_id) AND jsonb_array_length(r.response_json->'mail_ids') > 0;"
    $fieldRewardsBefore = [int](Invoke-Postgres @('-c', $fieldRewardQuery))
    $manaQuantityQuery = "SELECT COALESCE(sum(quantity),0) FROM pj_inventory_items WHERE owner_character_id='$Character' AND owner_scope='CHAR_INV' AND definition_id='ManaPotion';"
    if ($VerifyAuthoredSandbox) { $manaBefore = [long](Invoke-Postgres @('-c', $manaQuantityQuery)) }
    $client = Start-DungeonRole Client @($sourceMap, '-game', $clientPacing, "-ini:Game:[/Script/Project_J.Project_JOnlineWorldSubsystem]:NakamaClientUrl=$uri") `
        @{ PROJECT_J_NAKAMA_HTTP_KEY = $null; PROJECT_J_DUNGEON_TICKET_KEY = $null; PGPASSWORD = $null
            PROJECT_J_TEST_LOGIN_CHARACTER = $Character; PROJECT_J_TEST_LOGIN_ACCESS = $AccessToken; PROJECT_J_TEST_LOGIN_ITEM = $null }
    $client.WaitForExit()
    $source.WaitForExit()
    $destination.WaitForExit()
    $afterEpoch = [long](Invoke-Postgres @('-c', "SELECT session_epoch FROM pj_characters WHERE character_id = '$Character';"))
    $finished = Invoke-Postgres @('-c', "SELECT EXISTS (SELECT 1 FROM pj_dungeon_instances i JOIN pj_dungeon_members m USING (instance_id) WHERE dungeon_id = '$dungeonId' AND state = 'COMPLETE' AND cleared_at IS NOT NULL AND character_id = '$Character' AND returned_at IS NOT NULL);")
    if ($client.ExitCode -ne 0 -or $source.ExitCode -ne 0 -or $destination.ExitCode -ne 0 -or $afterEpoch -ne ($beforeEpoch + 3) -or
        $finished -ne 't' -or !(Select-String -LiteralPath "$scratch/DungeonSource.log" -SimpleMatch 'ONLINE_DUNGEON_RETURNED_AT_ANCHOR' -Quiet) -or
        !(Select-String -LiteralPath "$scratch/DungeonDestination.log" -SimpleMatch 'ONLINE_DUNGEON_DESTINATION_JOINED' -Quiet)) {
        throw "Dungeon round trip failed. Client/source/destination exit codes $($client.ExitCode)/$($source.ExitCode)/$($destination.ExitCode), epochs $beforeEpoch to $afterEpoch, committed return $finished. See $scratch/DungeonSource.log, DungeonDestination.log and DungeonClient.log"
    }
    if ($VerifyDungeonAdvancement) {
        $history = Invoke-Postgres @('-c', "SELECT array_to_string(advancement_history, ',') FROM pj_characters WHERE character_id='$Character';")
        if ($history -ne 'DungeonAdvancementOne,DungeonAdvancementTwo,DungeonAdvancementReplace' -or
            !(Select-String -LiteralPath "$scratch/DungeonSource.log" -SimpleMatch 'ONLINE_ADVANCEMENT_PROJECTION phase=source history=2 active=2' -Quiet) -or
            !(Select-String -LiteralPath "$scratch/DungeonDestination.log" -SimpleMatch 'ONLINE_ADVANCEMENT_PROJECTION phase=dungeon history=3 active=1' -Quiet) -or
            !(Select-String -LiteralPath "$scratch/DungeonSource.log" -SimpleMatch 'ONLINE_ADVANCEMENT_PROJECTION phase=return history=3 active=1' -Quiet)) {
            throw "The two UE servers did not confirm the PostgreSQL advancement projection. See $scratch."
        }
        Write-Output 'Two UE dedicated servers committed two additive advancements, replaced them inside the dungeon, and restored the replacement on return.'
    }
    if ($VerifyAuthoredSandbox) {
        $craft = Invoke-Postgres @('-c', "SELECT EXISTS (SELECT 1 FROM pj_quest_states q CROSS JOIN LATERAL jsonb_array_elements(q.progress_json->'objectives') g WHERE q.character_id = '$Character' AND q.quest_id = 'prototype.gatherandcraft' AND g->>'recipe' IS NOT NULL AND (g->>'count')::int = 1);")
        $manaAfter = [long](Invoke-Postgres @('-c', $manaQuantityQuery))
        $gather = Invoke-Postgres @('-c', "SELECT count(*) FROM pj_idempotency_receipts WHERE operation = 'online_craft_commit' AND request_json->>'kind' = 'gather' AND request_json->>'character_id' = '$Character';")
        $reward = Invoke-Postgres @('-c', "SELECT count(*) FROM pj_boss_reward_receipts r JOIN pj_dungeon_instances i ON i.instance_id = r.defeat_id WHERE i.dungeon_id = '$dungeonId' AND i.cleared_at IS NOT NULL AND r.character_id = '$Character' AND jsonb_array_length(r.response_json->'mail_ids') > 0;")
        if ($craft -ne 't' -or $manaAfter -ne ($manaBefore + 1) -or $gather -ne '2' -or $reward -ne '1' -or
            ([int](Invoke-Postgres @('-c', $fieldRewardQuery)) -ne (1 + $fieldRewardsBefore)) -or
            !(Select-String -LiteralPath "$scratch/DungeonSource.log" -SimpleMatch 'ONLINE_SANDBOX_FIELD_HIT hp=0' -Quiet) -or
            !(Select-String -LiteralPath "$scratch/DungeonSource.log" -SimpleMatch 'ONLINE_SANDBOX_CRAFT_PROGRESS 1' -Quiet) -or
            !(Select-String -LiteralPath "$scratch/DungeonDestination.log" -SimpleMatch 'ONLINE_SANDBOX_BOSS_DEFEATED' -Quiet)) {
            throw "The authored sandbox did not prove craft progress and a single durable boss reward. See $scratch."
        }
    }
}

try {
    $dbPassword | Set-Content -LiteralPath $passwordFile -Encoding ascii
    & (Join-Path $PostgresBin 'initdb.exe') -D $db -U project_j --auth=scram-sha-256 --encoding=UTF8 --no-locale "--pwfile=$passwordFile" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'initdb failed.' }
    Remove-Item -LiteralPath $passwordFile
    $env:PGPASSWORD = $dbPassword
    Start-Postgres
    $account = [guid]::NewGuid().ToString()
    $character = [guid]::NewGuid().ToString()
    foreach ($migration in Get-ChildItem -LiteralPath "$root/Infra/migrations" -Filter '*.sql' -File | Sort-Object Name) {
        if ($migration.Name -eq '017_online_advancements.sql') {
            Invoke-Postgres @('-c', "INSERT INTO pj_accounts(account_id) VALUES ('$account'); INSERT INTO pj_characters(character_id, account_id, char_name, class_id) VALUES ('$character', '$account', 'Native test', 'Test');") | Out-Null
        }
        Invoke-Postgres @('-f', $migration.FullName) | Out-Null
    }
    if ((Invoke-Postgres @('-c', "SELECT cardinality(advancement_history) FROM pj_characters WHERE character_id='$character';")) -ne '0') {
        throw 'The advancement migration did not preserve the existing character as an empty history.'
    }
    $modules = (Join-Path $root 'Infra/nakama/modules').Replace([IO.Path]::DirectorySeparatorChar, [char]'/')
    $features = @(
        if ($VerifyPartyApi) { '"PROJECT_J_PARTY_API=1"' }
        if ($VerifyBoundaryContinuity) { '"PROJECT_J_REGION_BOUNDARY=1"' }
        if ($VerifyRollingRegion) { '"PROJECT_J_REGION_APPROACH=1"'; '"PROJECT_J_REGION_ENGAGEMENT=1"' }
    )
    $partyEnvironment = if ($features.Count) { '  env: [' + ($features -join ',') + ']' } else { '' }
    @"
name: project_j_local
database:
  address:
    - project_j:${dbPassword}@127.0.0.1:${PostgresPort}/postgres?sslmode=disable
runtime:
  path: '$($modules.Replace("'","''"))'
  js_entrypoint: project_j_mmo.js
$partyEnvironment
  http_key: $nakamaKey
session:
  token_expiry_sec: 600
socket:
  address: '127.0.0.1'
  port: $NakamaPort
  server_key: $nakamaSocketKey
console:
  address: '127.0.0.1'
  port: $($NakamaPort + 1)
"@ | Set-Content -LiteralPath $config -Encoding utf8
    & $NakamaExe migrate up --config $config *> (Join-Path $scratch 'nakama-migrate.log')
    if ($LASTEXITCODE -ne 0) { throw "Nakama migration failed. See $scratch/nakama-migrate.log" }
    Start-Nakama
    $defeat = [guid]::NewGuid().ToString()
    $itemKey = [guid]::NewGuid().ToString()
    $goldKey = [guid]::NewGuid().ToString()
    $session = Invoke-CommandRpc profile_acquire_session @{ account_id = $account; character_id = $character } ''
    if ($session.status -ne 'OK') { throw 'Session acquisition failed.' }
    $reward = Invoke-CommandRpc reward_boss @{ defeat_id = $defeat; character_id = $character; gold = '70'; items = @(@{ definition_id = 'NativeTestItem'; quantity = 3 }) } ''
    if ($reward.status -ne 'COMMITTED' -or $reward.mail_ids.Count -ne 2) { throw 'Boss reward mail publication failed.' }
    $firstPage = Invoke-CommandRpc mail_inbox @{ character_id = $character; session_epoch = '1'; limit = 1 } ''
    $nextPage = Invoke-CommandRpc mail_inbox @{ character_id = $character; session_epoch = '1'; limit = 1; cursor = $firstPage.next_cursor } ''
    if ($firstPage.mail.Count -ne 1 -or !$firstPage.next_cursor -or $nextPage.mail.Count -ne 1 -or $nextPage.next_cursor -or
        $firstPage.mail[0].mail_id -eq $nextPage.mail[0].mail_id) { throw 'Mailbox pagination did not return two distinct deliveries.' }
    $itemIntent = @{ character_id = $character; mail_id = $reward.mail_ids[0]; session_epoch = $session.character.session_epoch }
    $goldIntent = @{ character_id = $character; mail_id = $reward.mail_ids[1]; session_epoch = $session.character.session_epoch }
    if ($UnrealEditor -and !$VerifyGameLogin -and !$VerifyGameChat -and !$VerifyOnlineDungeon -and !$VerifyDungeonAdvancement -and !$VerifyAuthoredSandbox -and !$VerifyServerDrain -and !$VerifyPublicRegions -and !$VerifyRegionBoundary -and !$VerifyMarketScale) {
        Invoke-UnrealClaim $character $itemIntent.mail_id $itemKey
        $initialReplay = Invoke-CommandRpc mail_claim $itemIntent $itemKey
        if ($initialReplay.status -ne 'REPLAYED') { throw 'Unreal did not commit the tracked command.' }
        $item = $initialReplay.receipt
    } else {
        $item = Invoke-CommandRpc mail_claim $itemIntent $itemKey
    }
    if ($item.status -ne 'COMMITTED' -or !$item.item_instance_id -or $item.quantity -ne 3) { throw 'The item attachment was not claimed.' }
    $questRow = @{ id = 'native.quest.reward'; count = 0; tracked = $true; required = 1; definition_version = 2
        event = 'NativeQuestEvent'; objectives = @() }
    $questAccept = @{ character_id = $character; session_epoch = '1'; kind = 'accept'; quest = $questRow.id; row = $questRow }
    $questProgress = @{ character_id = $character; session_epoch = '1'; kind = 'progress'
        changes = @(@{ row = $questRow; deltas = @(@{ id = ''; amount = 1 }) }) }
    $questClaimKey = [guid]::NewGuid().ToString()
    $questClaim = @{ character_id = $character; session_epoch = '1'; kind = 'claim'; quest = $questRow.id
        definition_version = 2; expected_profile_revision = '1'; reward_level = 2; reward_xp = '15'
        reward_items = @(@{ definition = 'NativeQuestReward'; version = 2; level = 1; quantity = 2; max_stack = 5 }) }
    if ((Invoke-CommandRpc world_quest_edit $questAccept ([guid]::NewGuid().ToString())).status -ne 'COMMITTED' -or
        (Invoke-CommandRpc world_quest_edit $questProgress ([guid]::NewGuid().ToString())).status -ne 'COMMITTED') {
        throw 'The real PostgreSQL quest was not accepted and completed.'
    }
    Invoke-Postgres @('-c', "UPDATE pj_characters SET inventory_capacity = 1 WHERE character_id = '$character';") | Out-Null
    $questFull = Invoke-CommandRpc world_quest_edit $questClaim $questClaimKey
    if ($questFull.status -ne 'INVENTORY_FULL' -or $questFull.xp -ne '0' -or $questFull.quests[0].id -ne $questRow.id) {
        throw 'A full bag did not preserve quest completion eligibility and XP.'
    }
    Invoke-Postgres @('-c', "UPDATE pj_characters SET inventory_capacity = 256 WHERE character_id = '$character';") | Out-Null
    $questPaid = Invoke-CommandRpc world_quest_edit $questClaim $questClaimKey
    $questItem = $questPaid.items | Where-Object definition -eq 'NativeQuestReward'
    if ($questPaid.status -ne 'COMMITTED' -or $questPaid.level -ne 2 -or $questPaid.xp -ne '15' -or
        $questPaid.completed_quest -ne $questRow.id -or $questItem.count -ne 2 -or $questItem.version -ne 2) {
        throw 'The real PostgreSQL quest claim did not commit versioned items and XP.'
    }
    $principal = New-NakamaPlayer
    $unrelated = New-NakamaPlayer
    $onlineCharacter = [guid]::NewGuid().ToString()
    Invoke-Postgres @('-c', "UPDATE pj_accounts SET external_sub = 'nakama:$($principal.id)' WHERE account_id = '$account'; INSERT INTO pj_characters(character_id, account_id, char_name, class_id) VALUES ('$onlineCharacter', '$account', 'Online test', 'GreatSword');") | Out-Null
    $worldWorker = [guid]::NewGuid().ToString()
    $channel = @{ worker = $worldWorker; zone = 'LocalWorld'; channel = 2; endpoint = '127.0.0.1:17988'; capacity = 220; population = 0; draining = $false }
    if ((Invoke-CommandRpc world_channel_heartbeat $channel '').status -ne 'OK') { throw 'Channel lease registration failed.' }
    $wrong = Request-WorldLogin $unrelated.token $onlineCharacter 2
    if ($wrong.status -ne 'CONFLICT') { throw 'A different account obtained a login ticket.' }
    $ticket = Request-WorldLogin $principal.token $onlineCharacter 2
    $worldIntent = @{ ticket = $ticket.ticket; zone = 'LocalWorld'; channel = 2; worker = $worldWorker
        return_nonce = [guid]::NewGuid().ToString(); return_character = $onlineCharacter
        return_expires = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds() + 55 }
    $redeemed = Invoke-CommandRpc world_redeem_login $worldIntent $ticket.ticket
    if ($redeemed.status -ne 'OK' -or $redeemed.character -ne $onlineCharacter -or $redeemed.epoch -ne '1') { throw 'Player login did not redeem.' }
    $advancement = Test-OnlineAdvancementLifecycle $account $principal.token
    if ($VerifyPartyApi) {
        # Distinct characters, worker identities and authenticated world sessions.
        $leader = @{worker=$worldWorker; character_id=$onlineCharacter; session_epoch=$redeemed.epoch}
        $peer = @{worker=$advancement.worker; character_id=$advancement.character; session_epoch=$advancement.epoch}
        $createKey = [guid]::NewGuid().ToString()
        $create = $leader + @{action='create'}
        $formed = Invoke-CommandRpc world_party $create $createKey
        if ($formed.status -ne 'COMMITTED' -or $formed.group.revision -ne '1' -or
            $formed.group.leader_character_id -ne $onlineCharacter) { throw 'Party creation failed.' }
        $partyId = $formed.group.group_id
        $invite = Invoke-CommandRpc world_party ($leader + @{action='invite'; group_id=$partyId
            expected_revision='1'; target=$peer.character_id}) ([guid]::NewGuid().ToString())
        $inbox = Invoke-CommandRpc world_party ($peer + @{action='snapshot'}) ''
        if ($invite.status -ne 'COMMITTED' -or !$invite.invite_id -or $inbox.invites.Count -ne 1 -or
            $inbox.invites[0].invite_id -ne $invite.invite_id) { throw 'Cross-worker invitation missing.' }
        $accept = $peer + @{action='accept'; group_id=$partyId; expected_revision='1'; invite_id=$invite.invite_id}
        $admissions = @(Invoke-CompetingCommands world_party $accept | Sort-Object)
        $replay = Invoke-CommandRpc world_party $create $createKey
        if (($admissions -join ',') -ne 'ALREADY_MEMBER,COMMITTED' -or $replay.status -ne 'REPLAYED' -or
            $replay.group.revision -ne '2' -or ($replay.group.members -join ',') -ne "$onlineCharacter,$($peer.character_id)") {
            throw "Concurrent party accept or refreshed receipt failed ($admissions)."
        }
    } else {
        $disabled = Invoke-CommandRpc world_party @{worker=$worldWorker; character_id=$onlineCharacter
            session_epoch=$redeemed.epoch; action='snapshot'} ''
        if ($disabled.status -ne 'DISABLED') { throw 'Party API became active without its opt-in.' }
    }
    $muteIntent = @{ character_id=$onlineCharacter; target=$character; block=$true; block_revision=$redeemed.block_revision; session_epoch=$redeemed.epoch }
    $mute = Invoke-CommandRpc world_set_chat_block $muteIntent ([guid]::NewGuid().ToString())
    if ($mute.status -ne 'OK' -or $mute.blocked_characters -notcontains $character) { throw 'Private block did not persist.' }
    if ($VerifyGameLogin) {
        # A normal, non-travel quest completed before login and before either backend restarts.
        $priorQuest = @{ id = 'native.quest.ownerhistory'; count = 0; tracked = $true; required = 1; definition_version = 1
            event = 'NativePriorQuest'; objectives = @() }
        $priorAccept = @{ character_id = $onlineCharacter; session_epoch = $redeemed.epoch; kind = 'accept'; quest = $priorQuest.id; row = $priorQuest }
        $priorProgress = @{ character_id = $onlineCharacter; session_epoch = $redeemed.epoch; kind = 'progress'
            changes = @(@{ row = $priorQuest; deltas = @(@{ id = ''; amount = 1 }) }) }
        $priorClaim = @{ character_id = $onlineCharacter; session_epoch = $redeemed.epoch; kind = 'claim'; quest = $priorQuest.id
            definition_version = 1; expected_profile_revision = $redeemed.profile_revision; reward_level = 1; reward_xp = '15'; reward_items = @() }
        foreach ($command in @($priorAccept, $priorProgress, $priorClaim)) {
            if ((Invoke-CommandRpc world_quest_edit $command ([guid]::NewGuid().ToString())).status -ne 'COMMITTED') {
                throw 'The previous-session quest fixture did not commit.'
            }
        }
    }
    Stop-Nakama
    Stop-Postgres
    Start-Postgres
    Start-Nakama
    $afterRestart = Invoke-CommandRpc world_inventory @{character_id=$advancement.character;session_epoch=$advancement.epoch} ''
    if ($afterRestart.profile_revision -ne '4' -or ($afterRestart.advancement_history -join ',') -ne $advancement.history) {
        throw 'Advancement history did not survive a PostgreSQL and Nakama restart.'
    }
    $reconnectChannel = @{worker=$advancement.worker;zone=$advancement.zone;channel=1;endpoint='127.0.0.1:17980';capacity=10;population=0;draining=$false}
    if ((Invoke-CommandRpc world_channel_heartbeat $reconnectChannel '').status -ne 'OK') { throw 'Could not renew the advancement channel.' }
    $advancementTicket = Request-WorldLogin $principal.token $advancement.character 1 $advancement.zone
    $advancementLogin = Invoke-CommandRpc world_redeem_login @{
        ticket=$advancementTicket.ticket;zone=$advancement.zone;channel=1;worker=$advancement.worker
    } $advancementTicket.ticket
    if ($advancementLogin.epoch -ne '6' -or ($advancementLogin.advancement_history -join ',') -ne $advancement.history) {
        throw 'Fresh login failed to restore history after the database restart.'
    }
    Write-Output 'PostgreSQL advancement commit, replay, concurrent CAS, channel switch, dungeon return, and reconnect passed.'
    $questReplay = Invoke-CommandRpc world_quest_edit $questClaim $questClaimKey
    $questHistory = Invoke-CommandRpc world_quest_history @{ character_id = $character; session_epoch = '1'; count = 1; ordinal = 0 } ''
    $staleHistory = Invoke-CommandRpc world_quest_history @{ character_id = $character; session_epoch = '1'; count = 0; ordinal = 0 } ''
    if ($questReplay.status -ne 'REPLAYED' -or ($questReplay.items | Where-Object definition -eq 'NativeQuestReward').id -ne $questItem.id -or
        $questReplay.xp -ne '15' -or (Invoke-CommandRpc world_quest_edit $questClaim ([guid]::NewGuid().ToString())).status -ne 'STALE' -or
        $questHistory.status -ne 'OK' -or $questHistory.count -ne 1 -or $questHistory.ids[0] -ne $questRow.id -or
        $staleHistory.status -ne 'STALE' -or $staleHistory.count -ne 1) {
        throw 'The real PostgreSQL quest grant did not survive restart as one claim.'
    }
    if ((Invoke-CommandRpc world_channel_heartbeat $channel '').status -ne 'OK') { throw 'Channel lease could not renew after restart.' }
    $sharedChannels = Invoke-CommandRpc world_channel_list @{ zone = 'LocalWorld' } ''
    if ($sharedChannels.channels.Count -ne 1 -or $sharedChannels.channels[0].channel_id -ne 2) { throw 'The shared channel was missing after restart.' }
    $next = Request-WorldLogin $principal.token $onlineCharacter 2
    $worldIntent.ticket = $next.ticket
    if ((Invoke-CommandRpc world_redeem_login $worldIntent $next.ticket).status -ne 'CONFLICT') { throw 'A consumed return nonce replayed after restart.' }
    $worldIntent.Remove('return_nonce')
    $worldIntent.Remove('return_expires')
    $worldIntent.Remove('return_character')
    $reconnected = Invoke-CommandRpc world_redeem_login $worldIntent $next.ticket
    if ($reconnected.epoch -ne '2' -or $reconnected.blocked_characters -notcontains $character) { throw 'Login or private block projection failed after restart.' }
    if ((Invoke-CommandRpc world_set_chat_block $muteIntent ([guid]::NewGuid().ToString())).status -ne 'STALE_SESSION') { throw 'Old chat lease remained writable.' }
    if ($VerifyPartyApi) {
        $old = Invoke-CommandRpc world_party $create $createKey
        $leader.session_epoch = $reconnected.epoch
        $peer.session_epoch = $advancementLogin.epoch
        $resumed = Invoke-CommandRpc world_party ($peer + @{action='snapshot'}) ''
        if ($old.status -ne 'STALE_SESSION' -or $resumed.group.group_id -ne $partyId -or
            $resumed.group.revision -ne '2' -or $resumed.invites.Count -ne 0 -or
            ($resumed.group.members -join ',') -ne "$onlineCharacter,$($peer.character_id)") {
            throw 'Reconnected party projection or old-session fencing failed.'
        }
        # Negotiate the same version as the UE projection, then exercise actual RPC delivery.
        $projected = Invoke-CommandRpc world_party ($leader + @{action='snapshot';party_version=1}) ''
        if ($projected.party_version -ne 1 -or $projected.group.revision -ne '2' -or
            $projected.group.group_id -ne $partyId -or $projected.group.members.Count -ne 2) {
            throw 'Versioned party projection was missing or stale.'
        }
        foreach ($member in @($leader,$peer)) {
            if ((Invoke-CommandRpc world_chat_receive @{worker=$member.worker;party_version=1} '').status -ne 'OK') {
                throw 'Party relay worker registration failed.'
            }
        }
        $relay = $leader + @{kind='party';party_version=1;target=$partyId;expected_revision='2';message='party-before-transfer'}
        $sent = Invoke-CommandRpc world_chat_send $relay ([guid]::NewGuid().ToString())
        if ($sent.status -ne 'OK' -or $sent.queued -ne 2) { throw 'Party relay audience mismatch.' }
        foreach ($member in @($leader,$peer)) {
            $legacy = Invoke-CommandRpc world_chat_receive @{worker=$member.worker} ''
            $polled = Invoke-CommandRpc world_chat_receive @{worker=$member.worker;party_version=1} ''
            if ($legacy.status -ne 'OK' -or $legacy.messages.Count -or $polled.status -ne 'OK' -or
                $polled.messages.Count -ne 1 -or $polled.messages[0].recipient -ne $member.character_id -or
                $polled.messages[0].sender -ne $leader.character_id -or $polled.messages[0].party -ne $partyId -or
                $polled.messages[0].party_revision -ne '2' -or $polled.messages[0].message -ne $relay.message) {
                throw 'Party relay audience, payload or legacy isolation failed.'
            }
        }
        $relay.message = 'held-until-transfer'
        if ((Invoke-CommandRpc world_chat_send $relay ([guid]::NewGuid().ToString())).queued -ne 2) {
            throw 'Stale-message probe was never admitted.'
        }
        $moved = Invoke-CommandRpc world_party ($leader + @{action='transfer'; group_id=$partyId
            expected_revision='2'; target=$peer.character_id}) ([guid]::NewGuid().ToString())
        foreach ($member in @($leader,$peer)) {
            $stale = Invoke-CommandRpc world_chat_receive @{worker=$member.worker;party_version=1} ''
            if ($stale.status -ne 'OK' -or $stale.filtered -ne 1 -or $stale.messages.Count -ne 0) {
                throw 'Party messages queued under the previous revision survived transfer.'
            }
        }
        if ((Invoke-CommandRpc world_chat_send $relay ([guid]::NewGuid().ToString())).status -ne 'DENIED') {
            throw 'Stale party chat was accepted after transfer.'
        }
        $kicked = Invoke-CommandRpc world_party ($peer + @{action='kick'; group_id=$partyId
            expected_revision='3'; target=$onlineCharacter}) ([guid]::NewGuid().ToString())
        $retired = Invoke-CommandRpc world_party ($peer + @{action='leave'; group_id=$partyId
            expected_revision='4'}) ([guid]::NewGuid().ToString())
        if ($moved.status -ne 'COMMITTED' -or $moved.group.leader_character_id -ne $peer.character_id -or
            $kicked.status -ne 'COMMITTED' -or ($kicked.group.members -join ',') -ne $peer.character_id -or
            $retired.status -ne 'COMMITTED' -or !$retired.tombstone.deleted -or $retired.tombstone.revision -ne '5' -or
            $retired.tombstone.members.Count -ne 0 -or $null -ne $retired.group) { throw 'Party teardown failed.' }
        Write-Output 'Cross-worker RPC party invite, competing accepts, restart, leadership and teardown passed.'
    }
    if ($VerifyMarketScale) { Invoke-Postgres @('-f', "$PSScriptRoot/check-market-scale.sql") | Out-Null }
    $publicRegionEpochs = @(Invoke-ChannelRouting $account $principal.token)
    if ($VerifyBoundaryContinuity) { Test-OpposingBoundaryReservations }
    $verifiedRegionPressure = $null
    $regionClientTiming = @()
    if ($VerifyRegionBoundary) {
        Invoke-BoundaryRoundTrip $account $principal.token
        if ($VerifyRollingRegion) {
            $regionClientTiming = @(& "$PSScriptRoot/Measure-RegionTravel.ps1" -ClientLog "$scratch/BoundaryClient.log" -RequireClassReuse)
        }
    }
    $publicTravel = if ($VerifyPublicRegions) {
        $fieldCharacter = [guid]::NewGuid().ToString()
        Invoke-Postgres @('-c', "INSERT INTO pj_characters(character_id,account_id,char_name,class_id) VALUES ('$fieldCharacter','$account','Field traveler','GreatSword');") | Out-Null
        Invoke-PublicRegionTravel $fieldCharacter $principal.token
    }
    if ($VerifyGameChat) {
        $chatAccount = [guid]::NewGuid().ToString()
        $chatSender = [guid]::NewGuid().ToString()
        Invoke-Postgres @('-c', "INSERT INTO pj_accounts(account_id,external_sub) VALUES ('$chatAccount','nakama:$($unrelated.id)'); INSERT INTO pj_characters(character_id,account_id,char_name,class_id) VALUES ('$chatSender','$chatAccount','Chat sender','GreatSword');") | Out-Null
        Invoke-GameChat $chatSender $unrelated.token $onlineCharacter $principal.token
    }
    if ($VerifyGameLogin) {
        $gameReward = Invoke-CommandRpc reward_boss @{ defeat_id = [guid]::NewGuid().ToString(); character_id = $onlineCharacter; gold = '0'; items = @(@{ definition_id = 'HealthPotion'; quantity = 3 }) } ''
        $gameItem = Invoke-Postgres @('-c', "SELECT attached_item_id FROM pj_mail_messages WHERE mail_id = '$($gameReward.mail_ids[0])';")
        try { Invoke-GameLogin $onlineCharacter $principal.token $gameItem }
        catch {
            $epochAtFailure = Invoke-Postgres @('-c', "SELECT session_epoch FROM pj_characters WHERE character_id = '$onlineCharacter';")
            Write-Output "Database session epoch after the game run: $epochAtFailure"
            throw
        }
        if ((Invoke-Postgres @('-c', "SELECT owner_scope || ':' || quantity FROM pj_inventory_items WHERE item_instance_id = '$gameItem';")) -ne 'CHAR_INV:2' -or
            (Invoke-Postgres @('-c', "SELECT sum(quantity) FROM pj_inventory_items WHERE owner_character_id = '$onlineCharacter' AND owner_scope = 'CHAR_INV' AND definition_id = 'HealthPotion';")) -ne '3') {
            throw 'The replicated game split did not match its PostgreSQL rows.'
        }
        $gameQuest = Invoke-Postgres @('-c', "SELECT (c.xp = 40 AND c.quest_completion_count = 2) AND EXISTS (SELECT 1 FROM pj_inventory_items WHERE owner_character_id = c.character_id AND definition_id = 'ManaPotion' AND quantity = 2 AND owner_scope = 'CHAR_INV') FROM pj_characters c WHERE c.character_id = '$onlineCharacter';")
        if ($gameQuest -ne 't' -or !(Select-String -LiteralPath "$scratch/LoginClient.log" -SimpleMatch 'ONLINE_FIXTURE_QUEST_REWARD_AND_HISTORY_REPLICATED' -Quiet)) {
            throw 'The Unreal client did not claim the item/XP reward and load both completion pages from the normal owner RPC.'
        }
    }
    if ($VerifyOnlineDungeon -or $VerifyDungeonAdvancement -or $VerifyAuthoredSandbox) {
        if ($VerifyGameLogin -and !$VerifyAuthoredSandbox) {
            # These two world incarnations deliberately hold the same zone/channel key.
            do {
                $remaining = [double](Invoke-Postgres @('-c', "SELECT COALESCE(GREATEST(0, extract(epoch FROM max(leased_until) - clock_timestamp())), 0) FROM pj_world_channels WHERE zone_id = 'Entry' AND channel_id = 1;"))
                if ($remaining -gt 0) { Start-Sleep -Milliseconds ([int][Math]::Ceiling([Math]::Min($remaining, 5) * 1000)) }
            } while ($remaining -gt 0)
        }
        Invoke-OnlineDungeon $onlineCharacter $principal.token
    }
    if ($VerifyServerDrain) { Invoke-GameLogin $onlineCharacter $principal.token '' -Drain }
    $restoredInbox = Invoke-CommandRpc mail_inbox @{ character_id = $character; session_epoch = '1' } ''
    if ($restoredInbox.mail.Count -ne 1 -or $restoredInbox.mail[0].mail_id -ne $goldIntent.mail_id) { throw 'The pending mailbox did not survive the restart.' }
    $replay = Invoke-CommandRpc mail_claim $itemIntent $itemKey
    $duplicate = Invoke-CommandRpc mail_claim $itemIntent ([guid]::NewGuid().ToString())
    $gold = Invoke-CommandRpc mail_claim $goldIntent $goldKey
    $competingReward = Invoke-CommandRpc reward_boss @{ defeat_id = [guid]::NewGuid().ToString(); character_id = $character; gold = '0'; items = @(@{ definition_id = 'NativeCompetingItem'; quantity = 1 }) } ''
    $competingStatuses = @(Invoke-CompetingCommands mail_claim @{ character_id = $character; mail_id = $competingReward.mail_ids[0]; session_epoch = $session.character.session_epoch } | Sort-Object)
    $ownership = Invoke-Postgres @('-c', "SELECT owner_scope || ':' || quantity FROM pj_inventory_items WHERE item_instance_id = '$($item.item_instance_id)';")
    $netCurrency = Invoke-Postgres @('-c', 'SELECT sum(delta_amount) FROM pj_ledger_entries;')
    if ($replay.status -ne 'REPLAYED' -or $replay.receipt.item_instance_id -ne $item.item_instance_id -or
        $duplicate.status -ne 'CONFLICT' -or $ownership -ne 'CHAR_INV:3' -or $gold.currency_balance -ne '70' -or
        $netCurrency -ne '0' -or ($competingStatuses -join ',') -ne 'COMMITTED,CONFLICT') {
        throw 'Restart, single-delivery or balanced ledger verification failed.'
    }
    $bagEdit = @{ character_id = $character; session_epoch = '1'; edit = 'split'; source = $item.item_instance_id
        source_count = 3; source_order = 0; target_count = 0; target_order = -1; amount = 1; max_stack = 99 }
    $bagKey = [guid]::NewGuid().ToString()
    $bagResult = Invoke-CommandRpc world_bag_edit $bagEdit $bagKey
    $bagReplay = Invoke-CommandRpc world_bag_edit $bagEdit $bagKey
    $original = $bagResult.items | Where-Object id -eq $item.item_instance_id
    if ($bagResult.status -ne 'COMMITTED' -or $bagReplay.status -ne 'REPLAYED' -or $original.count -ne 2 -or
        $bagResult.inventory_revision -ne $bagReplay.inventory_revision) { throw 'The online bag command was not durable and idempotent.' }
    $gearId = [guid]::NewGuid().ToString()
    Invoke-Postgres @('-c', "INSERT INTO pj_inventory_items(item_instance_id,owner_character_id,owner_scope,definition_id,slot_index) VALUES ('$gearId','$character','CHAR_INV','NativeOnlineGear',5);") | Out-Null
    $equipKey = [guid]::NewGuid().ToString()
    $gearIntent = @{ character_id = $character; session_epoch = '1'; item = $gearId; slot = 1; equip = $true
        definition = 'NativeOnlineGear'; version = 1 }
    $equipped = Invoke-CommandRpc world_equipment_edit $gearIntent $equipKey
    if ($equipped.status -ne 'COMMITTED' -or ($equipped.items | Where-Object id -eq $gearId).equipped_slot -ne 1 -or
        (Invoke-CommandRpc world_equipment_edit $gearIntent $equipKey).status -ne 'REPLAYED') { throw 'Equipment projection or replay failed.' }
    $gearIntent.equip = $false
    $unequipped = Invoke-CommandRpc world_equipment_edit $gearIntent ([guid]::NewGuid().ToString())
    if ($unequipped.status -ne 'COMMITTED' -or ($unequipped.items | Where-Object id -eq $gearId).equipped_slot -ne 0) { throw 'Equipment removal failed.' }
    $jobId = [guid]::NewGuid().ToString()
    $startedTicks = [DateTime]::UtcNow.Ticks
    $terms = @{ recipe = 'LocalTimedRecipe'; recipe_version = 1; batches = 1; rules = ('f' * 40)
        started_ticks = [string]$startedTicks; due_ticks = [string]($startedTicks + [TimeSpan]::TicksPerMinute)
        outputs = @(@{ definition = 'FixtureOutput'; version = 1; level = 1; count = 1; max_stack = 10 }) }
    $gearRow = @{ id = $gearId; definition = 'NativeOnlineGear'; version = 1; count = 1; level = 1; bag_order = 5; escrow = $true }
    $jobIntent = @{ character_id = $character; session_epoch = '1'; expected_revision = $unequipped.inventory_revision
        kind = 'start'; job_id = $jobId; recipe = $terms.recipe; recipe_version = 1; batches = 1; rules = $terms.rules
        job_terms = $terms; changes = @($gearRow) }
    $job = Invoke-CommandRpc world_craft_commit $jobIntent $jobId
    if ($job.status -ne 'COMMITTED' -or $job.crafting_jobs[0].escrow[0].id -ne $gearId -or
        ($job.items | Where-Object id -eq $gearId)) { throw 'Craft escrow was not isolated from the bag.' }
    $gearRow.escrow = $false
    $cancel = Invoke-CommandRpc world_craft_commit @{ character_id = $character; session_epoch = '1'
        expected_revision = $job.inventory_revision; kind = 'cancel'; job_id = $jobId; changes = @($gearRow) } ([guid]::NewGuid().ToString())
    if ($cancel.status -ne 'COMMITTED' -or $cancel.crafting_jobs.Count -ne 0 -or
        ($cancel.items | Where-Object id -eq $gearId).count -ne 1) { throw 'Craft cancel did not return the original item.' }
    if ($reconnected.commerce_version -ne 1) { throw 'Missing online commerce capability.' }
    Test-OnlineCommerce
    # An exit code of zero can still contain a handled ensure or a stale Iris registry.
    # Check the UE logs before writing the success artifact. Never print login payloads.
    if ($UnrealEditor) {
        $fault = 'Handled ensure|MaxPreQueueCount|Fatal error:|\]Log\w+: Error:|LogIris: Warning: .*BroadcastLoadedModulesUpdated|LogGameMode: Warning: .*without -useperfthreads|LogPoseSearch: Warning: .*has no trajectory'
        foreach ($file in Get-ChildItem -LiteralPath $scratch -File -Filter '*.log') {
            if ($file.Name -notmatch '^(Login|Drain|Dungeon|Boundary|Chat|Public|Unreal).*\.log$') { continue }
            $first = Select-String -LiteralPath $file.FullName -Pattern $fault | Select-Object -First 1
            if ($first) { throw "UE runtime check failed. See $($file.FullName) line $($first.LineNumber)" }
        }
    }
    [ordered]@{ passed = $true; onlineCommerce = $true; unrealServicePort = [bool]$UnrealEditor; persistedItem = $item.item_instance_id; persistedQuantity = 3; pendingMailRestored = $true
        restartReplay = $replay.status; duplicate = $duplicate.status; competingClaims = $competingStatuses
        authenticatedCharacterLogin = $true; sharedChannelAfterRestart = $true; returnReplayRejectedAfterRestart = $true
        serverOnlyChannelRouting = $true; directAndRoutedTicketsShareCapacity = $true; publicRegionRoundTripEpochs = $publicRegionEpochs
        publicRegionGameTravel = $publicTravel
        onlineBagSplitCommitted = $true
        onlineEquipmentCommitted = $true; onlineCraftEscrowRestored = $true
        onlineQuestItemsAndExperienceCommitted = $true; onlineQuestFullBagRolledBack = $true; onlineQuestReplay = $questReplay.status
        onlineQuestHistoryAfterRestart = $true
        chatBlockAfterRestartAndFencing = $true
        gameLoginAndReplicatedInventory = [bool]$VerifyGameLogin
        gameQuestRewardAndHistory = [bool]$VerifyGameLogin
        gameChatBlockRoundTrip = [bool]$VerifyGameLogin
        gameWorldChatDeliveredAndMuted = [bool]$VerifyGameChat
        databaseGuildMembershipAndEcho = [bool]$VerifyGameChat
        partyRpcAcrossRestart = [bool]$VerifyPartyApi
        partyRelayRevision = [bool]$VerifyPartyApi
        regionBoundaryRoundTrip = [bool]$VerifyRegionBoundary
        regionShallowContinuity = [bool]$VerifyBoundaryContinuity
        regionOfflineRecoveryMove = [bool]($VerifyBoundaryContinuity -and !$VerifyRollingRegion)
        regionConnectedTraversal = [bool]$VerifyRollingRegion
        regionOccupiedHandoff = [bool]$VerifyRollingRegion
        regionClientTiming = $regionClientTiming
        regionPressure = $verifiedRegionPressure
        regionOpposingReservations = [bool]$VerifyBoundaryContinuity
        marketScaleProbe = [bool]$VerifyMarketScale
        indexedChatAndCommerceCapability = [bool]$VerifyGameChat
        connectedPlayerDrain = [bool]$VerifyServerDrain
        postgresDungeonRoundTrip = ($VerifyOnlineDungeon -or $VerifyDungeonAdvancement -or $VerifyAuthoredSandbox)
        postgresDungeonAdvancement = [bool]$VerifyDungeonAdvancement
        authoredSandboxCraftAndBoss = [bool]$VerifyAuthoredSandbox
        currencyBalance = $gold.currency_balance; ledgerNet = $netCurrency } |
        ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $scratch 'verification.json') -Encoding utf8
    Write-Output "Nakama and PostgreSQL loopback restart checks passed. $scratch"
} finally {
    try { Stop-Nakama; Stop-Postgres }
    finally {
        $env:PGPASSWORD = $previousPassword
        foreach ($file in $passwordFile, $config) { if (Test-Path -LiteralPath $file) { Remove-Item -LiteralPath $file } }
    }
}
