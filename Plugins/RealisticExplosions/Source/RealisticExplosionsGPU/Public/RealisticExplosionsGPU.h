#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

/**
 * Phase 5 Step 7 -- GPU-compute module for the acoustic FDTD solver (compute-shader RHI path).
 * Loads at PostConfigInit (required for global-shader registration) and maps the plugin /Shaders dir.
 * Kept separate from the gameplay runtime module, which loads too late for global shaders.
 */
class FRealisticExplosionsGPUModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
