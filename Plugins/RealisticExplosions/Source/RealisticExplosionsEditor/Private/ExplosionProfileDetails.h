#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"

class IDetailLayoutBuilder;

/**
 * Detail-panel customization for UExplosionProfile: adds a read-only "Derived" category showing
 * values computed from the authored fields (effective TNT mass, fireball radius).
 */
class FExplosionProfileDetails : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
};
