#include "Field/BlastFieldNode_Strain.h"

#include "ExplosionMathLibrary.h"
#include "Field/FieldSystem.h"        // FFieldNode<T>, FFieldContext, FFieldContextIndex
#include "Math/UnrealMathUtility.h"

// ============================================================================
// FBlastFieldGraph_Strain -- native (non-UObject) scalar field node.
// File-private; constructed by NewEvaluationGraph below; owned by FFieldSystemCommand.
// Dispatched as Field_ExternalClusterStrain -- the solver applies these values via MAX to each
// clustered particle's external strain (FieldSystemProxyHelper.h:516).
// ============================================================================
namespace
{
	class FBlastFieldGraph_Strain : public FFieldNode<float>
	{
	public:
		FBlastFieldGraph_Strain(
			FVector InDetonationLocation,
			double  InSimTime_s,
			double  InEffectiveCharge_kgTNT,
			double  InStrainGain)
			: DetonationLocation(InDetonationLocation)
			, SimTime_s(InSimTime_s)
			, EffectiveCharge_kgTNT(InEffectiveCharge_kgTNT)
			, StrainGain(InStrainGain)
			, CachedW13(FMath::Pow(FMath::Max(InEffectiveCharge_kgTNT, 1.0e-9), 1.0 / 3.0))
		{
		}

		// DEAD CODE as of Step 8c (2026-06-05). Kept for thesis traceability and in case a future
		// UE patch fixes Field_ExternalClusterStrain dispatch on Linux Chaos. See
		// [[project-field-strain-dispatch-dead-end]] in the project memory for the full finding.
		// The runtime break trigger is now UExplosionSolverComponent::DispatchStrainField's
		// direct CrumbleActiveClusters call, timed by the same Ta(R, Pso) arrival logic.
		virtual void Evaluate(FFieldContext& Context, TFieldArrayView<float>& Results) const override
		{
			const int32 NumSamples = Context.SampleIndices.Num();
			for (int32 i = 0; i < NumSamples; ++i)
			{
				const FFieldContextIndex& Idx = Context.SampleIndices[i];
				const FVector SamplePos = Context.SamplePositions[Idx.Sample];
				const double  R_m = (SamplePos - DetonationLocation).Size() * 0.01;
				if (R_m < 1.0e-3)
				{
					Results[Idx.Result] = 0.f;
					continue;
				}

				const double Z   = R_m / CachedW13;
				const double Pso = UExplosionMathLibrary::PeakOverpressure(Z);
				const double Ta  = UExplosionMathLibrary::ArrivalTime(R_m, Pso);

				if (SimTime_s < Ta)
				{
					Results[Idx.Result] = 0.f;
					continue;
				}

				Results[Idx.Result] = static_cast<float>(Pso * StrainGain);
			}
		}

		virtual FFieldNodeBase* NewCopy() const override
		{
			return new FBlastFieldGraph_Strain(*this);
		}

		// Transient dispatch -- not serialized in practice. Return a recognizable analogue to
		// avoid the check(false) in the default base impl if anything ever queries it.
		virtual ESerializationType SerializationType() const override
		{
			return ESerializationType::FieldNode_FUniformScalar;
		}

	private:
		FVector DetonationLocation;
		double  SimTime_s;
		double  EffectiveCharge_kgTNT;
		double  StrainGain;
		double  CachedW13;
	};
}

// ============================================================================
// UObject side -- constructs the native graph using current UPROPERTYs.
// ============================================================================
FFieldNodeBase* UBlastFieldNode_Strain::NewEvaluationGraph(TArray<const UFieldNodeBase*>& Nodes) const
{
	if (Nodes.Contains(this))
	{
		ensureMsgf(false, TEXT("Cycle Dependency Error: BlastFieldNode_Strain graph node reused."));
		return nullptr;
	}
	Nodes.Add(this);

	return new FBlastFieldGraph_Strain(
		DetonationLocation,
		SimTime_s,
		EffectiveCharge_kgTNT,
		StrainGain);
}
