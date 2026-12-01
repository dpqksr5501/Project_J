$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../Audit/Continuation-EnginePaths.ps1"

$testRoot = Join-Path ([IO.Path]::GetTempPath()) ('Project J runner test ' + [guid]::NewGuid().ToString('N'))
$fakeProgramFiles = Join-Path $testRoot 'Program Files'
$default = Join-Path $fakeProgramFiles 'Epic Games/UE_5.9'
$alternate = Join-Path $testRoot 'Engine [alternate]'
$tools = @{
    Build = 'Engine/Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.exe'
    Editor = 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
}
$oldProgramFiles = $env:ProgramFiles
$oldOverride = $env:PROJECT_J_ENGINE_ROOT
try {
    foreach ($root in @($default, $alternate)) {
        foreach ($path in $tools.Values) {
            $file = Join-Path $root $path
            [void][IO.Directory]::CreateDirectory((Split-Path -Parent $file))
            [IO.File]::WriteAllText($file, 'Mock executable, never launched')
        }
    }
    $env:ProgramFiles = $fakeProgramFiles
    $env:PROJECT_J_ENGINE_ROOT = ''
    foreach ($tool in $tools.Keys) {
        $expected = (Resolve-Path -LiteralPath (Join-Path $default $tools[$tool])).Path
        if ((Resolve-ContinuationEngineTool -Tool $tool) -cne $expected) { throw "Default $tool resolution failed." }
        $env:PROJECT_J_ENGINE_ROOT = $alternate
        $different = (Resolve-Path -LiteralPath (Join-Path $alternate $tools[$tool])).Path
        if ((Resolve-ContinuationEngineTool -Tool $tool) -cne $different) { throw "Environment $tool resolution failed." }
        if ((Resolve-ContinuationEngineTool -EngineRoot $default -Tool $tool) -cne $expected) { throw "Explicit $tool precedence failed." }
        $env:PROJECT_J_ENGINE_ROOT = ''
    }
    $failures = @()
    foreach ($runner in 'Run-ContinuationBuild.ps1','Run-ContinuationTests.ps1') {
        try { & "$PSScriptRoot/../Audit/$runner" -Name MustFailBeforeCreatingOutput -EngineRoot (Join-Path $testRoot 'missing') }
        catch { $failures += $_.Exception.Message }
    }
    if ($failures.Count -ne 2 -or @($failures | Where-Object { $_ -notmatch '^Unreal (Build|Editor) executable missing' }).Count) {
        throw 'Missing override did not fail at the runner entry point.'
    }
    Write-Output '8 engine-path checks passed with fake executables.'
}
finally {
    $env:ProgramFiles = $oldProgramFiles
    $env:PROJECT_J_ENGINE_ROOT = $oldOverride
    foreach ($root in @($default, $alternate)) {
        foreach ($relative in $tools.Values) {
            $file = Join-Path $root $relative
            if ([IO.File]::Exists($file)) { [IO.File]::Delete($file) }
            for ($parent = [IO.Path]::GetDirectoryName($file); $parent.StartsWith($testRoot + [IO.Path]::DirectorySeparatorChar); $parent = [IO.Path]::GetDirectoryName($parent)) {
                if ([IO.Directory]::Exists($parent) -and [IO.Directory]::GetFileSystemEntries($parent).Length -eq 0) { [IO.Directory]::Delete($parent) }
            }
        }
    }
    if ([IO.Directory]::Exists($testRoot) -and [IO.Directory]::GetFileSystemEntries($testRoot).Length -eq 0) { [IO.Directory]::Delete($testRoot) }
}
