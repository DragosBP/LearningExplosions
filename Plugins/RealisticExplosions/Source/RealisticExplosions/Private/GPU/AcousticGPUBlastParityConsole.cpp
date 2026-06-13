// Phase 5 Step 7c -- CPU/GPU parity for a FULL blast (soft source + Mur ABC + nonlinear).
// "RX.GPUBlastParity [N]" runs a source-driven blast on the CPU (AdvanceBlast, the oracle) and on the GPU
// (DispatchBlastBlocking, fed the CPU coefficients + precomputed per-step Friedlander amplitudes), then
// logs the max relative error. Console/PIE check, NOT a headless test (GPU is inert under -nullrhi).
//
// The kernels are PROVEN by the LINEAR cases (source + Mur ABC, nonlinear OFF) which must match tightly
// over the full horizon. The NONLINEAR cases use a SHORT horizon: a weakly-nonlinear FDTD is a positive-
// feedback system, so float(GPU) vs the CPU's double intermediates diverge over many steps -- that is
// inherent rounding sensitivity, not a code defect, so it is validated before it amplifies.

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
	bool RunBlastParityCase(int32 Dim, int32 NumSteps, EChargeShape Shape, double AspectRatio,
		bool bNonlinear, double Tol, const TCHAR* Label)
	{
		const double Rho = 1.225, C = 343.0;

		FExplosionVoxelGrid Grid;
		Grid.Init(FVector::ZeroVector, 10.0, Dim, Dim, Dim);

		FAcousticFDTDSolver CPU;
		CPU.Init(Grid, Rho, C, 0.5);
		CPU.SetAbsorbingBoundaries(true);   // Mur ABC in both cases
		if (bNonlinear)
		{
			CPU.SetNonlinear(true, 0.5);
			CPU.AmbientPressure_Pa = 50.0;  // lower P0 so the nonlinear clamp actually engages
		}

		const FIntVector Cc(Dim / 2, Dim / 2, Dim / 2);
		UE::RealisticExplosions::Voxel::FBlastSource Src;
		Src.Cell = Cc;
		Src.ChargeMass_kgTNT = 1.0;
		Src.Geometry = EBlastGeometry::FreeAir;
		Src.Shape.Shape = Shape;
		Src.Shape.AspectRatio = AspectRatio;
		Src.Shape.AxisDirection = FVector(0.0, 0.0, 1.0);

		// CPU oracle: the real driver (per-step source injection + Step with ABC [+ nonlinear]).
		TArray<UE::RealisticExplosions::Voxel::FBlastSource> CpuSources = { Src };
		const double Target = (static_cast<double>(NumSteps) - 0.5) * CPU.dt_s;
		UE::RealisticExplosions::Voxel::AdvanceBlast(CPU, CpuSources, Target, FIntVector(-1, -1, -1),
			nullptr, nullptr);

		// Replicate AdvanceBlast's source prep so the GPU gets identical widths + per-step amplitudes.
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
		P.bNonlinear = bNonlinear;
		P.NonlinearStrength = static_cast<float>(CPU.NonlinearStrength);
		P.NonlinearClamp = static_cast<float>(CPU.NonlinearClamp);
		P.AmbientPa = static_cast<float>(CPU.AmbientPressure_Pa);

		TArray<float> InitZero;
		InitZero.SetNumZeroed(Dim * Dim * Dim);
		TArray<UE::RealisticExplosions::GPU::FAcousticGPUSourceSpec> GpuSources = { GS };
		TArray<float> GpuPressure;
		if (!UE::RealisticExplosions::GPU::DispatchBlastBlocking(P, CPU.Solid, InitZero, GpuSources, Amps,
			GpuPressure) || GpuPressure.Num() != CPU.Pressure.Num())
		{
			UE_LOG(LogTemp, Error, TEXT("RX GPU blast parity [%s]: GPU dispatch failed."), Label);
			return false;
		}

		double Peak = 0.0, MaxAbs = 0.0;
		for (int32 i = 0; i < CPU.Pressure.Num(); ++i)
		{
			Peak = FMath::Max(Peak, FMath::Abs(static_cast<double>(CPU.Pressure[i])));
			MaxAbs = FMath::Max(MaxAbs, FMath::Abs(static_cast<double>(GpuPressure[i] - CPU.Pressure[i])));
		}
		const double RelErr = (Peak > 0.0) ? MaxAbs / Peak : MaxAbs;
		const bool bPass = RelErr < Tol;

		UE_LOG(LogTemp, Display,
			TEXT("RX GPU blast parity [%s] %s: %d^3, %d steps, nonlin=%d -> peak=%.1f Pa, maxAbsErr=%.4g, relErr=%.3g (tol %.0e)"),
			Label, bPass ? TEXT("PASS") : TEXT("FAIL"), Dim, NumSteps, bNonlinear ? 1 : 0,
			Peak, MaxAbs, RelErr, Tol);
		return bPass;
	}
}

static FAutoConsoleCommand GRXGPUBlastParityCmd(
	TEXT("RX.GPUBlastParity"),
	TEXT("Phase 5 Step 7c: CPU/GPU parity for a full blast (soft source + Mur ABC + nonlinear). LINEAR cases "
	     "(nonlinear off) prove the kernels over the full horizon; NONLINEAR cases use a short horizon "
	     "(rounding sensitivity). Optional arg: linear-case step count (default 80)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		int32 N = 80;
		if (Args.Num() > 0)
		{
			N = FMath::Clamp(FCString::Atoi(*Args[0]), 1, 5000);
		}
		const int32 Dim = 24;
		const int32 NShort = FMath::Max(1, N / 3);   // nonlinear: short horizon before chaotic divergence
		// LINEAR (nonlinear OFF): full horizon, tight -- these PROVE the source + ABC kernels.
		const bool bA = RunBlastParityCase(Dim, N, EChargeShape::Sphere,   1.0, /*nonlin*/ false, 1e-3, TEXT("sphere-linear"));
		const bool bB = RunBlastParityCase(Dim, N, EChargeShape::Cylinder, 3.0, /*nonlin*/ false, 1e-3, TEXT("cylinder-linear"));
		// NONLINEAR (on): short horizon, looser -- validates the nonlinear arithmetic before it amplifies.
		const bool bC = RunBlastParityCase(Dim, NShort, EChargeShape::Sphere,   1.0, /*nonlin*/ true, 1e-2, TEXT("sphere-nonlinear"));
		const bool bD = RunBlastParityCase(Dim, NShort, EChargeShape::Cylinder, 3.0, /*nonlin*/ true, 1e-2, TEXT("cylinder-nonlinear"));
		UE_LOG(LogTemp, Display, TEXT("RX GPU blast parity OVERALL: %s"),
			(bA && bB && bC && bD) ? TEXT("PASS") : TEXT("FAIL"));
	}));
