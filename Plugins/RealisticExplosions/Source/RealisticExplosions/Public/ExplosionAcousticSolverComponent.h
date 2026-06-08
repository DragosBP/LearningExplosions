#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Voxel/AcousticFDTDSolver.h"
#include "ExplosionAcousticSolverComponent.generated.h"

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
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver", meta = (ClampMin = "0.5"))
	double GridExtent_m = 5.0;

	/** Voxel cell size in cm (resolution). Smaller = finer + slower (cells grow as 1/dx^3). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver", meta = (ClampMin = "1.0"))
	double CellSize_cm = 25.0;

	/** Draw the voxelized solid wall surface (debug preview). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Acoustic Solver")
	bool bDrawVoxelization = false;

	/** Build the grid centred at Center and voxelize the scene collision into the solid mask. */
	UFUNCTION(BlueprintCallable, Category = "Acoustic Solver")
	void BuildAndVoxelize(const FVector& Center);

	/** Number of solid cells from the last voxelization (diagnostics). */
	UFUNCTION(BlueprintPure, Category = "Acoustic Solver")
	int32 GetSolidCellCount() const;

protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType,
		FActorComponentTickFunction* ThisTickFunction) override;

private:
	FAcousticFDTDSolver Solver;
	bool bVoxelized = false;

	void DrawVoxelizationDebug() const;
};
