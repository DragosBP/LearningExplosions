#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"          // Phase 5 Step 5b -- ComputeSharedGridBounds(TArrayView)
#include "Components/ActorComponent.h"
#include "Templates/SubclassOf.h"
#include "Voxel/AcousticFDTDSolver.h"
#include "ExplosionAcousticSolverComponent.generated.h"

class UDamageType;
class AActor;

/**
 * Phase 3 -- the integration layer for the voxel acoustic hybrid solver. Owns the voxel grid + the
 * FDTD solver, voxelizes the scene around the owner, and (Step 6) will run the solver on a worker
 * thread to drive geometry-aware forces/damage. Step 5 establishes the grid + scene voxelization +
 * a debug preview of the solid mask; no FDTD stepping yet.
 */
UCLASS(ClassGroup = (RealisticExplosions), meta = (BlueprintSpawnableComponent))
class REALISTICEXPLOSIONS_API UExplosionAcousticSolverComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UExplosionAcousticSolverComponent();

	/** Half-size of the cubic voxel domain in metres (centred on the owner). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Grid", meta = (ClampMin = "0.5"))
	double GridExtent_m = 5.0;

	/** Voxel cell size in cm (resolution). Smaller = finer + slower (cells grow as 1/dx^3). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Grid", meta = (ClampMin = "1.0"))
	double CellSize_cm = 25.0;

	/** Step 9 -- real-time budget: max total voxel cells (Nx*Ny*Nz). If the authored extent/cell-size
	 *  exceeds this, the cell size is coarsened (extent preserved) and a warning is logged. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Grid", meta = (ClampMin = "1000"))
	int32 MaxVoxelCells = 250000;

	/** Step 9 -- add a rigid ground plane to the voxel field at the ground below the epicenter (downward
	 *  WorldStatic trace), so surface bursts reflect off the ground. No-op if the ground is below the
	 *  grid (high air burst). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Field")
	bool bReflectGround = true;

	/** Step 9b -- outer grid box absorbs outgoing waves (open-domain truncation, Mur ABC) so the blast
	 *  does not echo off the invisible grid edge. Internal walls / the ground plane still reflect (Solid
	 *  mask). Turn OFF only for a deliberately sealed box (waves ring off the grid edge). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Field")
	bool bOpenBoundaries = true;

	/** Draw the voxelized solid wall surface (debug preview). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Debug")
	bool bDrawVoxelization = false;

	/** Master switch for the whole Phase-3 acoustic system on this epicenter. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Run")
	bool bEnableAcousticSolver = true;

	/** Step 6 -- voxelize + start the FDTD worker automatically on BeginPlay (standalone preview). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Run")
	bool bRunOnBeginPlay = true;

	/** Draw a horizontal slice of the live pressure field (debug), coloured by SIGNED pressure
	 *  (red = compression, blue = suction, dim = undisturbed). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Debug")
	bool bDrawPressureField = false;

	/** Draw the per-cell PEAK |p| (max ever seen this run) instead of the instantaneous slice -- a
	 *  persistent "reach map" showing how far the wave got, bounded by the walls. Needs Draw
	 *  Pressure Field on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Debug")
	bool bDrawPressurePeakHold = false;

	/** How long (s) the FDTD worker evolves the field. Set by the owning ExplosionEpicenter's Blast
	 *  Duration at detonation; this per-component value is the standalone (bRunOnBeginPlay) fallback. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Advanced", meta = (ClampMin = "0.0"))
	double BlastDuration_s = 0.5;

	/** Step 7 -- apply geometry-aware forces (F = -grad p * gain) to rigid bodies inside the grid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Field")
	bool bDriveForces = true;

	/** Phase 2D -- gain scaling the integrated momentum-flux impulse (p*v/c, Pa.s) into a body impulse
	 *  (lumped effective area; tune in PIE). Larger = stronger geometry-aware throw. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Field", meta = (ClampMin = "0.0"))
	double AcousticForceGain = 0.01;

	/** Step 7b -- apply geometry-aware overpressure damage (per-actor peak |p|) at blast end. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Field")
	bool bApplyFieldDamage = true;

	/** Step 8 -- record the pressure time-history at a probe and log the direct + secondary peak. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Debug")
	bool bRecordProbe = false;

	/**
	 * Probe marker: drag any Actor into the level where you want to measure, then assign it here. The
	 * probe samples the pressure field at THIS actor's world location (must lie inside the voxel grid).
	 * Used only when Record Probe is on; if unset, nothing is recorded.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver|Debug")
	TObjectPtr<AActor> ProbeActor = nullptr;

	/** Build the grid centred at Center (half-size HalfExtent_cm; <=0 -> GridExtent_m) and voxelize the
	 *  scene collision into the solid mask. Phase 5 Step 5b passes a larger extent to span a blast cluster. */
	UFUNCTION(BlueprintCallable, Category = "Acoustic Solver")
	void BuildAndVoxelize(const FVector& Center, double HalfExtent_cm = -1.0);

	/** Voxelize around Center (if not already) and launch the async FDTD worker. */
	UFUNCTION(BlueprintCallable, Category = "Acoustic Solver")
	void StartSolverWorker(const FVector& Center);

	/** Phase 5 -- the owning epicenter sets the detected burst geometry (free-air vs surface) BEFORE
	 *  StartSolverWorker so the in-grid analytical throw magnitude matches Path B. Defaults to FreeAir. */
	void SetBurstGeometry(EBlastGeometry InGeometry) { CachedBurstGeometry = InGeometry; }

	/** Number of solid cells from the last voxelization (diagnostics). */
	UFUNCTION(BlueprintPure, Category = "Acoustic Solver")
	int32 GetSolidCellCount() const;

	/** True if the worker is running AND WorldPos is inside the voxel grid (Path B defers to us). */
	UFUNCTION(BlueprintPure, Category = "Acoustic Solver")
	bool IsActiveAndContains(const FVector& WorldPos) const;

	/** Phase 5 Step 5b -- add a source to THIS lead's shared grid and rebuild it to span the enlarged
	 *  cluster (re-runs the FDTD from t=0 with all sources). Called on the lead by a joining detonation. */
	void JoinCluster(const FVector& Pos, double Charge_kgTNT, const FChargeGeometry& Shape);

	/** Phase 5 Step 5b (headless-testable) -- center + half-extent (cm) of the axis-aligned box covering all
	 *  SourcePositions, padded by Margin_cm. Empty -> {0, Margin}. */
	static void ComputeSharedGridBounds(TArrayView<const FVector> SourcePositions, double Margin_cm,
		FVector& OutCenter, double& OutHalfExtent_cm);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType,
		FActorComponentTickFunction* ThisTickFunction) override;

