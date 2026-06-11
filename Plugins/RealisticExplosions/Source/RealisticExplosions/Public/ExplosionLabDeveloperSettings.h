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
