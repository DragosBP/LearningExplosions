#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"        // ECollisionChannel
#include "Templates/Function.h"        // TFunctionRef
#include "Voxel/ExplosionVoxelGrid.h"

class UWorld;
class AActor;
struct FCollisionQueryParams;

/**
 * Phase 3 (Step 5) -- voxelize scene geometry into an FDTD solid mask.
 *
 * The pure RasterizeSolidMask delegates the inside/outside test to a predicate, so the core is
 * headless-testable (synthetic predicate) and the engine-collision query lives only in the
 * world-dependent helpers. A uniform Cartesian grid gives STAIRCASED boundaries (a documented
 * approximation; conformal / finite-volume fitting is the higher-accuracy alternative -- parked).
 *
 * Sources (Google Scholar): Bilbao (2013) IEEE TASLP 21(7):1524 (geometry on a grid; staircase vs
 * fitted boundaries); Cangellaris & Wright (1991) IEEE TAP 39(10):1518 (staircase-error analysis);
 * Nooruddin & Turk (2003) IEEE TVCG 9(2):191 (solid voxelization / inside-outside).
 */
namespace UE::RealisticExplosions::Voxel
{
	/** Fill OutSolid (sized to Grid, zeroed) with 1 where IsSolidAtWorld(cell centre) is true. Pure. */
	void RasterizeSolidMask(const FExplosionVoxelGrid& Grid, TArray<uint8>& OutSolid,
		TFunctionRef<bool(const FVector& WorldCenter)> IsSolidAtWorld);

	/** True if a box of HalfExtent_cm at P has a blocking overlap on Channel. World-dependent.
	 *  QueryParams lets the caller ignore actors (e.g. the probe marker + epicenter) so they are not
	 *  voxelized as solid. */
	bool IsWorldPointSolid(const UWorld* World, const FVector& P, ECollisionChannel Channel,
		float HalfExtent_cm, const FCollisionQueryParams& QueryParams);

	/** Voxelize scene collision into OutSolid. World-dependent. IgnoreActors are excluded from the mask
	 *  (markers/the epicenter must not become walls). Phase 5 Step 7f -- BOUNDED: ONE broadphase query gathers
	 *  the in-grid colliders, then the per-cell IsWorldPointSolid test runs ONLY over each collider's cell-AABB
	 *  (mostly-air cells are never tested) -> identical mask, far fewer queries than a full-grid walk. */
	void VoxelizeSceneIntoMask(const UWorld* World, const FExplosionVoxelGrid& Grid,
		TArray<uint8>& OutSolid, ECollisionChannel Channel, const TArray<AActor*>& IgnoreActors);
}
