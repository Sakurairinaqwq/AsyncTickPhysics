using UnrealBuildTool;

public class AsyncTickPhysics : ModuleRules
{
	public AsyncTickPhysics(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
		PrivateDependencyModuleNames.AddRange(new[] { "PhysicsCore", "Chaos" });
	}
}
