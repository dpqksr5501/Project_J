function Resolve-ContinuationEngineTool {
    param(
        [string]$EngineRoot,
        [Parameter(Mandatory)][ValidateSet('Build','Editor')][string]$Tool
    )
    if ([string]::IsNullOrWhiteSpace($EngineRoot)) { $EngineRoot = $env:PROJECT_J_ENGINE_ROOT }
    if ([string]::IsNullOrWhiteSpace($EngineRoot)) { $EngineRoot = Join-Path $env:ProgramFiles 'Epic Games/UE_5.9' }
    $relative = if ($Tool -eq 'Build') {
        'Engine/Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.exe'
    } else {
        'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
    }
    $candidate = Join-Path $EngineRoot $relative
    if (!(Test-Path -LiteralPath $candidate -PathType Leaf)) {
        throw "Unreal $Tool executable missing at '$candidate'. Specify -EngineRoot or PROJECT_J_ENGINE_ROOT."
    }
    return (Resolve-Path -LiteralPath $candidate).Path
}
