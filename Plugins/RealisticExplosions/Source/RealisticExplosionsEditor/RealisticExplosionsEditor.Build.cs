using UnrealBuildTool;

public class RealisticExplosionsEditor : ModuleRules
{
	public RealisticExplosionsEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"RealisticExplosions",   // the runtime module: UExplosionProfile / components / math library
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UnrealEd",         // GUnrealEd, FComponentVisualizer, UFactory
			"PropertyEditor",   // IDetailCustomization, FPropertyEditorModule
			"Slate",
			"SlateCore",
			"InputCore",
		});
	}
}
