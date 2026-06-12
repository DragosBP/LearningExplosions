#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ExplosionLabSubsystem.generated.h"

class AExplosionEpicenter;
class UExplosionAcousticSolverComponent;

/**
 * One frame's worth of solver performance numbers, pushed by the analytical solver while a blast is
 * active. Consumed by the Step-6 performance-monitor widget.
 */
USTRUCT(BlueprintType)
struct FExplosionPerfSample
{
	GENERATED_BODY()

	/** Game-thread time spent in the analytical solver's tick this frame (ms). */
	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Perf")
	float SolverTickMs = 0.0f;

	/** Chaos Geometry-Collection break events handled this frame. */
	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Perf")
	int32 BreakEvents = 0;

	/** Explosions registered as active when this sample was taken. */
	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Perf")
	int32 ActiveExplosions = 0;

	/** Average voxel FDTD step time (ms), reported by the acoustic worker (Step 6). */
	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Perf")
	float VoxelStepMs = 0.0f;
};

/** HUD-ready formatted perf strings (Step 6) -- the Blueprint monitor binds these directly to TextBlocks. */
USTRUCT(BlueprintType)
struct FExplosionPerfReadout
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Perf")
	FString SolverMs;

	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Perf")
	FString VoxelMs;

	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Perf")
	FString Breaks;

	UPROPERTY(BlueprintReadOnly, Category = "Real Explosion|Perf")
	FString Active;
};

/**
 * Fixed-capacity ring of perf samples (newest overwrites oldest). Plain value type (no UObject refs)
 * so it is unit-testable headlessly, independent of the subsystem lifecycle.
 */
struct FExplosionPerfRing
{
	explicit FExplosionPerfRing(int32 InCapacity = 120)
		: Capacity(FMath::Max(1, InCapacity))
	{
	}

	void Push(const FExplosionPerfSample& Sample)
	{
		if (Samples.Num() < Capacity)
		{
			Samples.Add(Sample);
		}
		else
		{
			Samples[Head] = Sample;
		}
		Head = (Head + 1) % Capacity;
	}

	int32 Num() const { return Samples.Num(); }
	int32 GetCapacity() const { return Capacity; }

	/** Most recently pushed sample (default-constructed if empty). */
	FExplosionPerfSample Latest() const
	{
		if (Samples.Num() == 0)
		{
			return FExplosionPerfSample();
		}
		const int32 LastIdx = (Head - 1 + Capacity) % Capacity;
		return Samples[LastIdx];
	}

	/** Field-wise mean over the stored window (default-constructed if empty). */
	FExplosionPerfSample Average() const
	{
		FExplosionPerfSample Avg;
		const int32 N = Samples.Num();
		if (N == 0)
		{
			return Avg;
		}
		double TickSum = 0.0;
		double VoxSum = 0.0;
		int64 BreakSum = 0;
		int64 ActiveSum = 0;
		for (const FExplosionPerfSample& S : Samples)
		{
			TickSum += S.SolverTickMs;
			VoxSum += S.VoxelStepMs;
			BreakSum += S.BreakEvents;
			ActiveSum += S.ActiveExplosions;
		}
		Avg.SolverTickMs = static_cast<float>(TickSum / N);
		Avg.VoxelStepMs = static_cast<float>(VoxSum / N);
		Avg.BreakEvents = static_cast<int32>(FMath::RoundToInt(static_cast<double>(BreakSum) / N));
		Avg.ActiveExplosions = static_cast<int32>(FMath::RoundToInt(static_cast<double>(ActiveSum) / N));
		return Avg;
	}

	void Reset()
	{
		Samples.Reset();
		Head = 0;
	}

private:
	TArray<FExplosionPerfSample> Samples;
	int32 Capacity = 120;
	int32 Head = 0;
};

/**
 * Phase 4 Step 4 -- runtime hub for the RealisticExplosions plugin. Owns the registry of active
 * explosions, a rolling performance buffer (read by the perf-monitor widget), and a slow-motion
 * debug helper. One per UGameInstance; created automatically by the engine.
 */
