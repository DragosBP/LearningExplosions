#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "ExplosionProfileFactory.generated.h"

/**
 * Content-browser factory for UExplosionProfile assets. UFactory CDOs with bCreateNew are
 * auto-discovered by the editor, so this adds an "Explosion Profile" entry to the Add menu.
 */
UCLASS()
class UExplosionProfileFactory : public UFactory
{
	GENERATED_BODY()

public:
	UExplosionProfileFactory();

	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName,
		EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
};
