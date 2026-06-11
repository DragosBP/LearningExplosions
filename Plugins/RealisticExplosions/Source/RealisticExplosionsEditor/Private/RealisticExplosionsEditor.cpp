#include "RealisticExplosionsEditor.h"

#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"               // GUnrealEd

#include "ExplosionProfile.h"
#include "ExplosionSolverComponent.h"
#include "ExplosionProfileDetails.h"
#include "ExplosionEpicenterVisualizer.h"

#define LOCTEXT_NAMESPACE "RealisticExplosionsEditor"

void FRealisticExplosionsEditorModule::StartupModule()
{
	UE_LOG(LogTemp, Display, TEXT("RX: RealisticExplosionsEditor module started (customization + factory + visualizer)."));

	// IDetailCustomization for the profile asset. LoadModulePtr -> null in a context without the
	// PropertyEditor module (e.g. a bare commandlet), keeping this safe for headless automation runs.
	if (FPropertyEditorModule* PropertyEditor =
			FModuleManager::LoadModulePtr<FPropertyEditorModule>("PropertyEditor"))
	{
		PropertyEditor->RegisterCustomClassLayout(
			UExplosionProfile::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FExplosionProfileDetails::MakeInstance));
		PropertyEditor->NotifyCustomizationModuleChanged();
	}

	// Component visualizer. GUnrealEd is null in a commandlet -> registration is simply skipped there.
	if (GUnrealEd)
	{
		TSharedPtr<FComponentVisualizer> Visualizer = MakeShareable(new FExplosionEpicenterVisualizer);
		RegisteredVisualizerComponentName = UExplosionSolverComponent::StaticClass()->GetFName();
		GUnrealEd->RegisterComponentVisualizer(RegisteredVisualizerComponentName, Visualizer);
		Visualizer->OnRegister();
	}
}

void FRealisticExplosionsEditorModule::ShutdownModule()
{
	if (FPropertyEditorModule* PropertyEditor =
			FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
	{
		PropertyEditor->UnregisterCustomClassLayout(UExplosionProfile::StaticClass()->GetFName());
	}

	if (GUnrealEd && !RegisteredVisualizerComponentName.IsNone())
	{
		GUnrealEd->UnregisterComponentVisualizer(RegisteredVisualizerComponentName);
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FRealisticExplosionsEditorModule, RealisticExplosionsEditor)
