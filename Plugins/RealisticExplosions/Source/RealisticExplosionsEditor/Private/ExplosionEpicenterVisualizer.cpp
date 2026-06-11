#include "ExplosionEpicenterVisualizer.h"

#include "SceneManagement.h"            // FPrimitiveDrawInterface, DrawWireSphere, DrawDirectionalArrow
#include "Components/ActorComponent.h"

#include "ExplosionEpicenter.h"
#include "ExplosionProfile.h"
#include "ExplosionMathLibrary.h"
#include "ExplosionTypes.h"

void FExplosionEpicenterVisualizer::DrawVisualization(const UActorComponent* Component,
	const FSceneView* /*View*/, FPrimitiveDrawInterface* PDI)
{
	const AExplosionEpicenter* Epicenter = Component ? Cast<AExplosionEpicenter>(Component->GetOwner()) : nullptr;
	if (!Epicenter || !Epicenter->Profile)
	{
		return;
	}

	const UExplosionProfile* Profile = Epicenter->Profile;
	const FVector Center = Epicenter->GetActorLocation();
	const double EffectiveTNT = Profile->GetEffectiveTNTMass_kg();
	const float FireballRadius_cm = static_cast<float>(UExplosionMathLibrary::FireballRadius(EffectiveTNT) * 100.0);

	// Fireball-size ring (orange) -- a quick "how big is this charge" read at edit time.
	DrawWireSphere(PDI, Center, FLinearColor(1.0f, 0.45f, 0.0f), FireballRadius_cm, 32, SDPG_World, 1.5f);

	// Charge AXIS arrow -- visualizes the directional charge (Step 1). Sphere = silver/inert; others cyan.
	FVector Axis = Profile->Geometry.AxisDirection;
	if (Axis.Normalize())
	{
		const float ArrowLength = FMath::Max(FireballRadius_cm * 2.0f, 100.0f);
		const FLinearColor AxisColor = (Profile->Geometry.Shape == EChargeShape::Sphere)
			? FLinearColor::Gray
			: FLinearColor(0.0f, 1.0f, 1.0f);

		FMatrix ArrowToWorld = FRotationMatrix::MakeFromX(Axis);
		ArrowToWorld.SetOrigin(Center);
		DrawDirectionalArrow(PDI, ArrowToWorld, AxisColor, ArrowLength,
			/*ArrowSize=*/ ArrowLength * 0.15f, SDPG_World, /*Thickness=*/ 2.0f);
	}
}
