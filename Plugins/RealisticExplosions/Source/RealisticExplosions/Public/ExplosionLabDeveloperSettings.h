#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "ExplosionLabDeveloperSettings.generated.h"

class UExplosionProfile;

/**
 * Project-wide defaults + global controls for the RealisticExplosions plugin.
 * Appears under Project Settings -> Plugins -> "Real Explosion" and persists to DefaultGame.ini.
 * Per-instance tuning still lives on the components/Profile; this is only the project-level layer.
 */
UCLASS(config = Game, defaultconfig, meta = (DisplayName = "Real Explosion"))
class REALISTICEXPLOSIONS_API UExplosionLabDeveloperSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** Fallback profile used by an ExplosionEpicenter that has no Profile assigned. */
	UPROPERTY(EditAnywhere, config, Category = "Defaults")
	TSoftObjectPtr<UExplosionProfile> DefaultProfile;

	/** Hard ceiling on a single acoustic grid's voxel count (Nx*Ny*Nz). Clamps every component's
	 *  MaxVoxelCells so no detonation can blow the CPU budget; the component coarsens dx to fit. */
	UPROPERTY(EditAnywhere, config, Category = "Performance", meta = (ClampMin = "1000"))
	int32 MaxVoxelCellsCeiling = 8000000;

	/** Phase 5 Step 8 -- LOD: max number of CONCURRENT acoustic grids (one per shared cluster). A new lead
	 *  over this cap falls back to ANALYTICAL-ONLY (Path B + GC throw still run; no voxel field). 0 = no cap. */
	UPROPERTY(EditAnywhere, config, Category = "Performance", meta = (ClampMin = "0"))
	int32 MaxConcurrentAcousticGrids = 3;

	/** Phase 5 Step 8 -- LOD: blasts within this distance of the view camera get the FULL cell budget. */
	UPROPERTY(EditAnywhere, config, Category = "Performance", meta = (ClampMin = "0.0", Units = "m"))
	double AcousticLODNearDistance_m = 20.0;

	/** Phase 5 Step 8 -- LOD: blasts at/beyond this distance get the smallest budget (AcousticLODMinFraction
	 *  of MaxVoxelCells); between near and far the budget interpolates. Must be > AcousticLODNearDistance_m. */
	UPROPERTY(EditAnywhere, config, Category = "Performance", meta = (ClampMin = "0.0", Units = "m"))
	double AcousticLODFarDistance_m = 80.0;

	/** Phase 5 Step 8 -- LOD: smallest fraction of the cell budget used for far blasts (coarser = cheaper). */
	UPROPERTY(EditAnywhere, config, Category = "Performance", meta = (ClampMin = "0.01", ClampMax = "1.0"))
	double AcousticLODMinFraction = 0.25;

	/** Phase 5 Step 5b -- multi-blast clustering: two detonations within this RADIUS of each other AND the
	 *  WINDOW below share ONE acoustic grid, so their pressure fields combine (instead of separate grids). */
	UPROPERTY(EditAnywhere, config, Category = "Multi-blast", meta = (ClampMin = "0.0", Units = "m"))
	double AcousticClusterRadius_m = 10.0;

	/** Phase 5 Step 5b -- max time between detonations for them to cluster into one shared acoustic grid. */
	UPROPERTY(EditAnywhere, config, Category = "Multi-blast", meta = (ClampMin = "0.0", Units = "s"))
	double AcousticClusterWindow_s = 0.1;

	/** Phase 5 Step 6 -- weakly-nonlinear shock-on-shock: overlapping blast fields AMPLIFY (Mach stem)
	 *  instead of just summing. Opt-in -- default off keeps the linear solver as the reference oracle. */
	UPROPERTY(EditAnywhere, config, Category = "Multi-blast")
	bool bNonlinearShockOnShock = false;

	/** Phase 5 Step 6 -- strength of the nonlinear stiffness bump (0 = linear; ~0.5 weak). Kept small +
	 *  internally clamped so the local sound speed stays CFL-stable. */
	UPROPERTY(EditAnywhere, config, Category = "Multi-blast", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	double NonlinearStrength = 0.5;

	/** Master gate for ALL plugin debug draws. When false, every component's debug visualization is
	 *  suppressed regardless of its per-instance debug flags (one switch to silence the screen). */
	UPROPERTY(EditAnywhere, config, Category = "Debug")
	bool bMasterDebugEnable = true;

	/** Project Settings placement: Settings -> Plugins -> "Real Explosion". */
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	/** Convenience accessor for the immutable CDO (the live config values). */
	static const UExplosionLabDeveloperSettings* Get()
	{
		return GetDefault<UExplosionLabDeveloperSettings>();
	}
};
