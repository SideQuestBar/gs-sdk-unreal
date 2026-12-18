// Copyright (c) 2026 SideQuest Bar / Sealman Studio. MIT License.

using UnrealBuildTool;

public class SideQuest : ModuleRules
{
	public SideQuest(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });
		PrivateDependencyModuleNames.AddRange(new string[] { "HTTP", "Json", "ImageCore", "ImageWrapper" });
	}
}
