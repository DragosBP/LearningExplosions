#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

/**
 * Phase 4 Step 7 -- editor-only module for the RealisticExplosions plugin. Registers:
 *   - an IDetailCustomization for UExplosionProfile (derived read-only readouts),
 *   - a UFactory so profiles can be created from the content browser (auto-discovered),
 *   - an FComponentVisualizer that previews the charge axis + fireball size on the epicenter.
 * Kept out of the runtime module so none of this ships in cooked builds.
 */
class FRealisticExplosionsEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	/** Component class the visualizer was registered for (cached so ShutdownModule can unregister). */
	FName RegisteredVisualizerComponentName;
};
