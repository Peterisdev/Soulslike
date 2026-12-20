using UnrealBuildTool;
using System.Collections.Generic;

public class SoulslikeEditorTarget : TargetRules
{
	public SoulslikeEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("Soulslike");
	}
}
