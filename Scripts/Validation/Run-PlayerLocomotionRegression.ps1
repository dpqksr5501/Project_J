param(
    [Parameter(Mandatory=$true)][ValidatePattern('^[A-Za-z0-9_-]+$')][string]$RunName,
    [string]$EngineRoot='C:/Program Files/Epic Games/UE_5.9'
)
$ErrorActionPreference='Stop'
$root=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$conflicts=@(Get-CimInstance Win32_Process | Where-Object Name -match '^(UnrealEditor|UnrealEditor-Cmd|UnrealBuildTool|dotnet|LiveCodingConsole|MSBuild|ShaderCompileWorker)\.exe$')
if($conflicts.Count){throw 'Wait for the active engine/build processes to finish. No process was stopped.'}
$out=Join-Path $root "Saved/Validation/PlayerLocomotion/$RunName"
if(Test-Path -LiteralPath $out){throw 'Choose a new RunName to preserve previous evidence.'}
New-Item -ItemType Directory -Path $out | Out-Null
$tests='ProjectJ.PlayerLocomotion+ProjectJ.Mover+ProjectJ.NetworkPrediction+ProjectJ.Warnings+ProjectJ.Foley+ProjectJ.RuntimeOwnership.SprintMovePrediction+ProjectJ.RuntimeOwnership.AnimationProxyPinsQueuedAssets+ProjectJ.RuntimeOwnership.LocomotionTagLease+ProjectJ.SourceAudit2.RemoteJumpDeadline+ProjectJ.Integrated.NativeNavMovement+ProjectJ.Integrated.MovingTargetPursuit+ProjectJ.Animation.VisualBudget.Lifecycle'
$tests+='+System.Core.Experimental.UnifiedError.CreateErrorMessage+Core.Logging.StructuredLogFormat'
$tests+='+ProjectJ.Internal.Updates.UrgentAnimationWindow'
$tests+='+ProjectJ.Crowd.OptimizationDefaults+ProjectJ.Net.IrisCombatPrioritizerPolicy'
$tests+='+ProjectJ.Foundation.Network.InterpolationViewLifetime+ProjectJ.Foundation.Network.RealtimeProtocolAdmission'
$attackContracts=@('ProjectJ.NPCGameplay.GroundRootMotion','ProjectJ.Integrated.NPCAttackContract',
    'ProjectJ.NPCGameplay.CanonicalMeleeCompatibleSkeleton','ProjectJ.Combat.AuthoredDamageContract')
$tests+='+'+($attackContracts -join '+')
$serverTests=@('ProjectJ.Server.GovernorAndCrowdDensity500','ProjectJ.Server.GovernorTierHold','ProjectJ.Server.GovernorBurstRecovery','ProjectJ.Server.CrowdAudienceGovernorTransitions200','ProjectJ.Server.IrisConnectionLimits','ProjectJ.Combat.DedicatedLiveSocketWindows')
$tests+='+'+($serverTests -join '+')
$ownershipTests=@('ProjectJ.Components.AnimationDemandComposition','ProjectJ.RuntimeOwnership.MontageBlendOutDrainsBeforeBudget')
$tests+='+'+($ownershipTests -join '+')
$tests+='+ProjectJ.Architecture.Handover.PlayerCharacterSerialization+ProjectJ.AssetArchitecture.AuthoredCombatInterface+ProjectJ.Reaudit.AuthoredBodyRole'
$tests+='+ProjectJ.Modernization.EquipmentLoadLifecycle+ProjectJ.GroupA.EquipmentRetry+ProjectJ.Continuation.VisualAssetAdmissions'
$tests+='+ProjectJ.RuntimeOwnership.QuestRetirement+ProjectJ.PlayerMaturity.Mount.+ProjectJ.Internal.Mount+ProjectJ.Maturity.Mount.LandingRecovery'
$tests+='+ProjectJ.Animation+ProjectJ.Presentation+ProjectJ.Combat.Canonical+ProjectJ.Combat.SSR+ProjectJ.Maturity.Combat.HitWindowOwnership+ProjectJ.Continuation.QueuedInputOrigin+ProjectJ.Continuation.MoveIntentOrder+ProjectJ.Internal.Input+ProjectJ.GroupB.AnimationContractAudit+ProjectJ.SourceAudit3'
$arguments=@("$root/Project_J.uproject",'-NullRHI','-unattended','-nosound','-NoLiveCoding','-nop4','-nosplash','-LogCmds=LogAutomationTest Log',
    "-ExecCmds=Automation RunTests $tests",'-TestExit=Automation Test Queue Empty',
    "-ReportExportPath=$out/Automation","-abslog=$out/Run.log")