private:
	FAcousticFDTDSolver Solver;
	bool bVoxelized = false;

	// Step 6 / Phase 5 Step 7d-3 -- the field RUNNER behind a small interface (defined in the .cpp): the CPU
	// FDTD worker thread, OR the GPU compute job, chosen by bUseGPUAcousticSolver. The component drives
	// either through the same calls. Raw pointer, deleted in StopSolverWorker; WorkerThread is set for the
	// CPU worker only (the GPU runner has no thread). A game-thread copy of the latest field is below.
	class IAcousticFieldRunner* Runner = nullptr;
	FRunnableThread* WorkerThread = nullptr;
	double BlastElapsed_s = 0.0;
	double EffectiveCharge_kgTNT = 1.0;   // Step 7 -- read from the epicenter Profile at StartSolverWorker
	FIntVector SourceCell = FIntVector::ZeroValue;
	TArray<float> FieldSnapshot;

	// Step 7b -- geometry-aware damage: per-actor peak local overpressure, applied once at blast end.
	// Damage params cached from the epicenter Profile at StartSolverWorker.
	TMap<TWeakObjectPtr<AActor>, float> PeakOverpressure_Pa;
	bool bBlastEndHandled = false;          // applies field damage + reports the probe once at blast end
	bool bProfileWantsDamage = true;
	double CachedBaseBlastDamage = 100.0;
	TSubclassOf<UDamageType> CachedBlastDamageType;
	FChargeGeometry CachedChargeShape;   // Phase 5 Step 2 -- charge shape cached from Profile (directional source)
	double CachedVelocityGain = 1.0e-4;  // Phase 5 -- Profile VelocityGain: the analytical throw coupling, now
		// the in-grid throw MAGNITUDE gain too (the voxel field only modulates direction + shielding).
	EBlastGeometry CachedBurstGeometry = EBlastGeometry::FreeAir;  // Phase 5 -- set by the owning epicenter so
		// the in-grid analytical magnitude matches Path B for surface bursts; FreeAir for standalone use.

	// Phase 5 Step 5b -- the sources sharing THIS lead's grid: 1 for a single blast, >1 once neighbours
	// join. RebuildSharedGrid spans them all + (re)starts the worker with the 5a multi-source list.
	struct FAcousticSourceSpec { FVector Pos; double Charge_kgTNT; FChargeGeometry Shape; };
	TArray<FAcousticSourceSpec> ClusterSources;
	void RebuildSharedGrid();

	// Phase 5 Step 8 -- LOD cell budget resolved when this comp becomes a lead (0 -> use MaxVoxelCells).
	// Distance LOD shrinks it for far blasts; BuildAndVoxelize coarsens dx to fit.
	int32 LODCellBudget = 0;

	// Step 8b -- probe reverberation readout. The fine (per-solver-step) history lives on the worker;
	// ReportProbe fetches it. ProbeHistory is kept only as a reset-tracked scratch buffer.
	TArray<float> ProbeHistory;

	// Debug -- per-cell max |p| this run, for the peak-hold reach map (bDrawPressurePeakHold).
	TArray<float> PeakField;

	void StopSolverWorker();
	void StampGroundPlane(const FVector& Center, double Extent_cm);   // Step 9 -- rigid ground reflector
	void ApplyFieldImpulses();   // Phase 2D -- one-shot integrated field impulse at blast end
	void AccumulatePeakOverpressure();
	void ApplyFieldDamage();
	void RecordProbeSample();
	void ReportProbe();
	void DrawVoxelizationDebug() const;
	void DrawPressureSliceDebug();
};
