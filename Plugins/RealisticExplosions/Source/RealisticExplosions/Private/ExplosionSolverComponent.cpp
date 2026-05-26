// Fill out your copyright notice in the Description page of Project Settings.


#include "ExplosionSolverComponent.h"

#include "ExplosionMathLibrary.h"
#include "ExplosionProfile.h"
#include "DrawDebugHelpers.h"
#include "Field/FieldSystem.h"        // FFieldSystemCommand, EFieldPhysicsType
#include "Field/FieldSystemNodes.h"   // FRadialVector (native, non-UObject field node)

UExplosionSolverComponent::UExplosionSolverComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;  // enable when Detonate is called
}

void UExplosionSolverComponent::Detonate(UExplosionProfile* InProfile, FVector InWorldLocation, EBlastGeometry InGeometry)
{
	if (!InProfile)
	{
		UE_LOG(LogTemp, Warning, TEXT("UExplosionSolverComponent::Detonate called with null profile -- ignoring."));
		return;
	}

	ActiveProfile          = InProfile;
	DetonationLocation     = InWorldLocation;
	BurstGeometry          = InGeometry;
	SimTime_s              = 0.0;
	EffectiveCharge_kgTNT  = InProfile->GetEffectiveTNTMass_kg();
	if (InGeometry == EBlastGeometry::Surface)
	{
		EffectiveCharge_kgTNT = UExplosionMathLibrary::GroundReflectedMass(EffectiveCharge_kgTNT, true);
	}

	bActive = true;
	SetComponentTickEnabled(true);
}

void UExplosionSolverComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!bActive)
	{
		return;
	}

	SimTime_s += DeltaTime;

	DispatchPlaceholderField();

	if (bDrawDebugBlastRadius)
	{
		if (UWorld* World = GetWorld())
		{
			// UE world units are cm; multiply meters by 100.
			DrawDebugSphere(World, DetonationLocation, GetCurrentShockRadius_m() * 100.0, 24,
			                FColor::Red, /*bPersistentLines=*/ false, /*LifeTime=*/ -1.0f, /*DepthPriority=*/ 0,
			                /*Thickness=*/ 2.0f);
		}
	}

	if (SimTime_s >= MaxBlastDuration_s)
	{
		bActive = false;
		SetComponentTickEnabled(false);
	}
}

double UExplosionSolverComponent::GetCurrentShockRadius_m() const
{
	if (!bActive)
	{
		return 0.0;
	}
	// Crude placeholder: front travels at the shock velocity for a representative Pso of 100 kPa.
	// Step 6 will replace this with the proper Rankine-Hugoniot Us(Pso) integrated over SimTime,
	// because Pso itself decays with R as the wave propagates.
	return UExplosionMathLibrary::ShockVelocity(1.0e5) * SimTime_s;
}

void UExplosionSolverComponent::DispatchPlaceholderField()
{
	if (!ActiveProfile)
	{
		return;
	}

	// Linear decay over the active window. Step 6's field node will compute Pso(R, t) per
	// evaluated sample point, which gives the correct spatial+temporal profile instead of this
	// space-uniform, linearly-decaying placeholder.
	const double Falloff = FMath::Clamp(1.0 - (SimTime_s / MaxBlastDuration_s), 0.0, 1.0);

	// Crude scaling: effective charge mass times a representative pressure scale times VelocityGain.
	// The exact value here is meaningless physically; the goal in Step 5 is just to verify the
	// dispatch chain works end-to-end and chunks visibly react. Step 8 calibrates VelocityGain.
	const double Magnitude = EffectiveCharge_kgTNT * 1.0e5 * ActiveProfile->VelocityGain * Falloff;
	if (Magnitude <= 0.0)
	{
		return;
	}

	// Build the native command directly. FFieldSystemCommand takes ownership of the heap-allocated
	// FRadialVector via a TUniquePtr<FFieldNodeBase>, so we hand off with `new` and never delete.
	// Avoiding the URadialVector (UObject) path means no per-tick NewObject allocation -> no GC churn.
	FFieldSystemCommand Command(
		EFieldPhysicsType::Field_LinearImpulse,
		new FRadialVector(static_cast<float>(Magnitude), DetonationLocation));

	DispatchFieldCommand(Command, /*IsTransient=*/ true);
}