. "$PSScriptRoot/EditorFixtureHost.ps1"
$arguments += (Get-ProjectJFixtureHost -Mode Automation).Arguments
$quoted=($arguments | ForEach-Object { '"'+$_+'"' }) -join ' '
$process=Start-Process -FilePath "$EngineRoot/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" -ArgumentList $quoted -WindowStyle Hidden -PassThru
$nativeHandle=$process.Handle
$process.WaitForExit()
if($null -eq $process.ExitCode -or $process.ExitCode -ne 0){throw "Automation process failed; inspect $out/Run.log"}
# Python discovery errors precede the requested tests and are not in the report.
if (Select-String -LiteralPath "$out/Run.log" -Quiet -Pattern 'LogPythonScriptPluginTests: Error:|LogTextureGraph: Warning: serialize Var v-1: NOT FOUND for None|LogAutomationTest: Warning: Smoke tests took .*UnifiedError') {
    throw "Editor startup regression. Inspect $out/Run.log"
}
$report=Get-Content -LiteralPath "$out/Automation/index.json" -Raw | ConvertFrom-Json
if($report.failed -or $report.notRun -or $report.succeededWithWarnings -or $report.succeeded -lt 87){throw "Incomplete, warning-bearing or failed regression: $out"}
$required=@('ProjectJ.Mover.RepossessPreservesAttributes','ProjectJ.Mover.FlightSolverReplicationOrder','ProjectJ.Mover.PresentationQualityAdmission','ProjectJ.PlayerLocomotion.ConfirmedLandingWithoutSampling','ProjectJ.RuntimeOwnership.QuestRetirement')
$required+=@('ProjectJ.PlayerLocomotion.StrafeDirectionPolicy','ProjectJ.PlayerLocomotion.StrafeInputFamily','ProjectJ.PlayerLocomotion.SourceBindingLifetime','ProjectJ.Animation.BodyQualitySourceLifetime','ProjectJ.Presentation.StableGripTargetsAndAuthoredAlpha','ProjectJ.Combat.CanonicalBladeTrajectory','ProjectJ.SourceAudit3.MovementOwnerAndTimers')
$required+=@('ProjectJ.Animation.Budget.ObserverRuntime','ProjectJ.Animation.RemoteMontageTiming','ProjectJ.Animation.BodyMontageTiming','ProjectJ.SourceAudit3.BudgetAuthoringContract')
$required+=$attackContracts
$required+=$serverTests
$required+=$ownershipTests
$required+='ProjectJ.Mover.RemoteFallingTrajectory'
$required+='ProjectJ.Internal.Updates.UrgentAnimationWindow'
$required+=@('ProjectJ.Crowd.OptimizationDefaults','ProjectJ.Net.IrisCombatPrioritizerPolicy','ProjectJ.PlayerLocomotion.AimEquilibrium')
$required+='ProjectJ.Mover.TrajectoryHistory'
$required+=@('ProjectJ.Foundation.Network.InterpolationViewLifetime','ProjectJ.Foundation.Network.RealtimeProtocolAdmission','ProjectJ.Mover.PreparedGroundPrediction','ProjectJ.Mover.SyncModeCodec','ProjectJ.Mover.InterpolatedInputOwnership','ProjectJ.NetworkPrediction.BlobDelta.BoundedWordCodec')
foreach($name in $required){if(@($report.tests|Where-Object {$_.fullTestPath -eq $name -and $_.state -eq 'Success' -and $_.errors -eq 0 -and $_.warnings -eq 0}).Count -ne 1){throw "Required Mover regression missing/failed: $name"}}
$report.tests | Select-Object fullTestPath,state
Write-Output "Player locomotion regression passed. Actual pose, live input and network fixtures are documented separately: $out"
