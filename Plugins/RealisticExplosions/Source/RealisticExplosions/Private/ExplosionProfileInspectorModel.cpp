#include "ExplosionProfileInspectorModel.h"

#include "ExplosionProfile.h"
#include "ExplosionEpicenter.h"
#include "UObject/UnrealType.h"        // FProperty, FNumericProperty, FBoolProperty, ...
#include "UObject/EnumProperty.h"      // FEnumProperty

namespace
{
	/** The numeric property carrying an enum row's underlying value (FEnumProperty or FByteProperty). */
	FNumericProperty* EnumUnderlying(const FExplosionInspectorBinding& B)
	{
		if (FEnumProperty* EP = CastField<FEnumProperty>(B.Prop))
		{
			return EP->GetUnderlyingProperty();
		}
		return CastField<FNumericProperty>(B.Prop);   // FByteProperty is an FNumericProperty
	}
}

void UExplosionProfileInspectorModel::BuildFromProfile(UExplosionProfile* Source)
{
	Rows.Reset();
	Bindings.Reset();
	EditedProfile = nullptr;

	if (!Source)
	{
		return;
	}

	// Duplicate FIRST -- editing a live UDataAsset would mutate the source asset on disk.
	EditedProfile = DuplicateObject<UExplosionProfile>(Source, this);
	if (!EditedProfile)
	{
		return;
	}

	Walk(UExplosionProfile::StaticClass(), EditedProfile, NAME_None);
}

void UExplosionProfileInspectorModel::Walk(UStruct* Struct, void* Container, FName Group)
{
	if (!Struct || !Container)
	{
		return;
	}

	for (TFieldIterator<FProperty> It(Struct); It; ++It)
	{
		FProperty* P = *It;

		// Editable scalars only (EditAnywhere / EditDefaultsOnly, not VisibleAnywhere/EditConst).
		if (!P->HasAnyPropertyFlags(CPF_Edit) || P->HasAnyPropertyFlags(CPF_EditConst))
		{
			continue;
		}

		void* ValuePtr = P->ContainerPtrToValuePtr<void>(Container);

		EExplosionParamType Type = EExplosionParamType::Real;
		UEnum* EnumPtr = nullptr;

		if (P->IsA<FDoubleProperty>() || P->IsA<FFloatProperty>())
		{
			Type = EExplosionParamType::Real;
		}
		else if (P->IsA<FIntProperty>())
		{
			Type = EExplosionParamType::Int;
		}
		else if (P->IsA<FBoolProperty>())
		{
			Type = EExplosionParamType::Bool;
		}
		else if (FEnumProperty* EP = CastField<FEnumProperty>(P))
		{
			Type = EExplosionParamType::Enum;
			EnumPtr = EP->GetEnum();
		}
		else if (FByteProperty* BP = CastField<FByteProperty>(P))
		{
			if (BP->Enum)
			{
				Type = EExplosionParamType::Enum;
				EnumPtr = BP->Enum;
			}
			else
			{
				Type = EExplosionParamType::Int;
			}
		}
		else if (FStructProperty* SP = CastField<FStructProperty>(P))
		{
			if (SP->Struct == TBaseStructure<FVector>::Get())
			{
				Type = EExplosionParamType::Vector;
			}
			else
			{
				// Recurse into the nested struct (e.g. FChargeGeometry -> Shape / AspectRatio / Axis).
				Walk(SP->Struct, ValuePtr, P->GetFName());
				continue;
			}
		}
		else
		{
			// Object / soft-object / class / text / string (Niagara, MPC, DamageType, DisplayName) ->
			// not part of a physics-tuning inspector.
			continue;
		}

		FExplosionParamRow Row;
		Row.Index = Rows.Num();
		Row.Name = P->GetFName();
		Row.Label = P->GetDisplayNameText();
		Row.GroupName = Group;
		Row.Type = Type;
		Row.Tooltip = P->GetToolTipText();

		if (Type == EExplosionParamType::Enum && EnumPtr)
		{
			for (int32 i = 0; i < EnumPtr->NumEnums(); ++i)
			{
				// Skip the auto-generated _MAX sentinel that UHT appends to UENUMs.
				if (EnumPtr->GetNameStringByIndex(i).EndsWith(TEXT("_MAX")))
				{
					continue;
				}
				Row.EnumOptions.Add(EnumPtr->GetDisplayNameTextByIndex(i).ToString());
			}
		}

		FExplosionInspectorBinding Bind;
		Bind.Prop = P;
		Bind.ValuePtr = ValuePtr;
		Bind.Type = Type;
		Bind.Enum = EnumPtr;

		Rows.Add(Row);
		Bindings.Add(Bind);
	}
}

