using UnrealBuildTool;

// Phase 5 Step 7 -- lightweight GPU-compute module for the acoustic FDTD solver. SEPARATE from the
// gameplay runtime module because a module that registers global shaders (IMPLEMENT_GLOBAL_SHADER) must
// load at "PostConfigInit" (before the engine finalises shader types), which is far too early for the
// gameplay module's Engine/Chaos/Niagara dependencies. This module depends only on Core/RenderCore/RHI,
// so it can load that early. It exposes a plain C++ dispatch API the gameplay module calls (Step 7d+).
public class RealisticExplosionsGPU : ModuleRules
{
	public RealisticExplosionsGPU(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				// FGlobalShader + RenderGraph (RDG) + FComputeShaderUtils + AddShaderSourceDirectoryMapping.
				"RenderCore",
				// RHI types + FRHIGPUBufferReadback.
				"RHI",
				// IPluginManager for the plugin shader-source directory mapping.
				"Projects",
			}
			);
	}
}
