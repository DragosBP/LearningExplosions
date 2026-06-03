#include "Field/BlastFieldNode_Friedlander.h"

#include "ExplosionMathLibrary.h"
#include "Field/FieldSystem.h"        // FFieldNode<T>, FFieldContext, FFieldContextIndex, EFieldType
#include "Math/UnrealMathUtility.h"

// ============================================================================
// FBlastFieldGraph_Friedlander -- native (non-UObject) physics-thread field node.
// File-private; not exposed in any header. Constructed by NewEvaluationGraph below
// and owned by the FFieldSystemCommand's TUniquePtr<FFieldNodeBase>.
// ============================================================================
namespace
{
	class FBlastFieldGraph_Friedlander : public FFieldNode<FVector>
	{
	public:
		FBlastFieldGraph_Friedlander(
			FVector InDetonationLocation,
			double  InSimTime_s,
			double  InEffectiveCharge_kgTNT,
			EBlastGeometry InGeometry,
			double  InVelocityGain)
			: DetonationLocation(InDetonationLocation)
			, SimTime_s(InSimTime_s)
			, EffectiveCharge_kgTNT(InEffectiveCharge_kgTNT)
			, Geometry(InGeometry)
			, VelocityGain(InVelocityGain)
			, CachedW13(FMath::Pow(FMath::Max(InEffectiveCharge_kgTNT, 1.0e-9), 1.0 / 3.0))
		{
		}

		// Runs on the physics thread. Must NOT touch UObject state -- all parameters were
		// captured at construction time.
		virtual void Evaluate(FFieldContext& Context, TFieldArrayView<FVector>& Results) const override
		{
			const int32 NumSamples = Context.SampleIndices.Num();
			for (int32 i = 0; i < NumSamples; ++i)
			{
				const FFieldContextIndex& Idx = Context.SampleIndices[i];
				const FVector  SamplePos = Context.SamplePositions[Idx.Sample];
				const FVector  Delta_cm  = SamplePos - DetonationLocation;
				const double   DistCm    = Delta_cm.Size();
				const double   R_m       = DistCm * 0.01;  // UE world units (cm) -> SI (m)

				if (R_m < 1.0e-3)
				{
					Results[Idx.Result] = FVector::ZeroVector;
					continue;
				}

				// Spatial profile: scaled distance, peak overpressure, positive-phase duration.
				const double Z     = R_m / CachedW13;
				const double Pso   = UExplosionMathLibrary::PeakOverpressure(Z);
				const double Tplus = UExplosionMathLibrary::PositiveDuration(Z, EffectiveCharge_kgTNT);
				const double Ta    = UExplosionMathLibrary::ArrivalTime(R_m, Pso);

				// Temporal profile: only apply between arrival and end of positive phase.
				const double tLocal = SimTime_s - Ta;
				if (tLocal < 0.0 || tLocal > Tplus)
				{
					Results[Idx.Result] = FVector::ZeroVector;
					continue;
				}

				// Karlos b(Z) (incident wave, since the field force is on free-flying chunks,
				// not yet reflected off a surface).
				const double b    = UExplosionMathLibrary::DecayCoefficient(Z, Geometry, EWaveTarget::Incident);
				const double P_Pa = UExplosionMathLibrary::FriedlanderPressure(tLocal, Pso, Tplus, b);

				// Output vector: radial direction (outward from epicenter), scaled to physics
				// units via VelocityGain. With Field_LinearForce, the dispatched units are N;
				// VelocityGain absorbs the "exposed area / coupling" scalar that calibration
				// (Step 8 vs Rigby 2014) will pin down empirically.
				const FVector Dir = Delta_cm / DistCm;  // unit vector
				Results[Idx.Result] = Dir * static_cast<float>(P_Pa * VelocityGain);
			}
		}

		// Pure-virtual in FFieldNodeBase. Used by some engine paths to duplicate command trees.
		virtual FFieldNodeBase* NewCopy() const override
		{
			return new FBlastFieldGraph_Friedlander(*this);
		}

		// We dispatch transient commands -- no serialization is invoked in practice. Returning
		// FieldNode_FRadialVector (the closest engine analogue) avoids the check(false) in
		// FFieldNodeBase's default impl if anything in the engine ever calls it.
		virtual ESerializationType SerializationType() const override
		{
			return ESerializationType::FieldNode_FRadialVector;
		}

	private:
		FVector        DetonationLocation;
		double         SimTime_s;
		double         EffectiveCharge_kgTNT;
		EBlastGeometry Geometry;
		double         VelocityGain;
		double         CachedW13;  // precomputed W^(1/3) so we don't pow() per sample
	};
}

// ============================================================================
// UObject side -- just constructs the native graph above using the current UPROPERTYs.
// ============================================================================
FFieldNodeBase* UBlastFieldNode_Friedlander::NewEvaluationGraph(TArray<const UFieldNodeBase*>& Nodes) const
{
	// Cycle-dependency check mirrors what the engine's own field nodes do (see URadialVector::
	// NewEvaluationGraph in FieldSystemObjects.cpp). For our single-node field this is trivially
	// safe, but keeping the pattern is harmless and matches engine conventions.
	if (Nodes.Contains(this))
	{
		ensureMsgf(false, TEXT("Cycle Dependency Error: BlastFieldNode_Friedlander graph node reused."));
		return nullptr;
	}
	Nodes.Add(this);

	return new FBlastFieldGraph_Friedlander(
		DetonationLocation,
		SimTime_s,
		EffectiveCharge_kgTNT,
		BurstGeometry,
		VelocityGain);
}
