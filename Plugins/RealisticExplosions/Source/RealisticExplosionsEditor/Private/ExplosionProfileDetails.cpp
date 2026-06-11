#include "ExplosionProfileDetails.h"

#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "Widgets/Text/STextBlock.h"

#include "ExplosionProfile.h"
#include "ExplosionMathLibrary.h"

#define LOCTEXT_NAMESPACE "ExplosionProfileDetails"

TSharedRef<IDetailCustomization> FExplosionProfileDetails::MakeInstance()
{
	return MakeShareable(new FExplosionProfileDetails);
}

void FExplosionProfileDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailBuilder.GetObjectsBeingCustomized(Objects);

	TWeakObjectPtr<UExplosionProfile> Profile;
	for (const TWeakObjectPtr<UObject>& Object : Objects)
	{
		if (UExplosionProfile* P = Cast<UExplosionProfile>(Object.Get()))
		{
			Profile = P;
			break;
		}
	}

	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(
		TEXT("Derived"), LOCTEXT("DerivedCategory", "Derived (read-only)"), ECategoryPriority::Important);

	// Effective TNT-equivalent mass (charge mass * relative effectiveness).
	Category.AddCustomRow(LOCTEXT("EffTNTFilter", "Effective TNT"))
		.NameContent()
		[
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text(LOCTEXT("EffTNTLabel", "Effective TNT (kg)"))
		]
		.ValueContent()
		[
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text_Lambda([Profile]()
			{
				const double Mass = Profile.IsValid() ? Profile->GetEffectiveTNTMass_kg() : 0.0;
				return FText::FromString(FString::Printf(TEXT("%.3f"), Mass));
			})
		];

	// Brode fireball radius from the effective mass.
	Category.AddCustomRow(LOCTEXT("FireballFilter", "Fireball radius"))
		.NameContent()
		[
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text(LOCTEXT("FireballLabel", "Fireball radius (m)"))
		]
		.ValueContent()
		[
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text_Lambda([Profile]()
			{
				const double Mass = Profile.IsValid() ? Profile->GetEffectiveTNTMass_kg() : 0.0;
				return FText::FromString(FString::Printf(TEXT("%.2f"), UExplosionMathLibrary::FireballRadius(Mass)));
			})
		];
}

#undef LOCTEXT_NAMESPACE
