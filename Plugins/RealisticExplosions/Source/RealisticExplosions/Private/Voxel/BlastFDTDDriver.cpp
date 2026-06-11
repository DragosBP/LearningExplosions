#include "Voxel/BlastFDTDDriver.h"
#include "ExplosionMathLibrary.h"

namespace UE::RealisticExplosions::Voxel
{
void AdvanceBlast(FAcousticFDTDSolver& Solver, const FIntVector& SourceCell,
	double ChargeMass_kgTNT, EBlastGeometry Geometry, double TargetSimTime_s,
	const FIntVector& ProbeCell, TArray<float>* OutProbe, TArray<FVector3f>* OutImpulse,
	const FChargeGeometry& ChargeShape)
{
	if (Solver.dt_s <= 0.0)
	{
		return;
	}
	// Step 8b -- fine-resolution probe: record the probe cell's pressure after each step.
	const bool bProbe = (OutProbe != nullptr)
		&& Solver.Grid.InBounds(ProbeCell.X, ProbeCell.Y, ProbeCell.Z);
	// Phase 2D -- per-cell impulse integral J(c) += (-grad p) * dt, integrated at FDTD resolution.
	const bool bImpulse = (OutImpulse != nullptr) && (OutImpulse->Num() == Solver.Grid.NumCells());
	const float dt_f = static_cast<float>(Solver.dt_s);

	// Source time-history = the analytical incident Friedlander positive lobe at a small near-field
	// reference radius (Layer 1). Injected as a soft source at the detonation cell.
	const double Rref  = 1.0;
	const double Z     = UExplosionMathLibrary::ScaledDistance(Rref, ChargeMass_kgTNT);
	const double Pso   = UExplosionMathLibrary::PeakOverpressure(Z);
	const double Tplus = UExplosionMathLibrary::PositiveDuration(Z, ChargeMass_kgTNT);
	const double b     = UExplosionMathLibrary::DecayCoefficient(Z, Geometry, EWaveTarget::Incident);

	// Phase 5 Step 2 -- directional source GEOMETRY (constant over the blast). A rod cylinder injects as a
	// LINE along its axis (radiates broadside-strong), a plate as a DISC (axial-strong), a sphere as an
	// isotropic blob. Volume-preserving widths (SigPar * SigPerp^2 == SigmaBase^3) so the shape
	// REDISTRIBUTES the injected energy by geometry without adding any.
	const double SigmaBase = 1.5;
	const double SrcE    = UExplosionMathLibrary::GetChargeSourceElongation(ChargeShape);
	const double SigPar  = SigmaBase * FMath::Pow(SrcE,  2.0 / 3.0);
	const double SigPerp = SigmaBase * FMath::Pow(SrcE, -1.0 / 3.0);

	while (Solver.StepCount * Solver.dt_s < TargetSimTime_s)
	{
		const double t = Solver.StepCount * Solver.dt_s;
		const double s = (t <= Tplus) ? UExplosionMathLibrary::FriedlanderPressure(t, Pso, Tplus, b) : 0.0;
		if (s != 0.0)
		{
			// Inject the analytical waveform as a LINE/DISC source per the charge geometry (broadside for
			// a rod, axial for a plate, isotropic for a sphere) -- the radiated field carries the lobe.
			Solver.AddSoftSourceEllipsoid(SourceCell, SigPar, SigPerp, ChargeShape.AxisDirection,
				static_cast<float>(s));
		}
		Solver.Step();
		if (bProbe)
		{
			OutProbe->Add(Solver.SamplePressure(ProbeCell.X, ProbeCell.Y, ProbeCell.Z));
		}
		if (bImpulse)
		{
			// Momentum-flux (radiation-pressure) impulse: J += (p * v_vec) / c * dt. The acoustic
			// intensity p*v points along propagation for an OUTGOING wave (p and v are in phase), so
			// this accumulates STRICTLY OUTWARD and does NOT cancel over the wave's passage -- unlike
			// integral(-grad p) dt, which is rho*dv and returns to ~0 once a linear pulse fully passes.
			// Geometry-aware: ~0 where p is shielded (behind walls), directed along the diffracted wave.
			// v_vec = staggered face velocities averaged to the cell centre (Vx[i] is the -X face of cell
			// i; its +X face is Vx[i+1]); domain-edge faces are rigid (0).
			const FExplosionVoxelGrid& G = Solver.Grid;
			const float invC  = (Solver.SoundSpeed_mps > 0.0)
				? static_cast<float>(1.0 / Solver.SoundSpeed_mps) : 0.0f;
			const float Scale = invC * dt_f;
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
				(*OutImpulse)[Idx] += FVector3f(P * Vxc, P * Vyc, P * Vzc) * Scale;
			}
		}
	}
}
}
