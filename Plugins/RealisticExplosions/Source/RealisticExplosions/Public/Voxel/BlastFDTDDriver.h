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
	 */
	void AdvanceBlast(FAcousticFDTDSolver& Solver, const FIntVector& SourceCell,
		double ChargeMass_kgTNT, EBlastGeometry Geometry, double TargetSimTime_s,
		const FIntVector& ProbeCell = FIntVector(-1, -1, -1), TArray<float>* OutProbe = nullptr);
}
