# Only for unattended UnrealEditor fixture processes. AllToolsets otherwise
# pulls editor-only authoring dependencies (including TextureGraph) back in.
function Get-ProjectJFixtureHost {
    param([ValidateSet('Network','Automation')][string]$Mode)
    $plugins = @('AllToolsets')
    $options = @('-ini:EditorPerProjectUserSettings:[/Script/ModelContextProtocol.ModelContextProtocolSettings]:bAutoStartServer=False')
    if ($Mode -eq 'Network') {
        $plugins += @('EditorToolset','AutomationTestToolset','ToolsetRegistry')
        # No editor UI/purpose rows exist in -game or -server. TEDS.Enable is
        # read-only and must be supplied before TedsCore starts.
        $options += @('-ini:Engine:[ConsoleVariables]:TEDS.Enable=0','-DisablePython')
    } else {
        # The Core format tests assert English strings. Avoid reloading all
        # localized resources on each transition in this isolated process.
        # EditorToolset's Python test discovery imports unreal.BlueprintToolset.
        # Declare this dependency explicitly without enabling every authoring tool.
        $options += @('-culture=en','-EnablePlugins=BlueprintToolsets')
    }
    [pscustomobject]@{
        DisabledPlugins = $plugins
        Arguments = @("-DisablePlugins=$($plugins -join ',')") + $options
    }
}
