#include "Voxel/BlastFDTDDriver.h"
#include "ExplosionMathLibrary.h"

namespace UE::RealisticExplosions::Voxel
{
// Phase 5 Step 7d-3 -- derive a source's Friedlander time-history (Pso/Tplus/b from its charge + geometry,
// at a small near-field reference radius) and its directional injection widths (Phase 5 Step 2: a rod
// injects as a LINE -> broadside-strong, a plate as a DISC -> axial-strong, a sphere isotropic;
// volume-preserving SigPar * SigPerp^2 == SigmaBase^3 so the shape redistributes energy, never adds). The
// CPU worker (AdvanceBlast) and the GPU runner both call this -> one prep, no production drift.
FPreparedBlastSource PrepareBlastSource(const FBlastSource& Src)
{
	const double Rref      = 1.0;
	const double SigmaBase = 1.5;
	const double Z    = UExplosionMathLibrary::ScaledDistance(Rref, Src.ChargeMass_kgTNT);
	const double SrcE = UExplosionMathLibrary::GetChargeSourceElongation(Src.Shape);
	FPreparedBlastSource P;
	P.Cell    = Src.Cell;
	P.Pso     = UExplosionMathLibrary::PeakOverpressure(Z);
	P.Tplus   = UExplosionMathLibrary::PositiveDuration(Z, Src.ChargeMass_kgTNT);
	P.b       = UExplosionMathLibrary::DecayCoefficient(Z, Src.Geometry, EWaveTarget::Incident);
	P.SigPar  = SigmaBase * FMath::Pow(SrcE,  2.0 / 3.0);
	P.SigPerp = SigmaBase * FMath::Pow(SrcE, -1.0 / 3.0);
	P.Axis    = Src.Shape.AxisDirection;
	return P;
}

void AdvanceBlast(FAcousticFDTDSolver& Solver, TArrayView<const FBlastSource> Sources,
	double TargetSimTime_s, const FIntVector& ProbeCell, TArray<float>* OutProbe,
	TArray<FVector3f>* OutImpulse)
{
	if (Solver.dt_s <= 0.0)
	{
		return;
	}
	// Step 8b -- fine-resolution probe: record the probe cell's pressure after each step.
	const bool bProbe = (OutProbe != nullptr)
		&& Solver.Grid.InBounds(ProbeCell.X, ProbeCell.Y, ProbeCell.Z);
	// Phase 2D -- per-cell impulse integral J(c) += (p*v)/c * dt, integrated at FDTD resolution.
	const bool bImpulse = (OutImpulse != nullptr) && (OutImpulse->Num() == Solver.Grid.NumCells());
	const float dt_f = static_cast<float>(Solver.dt_s);

	// Precompute EACH source's drive via the shared PrepareBlastSource helper -- the SAME prep the GPU
	// runner uses (Phase 5 Step 7d-3), so the CPU and GPU production paths cannot drift. Constant over
	// the blast.
	TArray<FPreparedBlastSource, TInlineAllocator<8>> Prep;
	Prep.Reserve(Sources.Num());
	for (const FBlastSource& Src : Sources)
	{
		Prep.Add(PrepareBlastSource(Src));
	}

	while (Solver.StepCount * Solver.dt_s < TargetSimTime_s)
	{
		const double t = Solver.StepCount * Solver.dt_s;
		// Inject EVERY source's analytical waveform this step -- the soft source is additive, so the
		// sources superpose LINEARLY in the one shared field (the multi-blast interaction).
		for (const FPreparedBlastSource& P : Prep)
		{
			const double s = (t <= P.Tplus)
				? UExplosionMathLibrary::FriedlanderPressure(t, P.Pso, P.Tplus, P.b) : 0.0;
			if (s != 0.0)
			{
				Solver.AddSoftSourceEllipsoid(P.Cell, P.SigPar, P.SigPerp, P.Axis, static_cast<float>(s));
			}
		}
		Solver.Step();
		if (bProbe)
		{
			OutProbe->Add(Solver.SamplePressure(ProbeCell.X, ProbeCell.Y, ProbeCell.Z));
		}
		if (bImpulse)
		{
			// Phase 5 -- UFC 3-340-02 total object loading per cell = DRAG (momentum-flux, QUADRATIC) +
			// DIFFRACTION (positive-pressure, LINEAR) specific impulse, both along the local propagation
			// direction (geometry-aware: ~0 where p is shielded, directed along the diffracted wave). Gains
			// baked in (the component sets ImpulseDragGain=AcousticForceGain, ImpulseDiffGain=VelocityGain)
			// so the in-grid throw matches the analytical Path B throw at every charge:
			//   J += DragScale*(p*v) + DiffScale*max(p,0)*v_hat,  DragScale=G_drag*dt/c, DiffScale=G_diff*dt
			// Drag uses SIGNED p -- it does NOT cancel over the wave's passage (p and v reverse together so
			// p*v stays outward), unlike integral(-grad p) dt which returns to ~0. Diffraction is positive-
			// phase only (matches i+). Both terms are along v (v_vec = staggered face velocities averaged to
			// the cell centre: Vx[i] is the -X face; +X face is Vx[i+1]; domain-edge faces rigid=0), so they
			// collapse to one scalar coefficient times v.
			const FExplosionVoxelGrid& G = Solver.Grid;
			const float invC = (Solver.SoundSpeed_mps > 0.0)
				? static_cast<float>(1.0 / Solver.SoundSpeed_mps) : 0.0f;
			const float DragScale = static_cast<float>(Solver.ImpulseDragGain) * invC * dt_f;   // G_drag * dt/c
			const float DiffScale = static_cast<float>(Solver.ImpulseDiffGain) * dt_f;           // G_diff * dt
			for (int32 kk = 0; kk < G.Nz; ++kk)
			for (int32 jj = 0; jj < G.Ny; ++jj)
			for (int32 ii = 0; ii < G.Nx; ++ii)
			{
				if (Solver.IsSolid(ii, jj, kk))
				{
					continue;
				}
				const int32 Idx = G.Index(ii, jj, kk);
				const float P   = Solver.Pressure[Idx];
				const float Vxp = (ii + 1 < G.Nx) ? Solver.Vx[G.Index(ii + 1, jj, kk)] : 0.0f;
				const float Vyp = (jj + 1 < G.Ny) ? Solver.Vy[G.Index(ii, jj + 1, kk)] : 0.0f;
				const float Vzp = (kk + 1 < G.Nz) ? Solver.Vz[G.Index(ii, jj, kk + 1)] : 0.0f;
				const float Vxc = 0.5f * (Solver.Vx[Idx] + Vxp);
				const float Vyc = 0.5f * (Solver.Vy[Idx] + Vyp);
				const float Vzc = 0.5f * (Solver.Vz[Idx] + Vzp);
				const float Vmag2 = Vxc * Vxc + Vyc * Vyc + Vzc * Vzc;
				float Coef = P * DragScale;                                     // drag: signed p, momentum flux
				if (Vmag2 > 1.0e-20f)
				{
					Coef += FMath::Max(P, 0.0f) * DiffScale / FMath::Sqrt(Vmag2);   // diffraction: p+ along v_hat
				}
				(*OutImpulse)[Idx] += FVector3f(Vxc, Vyc, Vzc) * Coef;
			}
		}
	}
}

void AdvanceBlast(FAcousticFDTDSolver& Solver, const FIntVector& SourceCell,
	double ChargeMass_kgTNT, EBlastGeometry Geometry, double TargetSimTime_s,
	const FIntVector& ProbeCell, TArray<float>* OutProbe, TArray<FVector3f>* OutImpulse,
	const FChargeGeometry& ChargeShape)
{
	// Single-source convenience: forward to the multi-source overload with a 1-element list.
	const FBlastSource One{ SourceCell, ChargeMass_kgTNT, Geometry, ChargeShape };
	AdvanceBlast(Solver, MakeArrayView(&One, 1), TargetSimTime_s, ProbeCell, OutProbe, OutImpulse);
}
}
