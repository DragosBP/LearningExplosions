// Phase 5 Step 7b -- CPU/GPU parity harness for the acoustic FDTD leapfrog.
// "RX.GPUParity [N]" runs the SAME initial field for N steps on the CPU FAcousticFDTDSolver (the oracle)
// and on the GPU (DispatchLeapfrogBlocking, fed the CPU-computed coefficients), then logs the max relative
// error. Lives in the runtime module so it can see the CPU solver AND call the GPU module's API. This is a
// console/PIE check, NOT a headless test (the GPU path is inert under -nullrhi).

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "Voxel/ExplosionVoxelGrid.h"
#include "Voxel/AcousticFDTDSolver.h"
#include "AcousticGPUSolver.h"

namespace
{
	// One parity case. Returns true on PASS. bSlab adds a rigid wall plane to exercise the Solid mask.
	bool RunParityCase(int32 Dim, int32 NumSteps, bool bSlab, const TCHAR* Label)
	{
		const double Rho = 1.225;
		const double C   = 343.0;

		FExplosionVoxelGrid Grid;
		Grid.Init(FVector::ZeroVector, 10.0, Dim, Dim, Dim);   // dx = 10 cm

		FAcousticFDTDSolver CPU;
		CPU.Init(Grid, Rho, C, 0.5);

		if (bSlab)
		{
			const int32 Wall = (Dim * 3) / 4;   // a YZ wall the blast reflects off
			for (int32 k = 0; k < Dim; ++k)
			for (int32 j = 0; j < Dim; ++j)
			{
				CPU.SetSolid(Wall, j, k, true);
			}
		}

		// Seed a Gaussian pressure blob at the centre (sigma = 2 cells).
		const int32 Cc = Dim / 2;
		const double Sigma = 2.0;
		const double TwoSig2 = 2.0 * Sigma * Sigma;
		for (int32 dk = -6; dk <= 6; ++dk)
		for (int32 dj = -6; dj <= 6; ++dj)
		for (int32 di = -6; di <= 6; ++di)
		{
			const int32 i = Cc + di, j = Cc + dj, k = Cc + dk;
			if (i < 0 || i >= Dim || j < 0 || j >= Dim || k < 0 || k >= Dim)
			{
				continue;
			}
			const double R2 = static_cast<double>(di * di + dj * dj + dk * dk);
			CPU.AddPressure(i, j, k, static_cast<float>(100.0 * FMath::Exp(-R2 / TwoSig2)));
		}

		// Snapshot the identical initial conditions to hand to the GPU.
		const TArray<float> InitPressure = CPU.Pressure;
		const TArray<uint8> SolidMask    = CPU.Solid;

		// Advance the CPU oracle N steps.
		for (int32 n = 0; n < NumSteps; ++n)
		{
			CPU.Step();
		}

		// Same coefficients the CPU used (computed once, in double, then passed as float).
		UE::RealisticExplosions::GPU::FAcousticGPULeapfrogParams P;
		P.Nx = Dim; P.Ny = Dim; P.Nz = Dim;
		P.NumSteps = static_cast<uint32>(NumSteps);
		P.VelCoef = static_cast<float>(CPU.dt_s / (CPU.Density_kgm3 * CPU.dx_m));
		P.PreCoef = static_cast<float>(CPU.Density_kgm3 * CPU.SoundSpeed_mps * CPU.SoundSpeed_mps * CPU.dt_s / CPU.dx_m);

		TArray<float> GpuPressure;
		if (!UE::RealisticExplosions::GPU::DispatchLeapfrogBlocking(P, SolidMask, InitPressure, GpuPressure)
			|| GpuPressure.Num() != CPU.Pressure.Num())
		{
			UE_LOG(LogTemp, Error, TEXT("RX GPU parity [%s]: GPU dispatch failed."), Label);
			return false;
		}

		// Compare fields: max abs error vs the peak |p| of the CPU field.
		double Peak = 0.0, MaxAbs = 0.0;
		for (int32 i = 0; i < CPU.Pressure.Num(); ++i)
		{
			Peak = FMath::Max(Peak, FMath::Abs(static_cast<double>(CPU.Pressure[i])));
			MaxAbs = FMath::Max(MaxAbs, FMath::Abs(static_cast<double>(GpuPressure[i] - CPU.Pressure[i])));
		}
		const double RelErr = (Peak > 0.0) ? MaxAbs / Peak : MaxAbs;
		const bool bPass = RelErr < 1e-2;   // float(GPU) vs CPU double-intermediate; tol documented in the plan

		UE_LOG(LogTemp, Display,
			TEXT("RX GPU parity [%s] %s: %d^3 grid, %d steps -> peak=%.3f Pa, maxAbsErr=%.4g, relErr=%.3g"),
			Label, bPass ? TEXT("PASS") : TEXT("FAIL"), Dim, NumSteps, Peak, MaxAbs, RelErr);
		return bPass;
	}
}

static FAutoConsoleCommand GRXGPUParityCmd(
	TEXT("RX.GPUParity"),
	TEXT("Phase 5 Step 7b: run the FDTD leapfrog on CPU + GPU and log the max relative error (PASS if "
	     "< 1e-2). Optional arg: number of steps (default 60)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		int32 NumSteps = 60;
		if (Args.Num() > 0)
		{
			NumSteps = FMath::Clamp(FCString::Atoi(*Args[0]), 1, 5000);
		}
		const int32 Dim = 24;
		const bool bAir  = RunParityCase(Dim, NumSteps, /*bSlab*/ false, TEXT("air"));
		const bool bSlab = RunParityCase(Dim, NumSteps, /*bSlab*/ true,  TEXT("slab"));
		UE_LOG(LogTemp, Display, TEXT("RX GPU parity OVERALL: %s"),
			(bAir && bSlab) ? TEXT("PASS") : TEXT("FAIL"));
	}));
