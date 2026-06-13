// Phase 5 Step 7d-1 -- CPU/GPU parity for the THROW output (per-cell momentum-flux impulse field) + the
// probe history. "RX.GPUImpulseParity [N]" runs a source-driven blast on the CPU (AdvanceBlast, which
// already integrates &OutImpulse + &OutProbe -- the oracle) and on the GPU (DispatchBlastFull), then logs
// the max relative error of the impulse field + the probe series. LINEAR (nonlinear OFF, full horizon) so
// the comparison is tight. Console/PIE check, NOT a headless test (GPU is inert under -nullrhi).

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "Voxel/ExplosionVoxelGrid.h"
#include "Voxel/AcousticFDTDSolver.h"
#include "Voxel/BlastFDTDDriver.h"
#include "ExplosionTypes.h"
#include "ExplosionMathLibrary.h"
#include "AcousticGPUSolver.h"

namespace
{
	bool RunImpulseParityCase(int32 Dim, int32 NumSteps, EChargeShape Shape, double AspectRatio,
		const TCHAR* Label)
	{
		const double Rho = 1.225, C = 343.0;

		FExplosionVoxelGrid Grid;
		Grid.Init(FVector::ZeroVector, 10.0, Dim, Dim, Dim);

		FAcousticFDTDSolver CPU;
		CPU.Init(Grid, Rho, C, 0.5);
		CPU.SetAbsorbingBoundaries(true);   // Mur ABC (nonlinear OFF -> tight impulse parity)
		// Phase 5 -- exercise BOTH impulse terms (drag + diffraction) so parity covers the full UFC formula.
		CPU.ImpulseDragGain = 1.0;
		CPU.ImpulseDiffGain = 0.5;

		const FIntVector Cc(Dim / 2, Dim / 2, Dim / 2);
		const FIntVector ProbeCell(Dim / 2 + 5, Dim / 2, Dim / 2);   // offset so the wave reaches it
		UE::RealisticExplosions::Voxel::FBlastSource Src;
		Src.Cell = Cc;
		Src.ChargeMass_kgTNT = 1.0;
		Src.Geometry = EBlastGeometry::FreeAir;
		Src.Shape.Shape = Shape;
		Src.Shape.AspectRatio = AspectRatio;
		Src.Shape.AxisDirection = FVector(0.0, 0.0, 1.0);

		// CPU oracle: AdvanceBlast integrates the per-cell impulse + records the probe.
		TArray<UE::RealisticExplosions::Voxel::FBlastSource> CpuSources = { Src };
		TArray<float> CpuProbe;
		TArray<FVector3f> CpuImpulse;
		CpuImpulse.Init(FVector3f::ZeroVector, Grid.NumCells());
		const double Target = (static_cast<double>(NumSteps) - 0.5) * CPU.dt_s;
		UE::RealisticExplosions::Voxel::AdvanceBlast(CPU, CpuSources, Target, ProbeCell, &CpuProbe, &CpuImpulse);

		// Replicate AdvanceBlast's source prep for the GPU.
		const double Rref = 1.0, SigmaBase = 1.5;
		const double Z      = UExplosionMathLibrary::ScaledDistance(Rref, Src.ChargeMass_kgTNT);
		const double SrcE   = UExplosionMathLibrary::GetChargeSourceElongation(Src.Shape);
		const double Pso    = UExplosionMathLibrary::PeakOverpressure(Z);
		const double Tplus  = UExplosionMathLibrary::PositiveDuration(Z, Src.ChargeMass_kgTNT);
		const double bDecay = UExplosionMathLibrary::DecayCoefficient(Z, Src.Geometry, EWaveTarget::Incident);
		const double SigPar  = SigmaBase * FMath::Pow(SrcE,  2.0 / 3.0);
		const double SigPerp = SigmaBase * FMath::Pow(SrcE, -1.0 / 3.0);

		TArray<float> Amps;
		Amps.SetNumUninitialized(NumSteps);
		for (int32 n = 0; n < NumSteps; ++n)
		{
			const double t = n * CPU.dt_s;
			Amps[n] = static_cast<float>((t <= Tplus)
				? UExplosionMathLibrary::FriedlanderPressure(t, Pso, Tplus, bDecay) : 0.0);
		}

		UE::RealisticExplosions::GPU::FAcousticGPUSourceSpec GS;
		GS.CellX = Cc.X; GS.CellY = Cc.Y; GS.CellZ = Cc.Z;
		GS.SigPar = static_cast<float>(SigPar); GS.SigPerp = static_cast<float>(SigPerp);
		GS.AxisX = 0.0f; GS.AxisY = 0.0f; GS.AxisZ = 1.0f;

		UE::RealisticExplosions::GPU::FAcousticGPUBlastParams P;
		P.Nx = Dim; P.Ny = Dim; P.Nz = Dim; P.NumSteps = NumSteps;
		P.VelCoef = static_cast<float>(CPU.dt_s / (CPU.Density_kgm3 * CPU.dx_m));
		P.PreCoef = static_cast<float>(CPU.Density_kgm3 * CPU.SoundSpeed_mps * CPU.SoundSpeed_mps * CPU.dt_s / CPU.dx_m);
		P.bAbsorbing = true;
		P.MurK = static_cast<float>((CPU.SoundSpeed_mps * CPU.dt_s - CPU.dx_m)
			/ (CPU.SoundSpeed_mps * CPU.dt_s + CPU.dx_m));
		P.bNonlinear = false;

		// Match the CPU AdvanceBlast accumulation exactly: DragScale = G_drag*dt/c, DiffScale = G_diff*dt.
		const float DragScale = static_cast<float>(CPU.ImpulseDragGain * CPU.dt_s / CPU.SoundSpeed_mps);
		const float DiffScale = static_cast<float>(CPU.ImpulseDiffGain * CPU.dt_s);
		const int32 ProbeIdx = Grid.Index(ProbeCell.X, ProbeCell.Y, ProbeCell.Z);

		TArray<float> InitZero;
		InitZero.SetNumZeroed(Dim * Dim * Dim);
		TArray<UE::RealisticExplosions::GPU::FAcousticGPUSourceSpec> GpuSources = { GS };
		UE::RealisticExplosions::GPU::FAcousticGPUBlastOutputs Out;
		if (!UE::RealisticExplosions::GPU::DispatchBlastFull(P, CPU.Solid, InitZero, GpuSources, Amps,
			/*bAccumulateImpulse*/ true, DragScale, DiffScale, ProbeIdx, Out)
			|| Out.Impulse.Num() != CpuImpulse.Num())
		{
			UE_LOG(LogTemp, Error, TEXT("RX GPU impulse parity [%s]: GPU dispatch failed."), Label);
			return false;
		}

		// Impulse field: max vector-magnitude error vs the peak |J|.
		double PeakJ = 0.0, MaxAbsJ = 0.0;
		for (int32 i = 0; i < CpuImpulse.Num(); ++i)
		{
			PeakJ = FMath::Max(PeakJ, static_cast<double>(CpuImpulse[i].Size()));
			MaxAbsJ = FMath::Max(MaxAbsJ, static_cast<double>((Out.Impulse[i] - CpuImpulse[i]).Size()));
		}
		const double RelErrJ = (PeakJ > 0.0) ? MaxAbsJ / PeakJ : MaxAbsJ;

		// Probe series.
		double PeakP = 0.0, MaxAbsP = 0.0;
		const int32 NProbe = FMath::Min(CpuProbe.Num(), Out.Probe.Num());
		for (int32 n = 0; n < NProbe; ++n)
		{
			PeakP = FMath::Max(PeakP, FMath::Abs(static_cast<double>(CpuProbe[n])));
			MaxAbsP = FMath::Max(MaxAbsP, FMath::Abs(static_cast<double>(Out.Probe[n] - CpuProbe[n])));
		}
		const double RelErrP = (PeakP > 0.0) ? MaxAbsP / PeakP : MaxAbsP;

		const bool bPass = (RelErrJ < 1e-3) && (RelErrP < 1e-3);
		UE_LOG(LogTemp, Display,
			TEXT("RX GPU impulse parity [%s] %s: %d^3, %d steps -> impulse peakJ=%.4g relErr=%.3g | probe peak=%.1f relErr=%.3g"),
			Label, bPass ? TEXT("PASS") : TEXT("FAIL"), Dim, NumSteps, PeakJ, RelErrJ, PeakP, RelErrP);
		return bPass;
	}
}

static FAutoConsoleCommand GRXGPUImpulseParityCmd(
	TEXT("RX.GPUImpulseParity"),
	TEXT("Phase 5 Step 7d-1: CPU/GPU parity for the throw (per-cell impulse field) + the probe history, "
	     "linear (nonlinear off). PASS if relErr < 1e-3. Optional arg: number of steps (default 80)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		int32 N = 80;
		if (Args.Num() > 0)
		{
			N = FMath::Clamp(FCString::Atoi(*Args[0]), 1, 5000);
		}
		const int32 Dim = 24;
		const bool bSphere   = RunImpulseParityCase(Dim, N, EChargeShape::Sphere,   1.0, TEXT("sphere"));
		const bool bCylinder = RunImpulseParityCase(Dim, N, EChargeShape::Cylinder, 3.0, TEXT("cylinder"));
		UE_LOG(LogTemp, Display, TEXT("RX GPU impulse parity OVERALL: %s"),
			(bSphere && bCylinder) ? TEXT("PASS") : TEXT("FAIL"));
	}));
