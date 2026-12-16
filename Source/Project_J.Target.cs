// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.Collections.Generic;

public class Project_JTarget : TargetRules
{
	public Project_JTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.V8;
		IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
		// Match the installed engine's Default dependency-cache partition
		// while retaining non-unity compilation without -DisableUnity.
		bUseUnityBuild = false;
		// Installed engines ship a fixed SQLiteCore and reject unique target environments.
		if (Target.Platform == UnrealTargetPlatform.Linux && !bIsEngineInstalled)
		{
			// Match Project_JServer.Target.cs: use upstream POSIX SQLite VFS for local profile DBs.
			BuildEnvironment = TargetBuildEnvironment.Unique;
			bCompileCustomSQLitePlatform = false;
		}
		ExtraModuleNames.AddRange(new string[] { "Project_J", "Project_JCore", "Project_JMMO", "Project_JGAS", "Project_JMount", "Project_JCharacter" });
	}
}