void UExplosionProfileInspectorModel::ApplyToEpicenter(AExplosionEpicenter* Target)
{
	if (Target && EditedProfile)
	{
		Target->Profile = EditedProfile;
	}
}

UExplosionProfileInspectorModel* UExplosionProfileInspectorModel::CreateForEpicenter(AExplosionEpicenter* Target)
{
	if (!Target)
	{
		return nullptr;
	}
	UExplosionProfileInspectorModel* Model = NewObject<UExplosionProfileInspectorModel>(Target);
	Model->BuildFromProfile(Target->Profile);
	Model->ApplyToEpicenter(Target);
	return Model;
}

double UExplosionProfileInspectorModel::GetRowReal(int32 Index) const
{
	if (Bindings.IsValidIndex(Index))
	{
		if (const FNumericProperty* NP = CastField<FNumericProperty>(Bindings[Index].Prop))
		{
			return NP->GetFloatingPointPropertyValue(Bindings[Index].ValuePtr);
		}
	}
	return 0.0;
}

void UExplosionProfileInspectorModel::SetRowReal(int32 Index, double Value)
{
	if (Bindings.IsValidIndex(Index))
	{
		if (const FNumericProperty* NP = CastField<FNumericProperty>(Bindings[Index].Prop))
		{
			NP->SetFloatingPointPropertyValue(Bindings[Index].ValuePtr, Value);
		}
	}
}

int32 UExplosionProfileInspectorModel::GetRowInt(int32 Index) const
{
	if (Bindings.IsValidIndex(Index))
	{
		if (const FNumericProperty* NP = CastField<FNumericProperty>(Bindings[Index].Prop))
		{
			return static_cast<int32>(NP->GetSignedIntPropertyValue(Bindings[Index].ValuePtr));
		}
	}
	return 0;
}

void UExplosionProfileInspectorModel::SetRowInt(int32 Index, int32 Value)
{
	if (Bindings.IsValidIndex(Index))
	{
		if (const FNumericProperty* NP = CastField<FNumericProperty>(Bindings[Index].Prop))
		{
			NP->SetIntPropertyValue(Bindings[Index].ValuePtr, static_cast<int64>(Value));
		}
	}
}

bool UExplosionProfileInspectorModel::GetRowBool(int32 Index) const
{
	if (Bindings.IsValidIndex(Index))
	{
		if (const FBoolProperty* BP = CastField<FBoolProperty>(Bindings[Index].Prop))
		{
			return BP->GetPropertyValue(Bindings[Index].ValuePtr);
		}
	}
	return false;
}

void UExplosionProfileInspectorModel::SetRowBool(int32 Index, bool bValue)
{
	if (Bindings.IsValidIndex(Index))
	{
		if (const FBoolProperty* BP = CastField<FBoolProperty>(Bindings[Index].Prop))
		{
			BP->SetPropertyValue(Bindings[Index].ValuePtr, bValue);
		}
	}
}

int32 UExplosionProfileInspectorModel::GetRowEnumIndex(int32 Index) const
{
	if (Bindings.IsValidIndex(Index))
	{
		const FExplosionInspectorBinding& B = Bindings[Index];
		if (FNumericProperty* NP = EnumUnderlying(B))
		{
			const int64 Value = NP->GetSignedIntPropertyValue(B.ValuePtr);
			return B.Enum ? static_cast<int32>(B.Enum->GetIndexByValue(Value)) : static_cast<int32>(Value);
		}
	}
	return 0;
}

void UExplosionProfileInspectorModel::SetRowEnumIndex(int32 Index, int32 OptionIndex)
{
	if (Bindings.IsValidIndex(Index))
	{
		const FExplosionInspectorBinding& B = Bindings[Index];
		if (FNumericProperty* NP = EnumUnderlying(B))
		{
			const int64 Value = B.Enum ? B.Enum->GetValueByIndex(OptionIndex) : static_cast<int64>(OptionIndex);
			NP->SetIntPropertyValue(B.ValuePtr, Value);
		}
	}
}

FVector UExplosionProfileInspectorModel::GetRowVector(int32 Index) const
{
	if (Bindings.IsValidIndex(Index) && Bindings[Index].Type == EExplosionParamType::Vector)
	{
		return *static_cast<const FVector*>(Bindings[Index].ValuePtr);
	}
	return FVector::ZeroVector;
}

void UExplosionProfileInspectorModel::SetRowVector(int32 Index, FVector Value)
{
	if (Bindings.IsValidIndex(Index) && Bindings[Index].Type == EExplosionParamType::Vector)
	{
		*static_cast<FVector*>(Bindings[Index].ValuePtr) = Value;
	}
}
