using UnrealBuildTool;
using System.Collections.Generic;

public class SoulslikeTarget : TargetRules
{
	public SoulslikeTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("Soulslike");
	}
}
