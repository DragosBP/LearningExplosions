#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "ExplosionTypes.h"            // EBlastGeometry, FChargeGeometry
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
	 * Phase 5 Step 5a -- one injected blast source for the multi-source AdvanceBlast: a detonation cell
	 * plus its charge mass, blast geometry (sets the Friedlander decay), and FChargeGeometry (the
	 * directional source shape). A shared grid carries a LIST of these so several near-simultaneous
	 * blasts superpose in ONE acoustic field (the soft source is additive -> linear superposition).
	 */
	struct FBlastSource
	{
		FIntVector      Cell             = FIntVector::ZeroValue;
		double          ChargeMass_kgTNT = 1.0;
		EBlastGeometry  Geometry         = EBlastGeometry::FreeAir;
		FChargeGeometry Shape;            // Sphere default -> isotropic source
	};

	/**
	 * Phase 5 Step 7d-3 -- a blast source's precomputed soft-source drive: the Friedlander parameters
	 * (Pso/Tplus/b at the near-field reference radius) + the directional injection widths (SigPar along
	 * the axis, SigPerp across it) + the axis. Constant over the blast. Extracted from AdvanceBlast so the
	 * CPU worker AND the GPU runner derive the source IDENTICALLY (one prep -> no production drift).
	 */
	struct FPreparedBlastSource
	{
		FIntVector Cell    = FIntVector::ZeroValue;
		double     Pso     = 0.0;
		double     Tplus   = 0.0;
		double     b       = 0.0;
		double     SigPar  = 1.5;
		double     SigPerp = 1.5;
		FVector    Axis    = FVector(0.0, 0.0, 1.0);
	};

	/** Derive a source's Friedlander drive + directional widths (Rref=1.0, SigmaBase=1.5; volume-preserving
	 *  SigPar*SigPerp^2 == SigmaBase^3 so the shape redistributes energy, never adds). Pure / deterministic. */
	FPreparedBlastSource PrepareBlastSource(const FBlastSource& Src);

	/**
	 * Phase 3 (Step 6) / Phase 5 Step 5a -- step the solver to TargetSimTime_s, injecting EVERY source in
	 * Sources as a soft Friedlander wave each step. The soft source is ADDITIVE (Pressure[c] += ...), so
	 * the sources superpose LINEARLY in the one shared field. Resumable: loops from the solver's current
	 * StepCount, so the async worker can call it in time slices.
	 * Optional probe (Step 8b): OutProbe non-null + ProbeCell in bounds -> the cell's pressure is appended
	 * after every step (one sample per dt). Optional impulse integral (Phase 2D): OutImpulse non-null +
	 * sized to Grid.NumCells() -> each step accumulates per non-solid cell OutImpulse[c] += (p * v_vec)/c *
	 * dt, the momentum flux (radiation pressure); grid-level + source-agnostic. Each source's FChargeGeometry
	 * makes its injection DIRECTIONAL (line/disc via GetChargeSourceElongation); Sphere == isotropic.
	 */
	void AdvanceBlast(FAcousticFDTDSolver& Solver, TArrayView<const FBlastSource> Sources,
		double TargetSimTime_s, const FIntVector& ProbeCell = FIntVector(-1, -1, -1),
		TArray<float>* OutProbe = nullptr, TArray<FVector3f>* OutImpulse = nullptr);

	/** Single-source convenience -- a thin wrapper over the multi-source overload (a 1-element list). */
	void AdvanceBlast(FAcousticFDTDSolver& Solver, const FIntVector& SourceCell,
		double ChargeMass_kgTNT, EBlastGeometry Geometry, double TargetSimTime_s,
		const FIntVector& ProbeCell = FIntVector(-1, -1, -1), TArray<float>* OutProbe = nullptr,
		TArray<FVector3f>* OutImpulse = nullptr, const FChargeGeometry& ChargeShape = FChargeGeometry());
}
