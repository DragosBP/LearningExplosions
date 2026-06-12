#include "RealisticExplosionsGPU.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "ShaderCore.h"   // AddShaderSourceDirectoryMapping

#define LOCTEXT_NAMESPACE "FRealisticExplosionsGPUModule"

void FRealisticExplosionsGPUModule::StartupModule()
{
	// Map the plugin's /Shaders dir to the virtual path the .usf files are addressed by
	// (/Plugin/RealisticExplosions/...). Must happen before the global shaders compile.
	if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("RealisticExplosions")))
	{
		const FString ShaderDir = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Shaders"));
		AddShaderSourceDirectoryMapping(TEXT("/Plugin/RealisticExplosions"), ShaderDir);
	}
}

void FRealisticExplosionsGPUModule::ShutdownModule()
{
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FRealisticExplosionsGPUModule, RealisticExplosionsGPU)
