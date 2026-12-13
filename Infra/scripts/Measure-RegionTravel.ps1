# Read only the fixture's client log. Never emit login URLs or tokens.
param(
    [Parameter(Mandatory)][string]$ClientLog,
    [switch]$RequireClassReuse
)
$ErrorActionPreference = 'Stop'
$visits = [Collections.Generic.List[object]]::new()
$visit = $null
$complete = $false
foreach ($line in [IO.File]::ReadLines((Resolve-Path -LiteralPath $ClientLog).Path)) {
    if ($line -notmatch '^\[(\d{4}\.\d\d\.\d\d-\d\d\.\d\d\.\d\d:\d{3})\]\[\s*\d+\](.+)$') { continue }
    $body = $Matches[2]
    $clock = $Matches[1]
    if ($body -match '^LogNet: Browse: 127\.0\.0\.1:(\d+)\b') {
        if ($visit -or $complete) { throw 'Overlapping or unexpected boundary connection attempt.' }
        $visit = [ordered]@{
            port = [int]$Matches[1]
            start = [datetime]::ParseExact($clock, 'yyyy.MM.dd-HH.mm.ss:fff', [cultureinfo]::InvariantCulture)
            shutdown = 0
            welcomeMs = $null
            loadedMs = $null
            reused = $false
        }
    } elseif ($body -match ' BOUNDARY_ROUND_TRIP_COMPLETE$') {
        if ($visit -or $complete -or $visits.Count -ne 3) { throw 'Invalid boundary completion order.' }
        $complete = $true
    } elseif ($visit) {
        $now = [datetime]::ParseExact($clock, 'yyyy.MM.dd-HH.mm.ss:fff', [cultureinfo]::InvariantCulture)
        $ms = [int]($now - $visit.start).TotalMilliseconds
        if ($body -match '^LogNet: World NetDriver shutdown .+\[GameNetDriver\]') {
            ++$visit.shutdown
        } elseif ($body -match '^LogNet: Welcomed by server') {
            if ($null -ne $visit.welcomeMs -or $ms -lt 0) { throw 'Invalid welcome.' }
            $visit.welcomeMs = $ms
        } elseif ($body -match '^LogLoad: Took .* to LoadMap\(/Engine/Maps/Entry\)') {
            if ($null -eq $visit.welcomeMs -or $null -ne $visit.loadedMs -or $ms -lt $visit.welcomeMs) { throw 'Invalid map load.' }
            $visit.loadedMs = $ms
        } elseif ($body -match 'Region avatar class released after possession, reused=(\d+)$') {
            if ($null -eq $visit.loadedMs -or $visit.reused -or $Matches[1] -ne '1' -or !$visits.Count) { throw 'Invalid avatar class handoff.' }
            $visit.reused = $true
        } elseif ($body -match ' BOUNDARY_POSSESSED$') {
            $moving = $visits.Count -gt 0
            if ($null -eq $visit.loadedMs -or $ms -lt $visit.loadedMs -or $visit.shutdown -ne [int]$moving -or
                ($RequireClassReuse -and $moving -and !$visit.reused)) { throw 'Incomplete region travel evidence.' }
            $visits.Add([pscustomobject]@{
                port=$visit.port; welcomeMs=$visit.welcomeMs; mapReadyMs=$visit.loadedMs
                possessionMs=$ms; afterLoadMs=$ms-$visit.loadedMs; reusedClass=$visit.reused
            })
            $visit = $null
        }
    } elseif ($body -match ' BOUNDARY_POSSESSED$|Region avatar class released after possession') {
        throw 'Orphaned possession or class release.'
    }
}
if (!$complete -or $visits[0].port -ne $visits[2].port -or $visits[0].port -eq $visits[1].port) {
    throw 'Client did not complete a round trip between two distinct workers.'
}
$visits
