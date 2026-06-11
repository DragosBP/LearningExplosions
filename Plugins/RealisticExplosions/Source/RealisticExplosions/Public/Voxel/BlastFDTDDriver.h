#pragma once

#include "CoreMinimal.h"
#include "ExplosionTypes.h"            // EBlastGeometry
#include "Voxel/AcousticFDTDSolver.h"

/**
 * Phase 3 (Step 6) -- synchronous blast-evolution driver: advance the acoustic FDTD solver to a
 * target sim time, injecting the analytical incident Friedlander wave (Layer 1) at the source cell
 * each step as a soft source. Pure / deterministic (no threads, no world) so it is headless-testable;
 * the async worker just calls this in time slices.
 */
namespace UE::RealisticExplosions::Voxel
{
	/**
	 * Step the solver to TargetSimTime_s, injecting the analytical Friedlander source each step.
	 * Optional probe (Step 8b): when OutProbe is non-null and ProbeCell is in bounds, the cell's
	 * pressure is appended after every step (one sample per dt) -- the fine-resolution probe history.
	 * Optional impulse integral (Phase 2D): when OutImpulse is non-null and sized to Grid.NumCells(),
	 * each step accumulates per non-solid cell OutImpulse[c] += (p * v_vec) / c * dt -- the momentum
	 * flux (radiation pressure) the wave imparts, integrated at FDTD resolution. Directed along the
	 * (diffracted) propagation and non-cancelling over the passage -> frame-rate-independent in-grid
	 * throw. (NOT integral(-grad p) dt, which is rho*dv and cancels to ~0 once a linear pulse passes.)
	 * Phase 5 Step 2 -- ChargeShape (default Sphere) makes the injected source DIRECTIONAL: each soft-
	 * source cell is weighted by GetChargeShapeFactor(ChargeShape, dir), so the in-grid field (and thus
	 * the in-grid throw + damage that read it) becomes anisotropic. Sphere == isotropic (no change).
	 */
	void AdvanceBlast(FAcousticFDTDSolver& Solver, const FIntVector& SourceCell,
		double ChargeMass_kgTNT, EBlastGeometry Geometry, double TargetSimTime_s,
		const FIntVector& ProbeCell = FIntVector(-1, -1, -1), TArray<float>* OutProbe = nullptr,
		TArray<FVector3f>* OutImpulse = nullptr, const FChargeGeometry& ChargeShape = FChargeGeometry());
}
