#pragma once

#include "CoreMinimal.h"
#include "Field/FieldSystemObjects.h"
#include "ExplosionTypes.h"
#include "BlastFieldNode_Strain.generated.h"

/**
 * Scalar field node dispatched as Field_ExternalClusterStrain. Companion to
 * UBlastFieldNode_Friedlander (vector force field): they fire from the same solver tick.
 *
 * Field_ExternalClusterStrain uses MAX semantics in the solver (see FieldSystemProxyHelper.h):
 *   RigidClustering.SetExternalStrain(particle, FMath::Max(current, incoming));
 * So a per-tick scalar gated by "has the wave arrived (SimTime >= Ta(R))?" gives the
 * "chunks break as the wave passes" behavior automatically:
 *   - Before arrival: dispatched value 0, MAX keeps strain at 0.
 *   - First tick after arrival: strain = Pso(Z) * StrainGain. Chunk's accumulated strain
 *     exceeds its DamageThreshold and Chaos breaks it.
 *   - Later ticks: same value re-applied, MAX no-op.
 * No "thin shell" needed -- the time-gated MAX dispatch is the shell, structurally.
 *
 * The solver updates this UObject's UPROPERTYs each tick, then calls NewEvaluationGraph() to
 * produce a fresh native FFieldNode<float> the FFieldSystemCommand takes ownership of. Same
 * lifetime pattern as the Friedlander vector node from Step 6.
 */
UCLASS(ClassGroup = (RealisticExplosions), meta = (BlueprintSpawnableComponent), MinimalAPI)
class UBlastFieldNode_Strain : public UFieldNodeFloat
{
	GENERATED_BODY()

public:
	/** Detonation point in world space (UE cm). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Strain")
	FVector DetonationLocation = FVector::ZeroVector;

	/** Seconds since this blast began. Updated each tick by the solver. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Strain", meta = (Units = "s", ClampMin = "0.0"))
	double SimTime_s = 0.0;

	/** TNT-equivalent charge mass post ground-reflection (kg). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Strain", meta = (Units = "kg", ClampMin = "0.0"))
	double EffectiveCharge_kgTNT = 1.0;

	/**
	 * Pressure (Pa) -> strain magnitude scalar. Default 1.0e-2 makes Pso(Z~1) ~= 1 MPa produce
	 * a strain of ~10,000 -- comfortably above typical GC damage thresholds (1000-10000) for
	 * close-in chunks, and decaying with R so far chunks fall below threshold and stay intact.
	 * Will be calibrated in Step 8 against actual pillar fracture behavior.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Strain", meta = (ClampMin = "0.0"))
	double StrainGain = 1.0e-2;

	/** Heap-allocates a fresh FBlastFieldGraph_Strain native node populated from current UPROPERTYs. */
	FIELDSYSTEMENGINE_API virtual FFieldNodeBase* NewEvaluationGraph(TArray<const UFieldNodeBase*>& Nodes) const override;
};
