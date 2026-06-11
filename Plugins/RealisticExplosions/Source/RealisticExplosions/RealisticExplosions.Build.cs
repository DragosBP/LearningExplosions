// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class RealisticExplosions : ModuleRules
{
	public RealisticExplosions(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicIncludePaths.AddRange(
			new string[] {
				// ... add public include paths required here ...
			}
			);
				
		
		PrivateIncludePaths.AddRange(
			new string[] {
				// ... add other private include paths required here ...
			}
			);
			
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				// UExplosionSolverComponent inherits UFieldSystemComponent and dispatches
				// FFieldSystemCommand to Chaos. See memory: project-realexplosion.
				"PhysicsCore",
				"Chaos",
				"ChaosCore",
				"ChaosSolverEngine",
				"FieldSystemEngine",
				// Step 7: UGeometryCollectionComponent + OnChaosBreakEvent for cluster strain
				// dispatch + break-event subscription.
				"GeometryCollectionEngine",
				"Niagara",
				// Phase 4 Step 3: UExplosionLabDeveloperSettings : UDeveloperSettings (project-wide
				// defaults under Project Settings -> Plugins -> Real Explosion).
				"DeveloperSettings",
			}
			);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"Slate",
				"SlateCore",
				// ... add private dependencies that you statically link with here ...	
			}
			);
		
		
		DynamicallyLoadedModuleNames.AddRange(
			new string[]
			{
				// ... add any modules that your module loads dynamically here ...
			}
			);
	}
}
