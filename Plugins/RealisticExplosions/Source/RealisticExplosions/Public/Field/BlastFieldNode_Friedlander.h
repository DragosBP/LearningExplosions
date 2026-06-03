#pragma once

#include "CoreMinimal.h"
#include "Field/FieldSystemObjects.h"
#include "ExplosionTypes.h"
#include "BlastFieldNode_Friedlander.generated.h"

/**
 * UObject parameter carrier for the Friedlander blast field. The solver component holds one
 * persistent instance, updates its UPROPERTYs each tick, and calls NewEvaluationGraph() to
 * heap-allocate a fresh native FBlastFieldGraph_Friedlander (file-private in the .cpp) that the
 * FFieldSystemCommand takes ownership of. This is the same pattern URadialVector uses
 * (FieldSystemObjects.h:672), and avoids per-tick UObject allocation -> no GC churn.
 *
 * The native node evaluates Pso(R, t) at each Chaos sample point using:
 *   - Kinney-Graham peak overpressure (Karlos 2016 / Kavicky 2020)
 *   - Zhou-Wang-Li positive-phase duration
 *   - Karlos 2016 Table 1/2 decay coefficient b(Z, Geometry, Incident)
 *   - Rankine-Hugoniot weak-shock arrival time (Anderson 2003)
 *   - Modified Friedlander  P(tau) = Pso * (1 - tau) * exp(-b * tau)
 * Source citations are in ExplosionMathLibrary.h and the function bodies the native node calls.
 */
UCLASS(ClassGroup = (RealisticExplosions), meta = (BlueprintSpawnableComponent), MinimalAPI)
class UBlastFieldNode_Friedlander : public UFieldNodeVector
{
	GENERATED_BODY()

public:
	/** Detonation point in world space (UE cm). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Friedlander")
	FVector DetonationLocation = FVector::ZeroVector;

	/** Seconds since this blast began. Updated each tick by the solver. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Friedlander", meta = (Units = "s", ClampMin = "0.0"))
	double SimTime_s = 0.0;

	/** TNT-equivalent charge mass post ground-reflection (kg). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Friedlander", meta = (Units = "kg", ClampMin = "0.0"))
	double EffectiveCharge_kgTNT = 1.0;

	/** Which Karlos polynomial set is used for b(Z): Free-Air (Table 1) or Surface (Table 2). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Friedlander")
	EBlastGeometry BurstGeometry = EBlastGeometry::FreeAir;

	/** Pressure (Pa) -> field output magnitude scale. Same calibration constant as UExplosionProfile::VelocityGain. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Friedlander", meta = (ClampMin = "0.0"))
	double VelocityGain = 1.0e-4;

	/**
	 * Constructs a fresh native FBlastFieldGraph_Friedlander instance using the current UPROPERTYs.
	 * The returned raw pointer is heap-allocated; the FFieldSystemCommand wraps it in a
	 * TUniquePtr<FFieldNodeBase> at dispatch time, so we never delete it manually.
	 */
	FIELDSYSTEMENGINE_API virtual FFieldNodeBase* NewEvaluationGraph(TArray<const UFieldNodeBase*>& Nodes) const override;
};