UCLASS()
class REALISTICEXPLOSIONS_API UExplosionLabSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	// ----- Registry of active explosions -----

	/** Register an epicenter as active (idempotent). Called at detonation. */
	void RegisterExplosion(AExplosionEpicenter* Epicenter);

	/** Remove an epicenter from the active set (also prunes any stale entries). */
	void UnregisterExplosion(AExplosionEpicenter* Epicenter);

	/** Live (non-stale) active explosions. */
	TArray<AExplosionEpicenter*> GetActiveExplosions() const;

	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Lab")
	int32 GetActiveExplosionCount() const;

	// ----- Phase 5 Step 5b: multi-blast acoustic clustering -----

	/** Register a component as an active acoustic-grid LEAD at Pos (stamped with the current world time). */
	void RegisterAcousticLead(UExplosionAcousticSolverComponent* Comp, const FVector& Pos);

	/** Remove an acoustic lead (also prunes any stale entries). */
	void UnregisterAcousticLead(UExplosionAcousticSolverComponent* Comp);

	/** The most-recent active lead within the cluster radius + time window of Pos (null if none) -- a new
	 *  detonation JOINS it (shares its grid) instead of building its own. Radius/window from dev settings. */
	UExplosionAcousticSolverComponent* FindJoinableLead(const FVector& Pos) const;

	/** True if WorldPos is inside ANY active acoustic grid (the analytical Path B defers in-grid bodies). */
	bool IsPointInActiveAcousticGrid(const FVector& WorldPos) const;

	// ----- Phase 5 Step 8: acoustic LOD / concurrent-grid budget -----

	/** Outcome of the LOD decision for a would-be new acoustic lead. */
	struct FAcousticLODDecision
	{
		bool  bAllowGrid = true;   // false -> analytical-only fallback (no voxel grid for this blast)
		int32 CellBudget = 0;      // voxel-cell budget to use if allowed (>0)
	};

	/** PURE LOD policy (headless-testable; no world): deny a new grid once ActiveGridCount has reached
	 *  MaxGrids (MaxGrids<=0 disables the cap), else scale the cell budget from BaseCellBudget (near) down
	 *  to BaseCellBudget*MinFraction (far) by the view distance, floored at 1. */
	static FAcousticLODDecision ResolveAcousticLOD(int32 ActiveGridCount, int32 MaxGrids, double DistToView_m,
		double Near_m, double Far_m, double MinFraction, int32 BaseCellBudget);

	/** Count of currently valid acoustic-grid leads (one per shared cluster). */
	int32 GetActiveAcousticGridCount() const;

	/** Resolve the LOD decision for a blast about to become a NEW lead at Pos: counts active grids, measures
	 *  the player-camera distance (no view -> 0 = near/full), reads the dev settings, calls ResolveAcousticLOD. */
	FAcousticLODDecision ResolveAcousticLODForBlast(const FVector& Pos, int32 BaseCellBudget) const;

	// ----- Rolling performance buffer -----

	/** Append a perf sample (called once per active solver tick). */
	void PushPerfSample(const FExplosionPerfSample& Sample);

	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Lab")
	FExplosionPerfSample GetLatestPerfSample() const;

	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Lab")
	FExplosionPerfSample GetAveragePerfSample() const;

	/** Reported by the acoustic component each tick; injected into the next pushed sample's VoxelStepMs. */
	void SetLatestVoxelStepMs(float Ms);

	/** Pure formatter (headless-testable): build HUD strings from a latest + averaged sample. */
	static FExplosionPerfReadout FormatReadout(const FExplosionPerfSample& Latest, const FExplosionPerfSample& Average);

	/** Convenience for the HUD: FormatReadout(GetLatestPerfSample(), GetAveragePerfSample()). */
	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Lab")
	FExplosionPerfReadout GetPerfReadout() const;

	// ----- Slow-motion debug helper -----

	/** Set the global time dilation (convenience for inspecting blasts; 1.0 = normal speed). */
	UFUNCTION(BlueprintCallable, Category = "Real Explosion|Lab")
	void SetBlastTimeDilation(float Dilation);

	/** Resolve the subsystem from any world-context object (null if unavailable). */
	static UExplosionLabSubsystem* Get(const UObject* WorldContext);

private:
	UPROPERTY()
	TArray<TWeakObjectPtr<AExplosionEpicenter>> ActiveExplosions;

	// Phase 5 Step 5b -- active acoustic-grid leads (one per shared grid). A new nearby detonation within
	// the cluster window joins the most-recent of these instead of building its own grid.
	struct FAcousticLead
	{
		TWeakObjectPtr<UExplosionAcousticSolverComponent> Comp;
		FVector Pos    = FVector::ZeroVector;
		double  Time_s = 0.0;
	};
	TArray<FAcousticLead> AcousticLeads;

	FExplosionPerfRing PerfRing;

	/** Latest voxel-FDTD step time reported by the acoustic component; folded into pushed samples. */
	float LatestVoxelStepMs = 0.0f;
};
