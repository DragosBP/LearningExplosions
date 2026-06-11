#include "ExplosionProfileFactory.h"
#include "ExplosionProfile.h"

UExplosionProfileFactory::UExplosionProfileFactory()
{
	SupportedClass = UExplosionProfile::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UExplosionProfileFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName,
	EObjectFlags Flags, UObject* /*Context*/, FFeedbackContext* /*Warn*/)
{
	return NewObject<UExplosionProfile>(InParent, InClass, InName, Flags);
}
