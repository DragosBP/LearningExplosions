#include "Voxel/BlastFDTDDriver.h"
#include "ExplosionMathLibrary.h"

namespace UE::RealisticExplosions::Voxel
{
void AdvanceBlast(FAcousticFDTDSolver& Solver, const FIntVector& SourceCell,
	double ChargeMass_kgTNT, EBlastGeometry Geometry, double TargetSimTime_s,
	const FIntVector& ProbeCell, TArray<float>* OutProbe)
{
	if (Solver.dt_s <= 0.0)
	{
		return;
	}
	// Step 8b -- fine-resolution probe: record the probe cell's pressure after each step.
	const bool bProbe = (OutProbe != nullptr)
		&& Solver.Grid.InBounds(ProbeCell.X, ProbeCell.Y, ProbeCell.Z);

	// Source time-history = the analytical incident Friedlander positive lobe at a small near-field
	// reference radius (Layer 1). Injected as a soft source at the detonation cell.
	const double Rref  = 1.0;
	const double Z     = UExplosionMathLibrary::ScaledDistance(Rref, ChargeMass_kgTNT);
	const double Pso   = UExplosionMathLibrary::PeakOverpressure(Z);
	const double Tplus = UExplosionMathLibrary::PositiveDuration(Z, ChargeMass_kgTNT);
	const double b     = UExplosionMathLibrary::DecayCoefficient(Z, Geometry, EWaveTarget::Incident);

	while (Solver.StepCount * Solver.dt_s < TargetSimTime_s)
	{
		const double t = Solver.StepCount * Solver.dt_s;
		const double s = (t <= Tplus) ? UExplosionMathLibrary::FriedlanderPressure(t, Pso, Tplus, b) : 0.0;
		if (s != 0.0)
		{
			Solver.AddSoftSource(SourceCell, 1.5, static_cast<float>(s));
		}
		Solver.Step();
		if (bProbe)
		{
			OutProbe->Add(Solver.SamplePressure(ProbeCell.X, ProbeCell.Y, ProbeCell.Z));
		}
	}
}
}
