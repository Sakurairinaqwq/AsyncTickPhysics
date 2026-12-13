using UnrealBuildTool;

public class AsyncTickPhysicsTests : ModuleRules
{
	public AsyncTickPhysicsTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "PhysicsCore", "Chaos", "AsyncTickPhysics" });
	}
}


