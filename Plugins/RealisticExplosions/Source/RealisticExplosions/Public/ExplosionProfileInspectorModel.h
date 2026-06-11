#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "ExplosionProfileInspectorModel.generated.h"

class UExplosionProfile;
class AExplosionEpicenter;

/** Editable scalar kinds the runtime inspector understands (the BP widget switches on this per row). */
UENUM(BlueprintType)
enum class EExplosionParamType : uint8
{
	Real,    // double / float
	Int,     // int32 / plain byte
	Bool,
	Enum,    // enum class / byte-with-enum (see EnumOptions)
	Vector   // FVector
};

/** One editable property, described for a Blueprint widget to render (a row in the inspector). */
USTRUCT(BlueprintType)
struct FExplosionParamRow
{
	GENERATED_BODY()

	/** Position in the model's Rows array; pass this back to the GetRow / SetRow accessors. */
	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Inspector")
	int32 Index = 0;

	/** Property name (leaf), e.g. "ChargeMass_kg" or "Shape". */
	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Inspector")
	FName Name;

	/** Human-readable label (the property's display name). */
	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Inspector")
	FText Label;

	/** Group this row belongs to: NAME_None for top-level, else the owning struct (e.g. "Geometry"). */
	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Inspector")
	FName GroupName;

	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Inspector")
	EExplosionParamType Type = EExplosionParamType::Real;

	/** For Enum rows: the selectable option display names (combo-box order; matches Get/SetRowEnumIndex). */
	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Inspector")
	TArray<FString> EnumOptions;

	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Inspector")
	FText Tooltip;
};

/** Internal binding for one row: how to read/write the live value on the duplicated profile. */
struct FExplosionInspectorBinding
{
	FProperty* Prop = nullptr;
	void* ValuePtr = nullptr;                          // into EditedProfile's memory (stable for our lifetime)
	EExplosionParamType Type = EExplosionParamType::Real;
	UEnum* Enum = nullptr;                             // for Enum rows
};

/**
 * Phase 4 Step 5 -- reflection-driven model behind the runtime parameter inspector. Duplicates a
 * UExplosionProfile (so the on-disk asset is NEVER mutated), enumerates its editable scalar properties
 * via TFieldIterator<FProperty> into Rows the Blueprint widget renders, and exposes typed get/set by
 * row index. Applying points an epicenter's Profile at the edited duplicate so the next detonation
 * reflects the edits. A plain UObject (no world) -> unit-testable headlessly.
 */
UCLASS(BlueprintType)
class REALISTICEXPLOSIONS_API UExplosionProfileInspectorModel : public UObject
{
	GENERATED_BODY()

public:
	/** Duplicate Source into EditedProfile and (re)build Rows from its editable properties. */
	void BuildFromProfile(UExplosionProfile* Source);

	/** Point the epicenter's Profile at the edited duplicate (so the next Detonate uses these edits). */
	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Inspector")
	void ApplyToEpicenter(AExplosionEpicenter* Target);

	/** Convenience: make a model for an epicenter's profile, build it, and apply it. */
	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Inspector")
	static UExplosionProfileInspectorModel* CreateForEpicenter(AExplosionEpicenter* Target);

	UFUNCTION(BlueprintPure, Category = "Real Explosion|Inspector")
	UExplosionProfile* GetEditedProfile() const { return EditedProfile; }

	// ----- Typed get/set by row index (no-ops / zero on a type or index mismatch) -----

	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Inspector")
	double GetRowReal(int32 Index) const;
	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Inspector")
	void SetRowReal(int32 Index, double Value);

	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Inspector")
	int32 GetRowInt(int32 Index) const;
	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Inspector")
	void SetRowInt(int32 Index, int32 Value);

	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Inspector")
	bool GetRowBool(int32 Index) const;
	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Inspector")
	void SetRowBool(int32 Index, bool bValue);

	/** Enum value as its COMBO-OPTION index (matches FExplosionParamRow::EnumOptions order). */
	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Inspector")
	int32 GetRowEnumIndex(int32 Index) const;
	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Inspector")
	void SetRowEnumIndex(int32 Index, int32 OptionIndex);

	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Inspector")
	FVector GetRowVector(int32 Index) const;
	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Inspector")
	void SetRowVector(int32 Index, FVector Value);

	/** The editable rows (built by BuildFromProfile); iterated by the Blueprint widget. */
	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Inspector")
	TArray<FExplosionParamRow> Rows;

private:
	void Walk(UStruct* Struct, void* Container, FName Group);

	UPROPERTY()
	TObjectPtr<UExplosionProfile> EditedProfile;

	/** Parallel to Rows by index; not reflected (raw metadata/value pointers, valid for our lifetime). */
	TArray<FExplosionInspectorBinding> Bindings;
};
