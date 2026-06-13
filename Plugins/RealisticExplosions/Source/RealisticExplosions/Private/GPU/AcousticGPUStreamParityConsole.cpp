// Phase 5 Step 7d-2 -- self-check that the STREAMING job (persistent cross-frame buffers, advanced in
// chunks) produces the SAME result as the one-graph DispatchBlastFull. "RX.GPUStreamParity [N]" runs the
// same inputs both ways on the GPU and diffs the impulse field + final pressure -- they share AddFDTDStep,
// so they must be identical (chunking only changes how many steps per graph, not the math). GPU-vs-GPU
// console check; NOT a headless test. Proves the persistent-buffer + readback plumbing is correct.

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
	using namespace UE::RealisticExplosions::GPU;

	bool RunStreamParityCase(int32 Dim, int32 NumSteps, EChargeShape Shape, double AspectRatio,
		const TCHAR* Label)
	{
		const double Rho = 1.225, C = 343.0;
		FExplosionVoxelGrid Grid;
		Grid.Init(FVector::ZeroVector, 10.0, Dim, Dim, Dim);
		FAcousticFDTDSolver Cfg;                  // only to derive dt/dx/coeffs + an all-air Solid mask
		Cfg.Init(Grid, Rho, C, 0.5);
		Cfg.SetAbsorbingBoundaries(true);

		const FIntVector Cc(Dim / 2, Dim / 2, Dim / 2);
		const FIntVector ProbeCell(Dim / 2 + 5, Dim / 2, Dim / 2);
		FChargeGeometry ShapeGeo;
		ShapeGeo.Shape = Shape; ShapeGeo.AspectRatio = AspectRatio; ShapeGeo.AxisDirection = FVector(0, 0, 1);

		// Source prep mirrors AdvanceBlast (same as the other parity consoles).
		const double Rref = 1.0, SigmaBase = 1.5, Mass = 1.0;
		const double Z      = UExplosionMathLibrary::ScaledDistance(Rref, Mass);
		const double SrcE   = UExplosionMathLibrary::GetChargeSourceElongation(ShapeGeo);
		const double Pso    = UExplosionMathLibrary::PeakOverpressure(Z);
		const double Tplus  = UExplosionMathLibrary::PositiveDuration(Z, Mass);
		const double bDecay = UExplosionMathLibrary::DecayCoefficient(Z, EBlastGeometry::FreeAir, EWaveTarget::Incident);

		FAcousticGPUSourceSpec GS;
		GS.CellX = Cc.X; GS.CellY = Cc.Y; GS.CellZ = Cc.Z;
		GS.SigPar = static_cast<float>(SigmaBase * FMath::Pow(SrcE, 2.0 / 3.0));
		GS.SigPerp = static_cast<float>(SigmaBase * FMath::Pow(SrcE, -1.0 / 3.0));
		GS.AxisX = 0.0f; GS.AxisY = 0.0f; GS.AxisZ = 1.0f;

		TArray<float> Amps; Amps.SetNumUninitialized(NumSteps);
		for (int32 n = 0; n < NumSteps; ++n)
		{
			const double t = n * Cfg.dt_s;
			Amps[n] = static_cast<float>((t <= Tplus) ? UExplosionMathLibrary::FriedlanderPressure(t, Pso, Tplus, bDecay) : 0.0);
		}

		FAcousticGPUBlastParams P;
		P.Nx = Dim; P.Ny = Dim; P.Nz = Dim; P.NumSteps = NumSteps;
		P.VelCoef = static_cast<float>(Cfg.dt_s / (Cfg.Density_kgm3 * Cfg.dx_m));
		P.PreCoef = static_cast<float>(Cfg.Density_kgm3 * Cfg.SoundSpeed_mps * Cfg.SoundSpeed_mps * Cfg.dt_s / Cfg.dx_m);
		P.bAbsorbing = true;
		P.MurK = static_cast<float>((Cfg.SoundSpeed_mps * Cfg.dt_s - Cfg.dx_m) / (Cfg.SoundSpeed_mps * Cfg.dt_s + Cfg.dx_m));
		P.bNonlinear = false;

		// Both GPU paths share AddFDTDStep, so use non-zero DRAG + DIFFRACTION scales to exercise the full
		// UFC impulse formula in both (streamed must still match one-graph bit-for-bit).
		const float DragScale = static_cast<float>(Cfg.dt_s / Cfg.SoundSpeed_mps);   // G_drag=1 -> dt/c
		const float DiffScale = static_cast<float>(0.5 * Cfg.dt_s);                  // G_diff=0.5 -> 0.5*dt
		const int32 ProbeIdx = Grid.Index(ProbeCell.X, ProbeCell.Y, ProbeCell.Z);
		TArray<float> InitZero; InitZero.SetNumZeroed(Dim * Dim * Dim);
		TArray<FAcousticGPUSourceSpec> Sources = { GS };

		// One-graph reference.
		FAcousticGPUBlastOutputs Ref;
		if (!DispatchBlastFull(P, Cfg.Solid, InitZero, Sources, Amps, true, DragScale, DiffScale, ProbeIdx, Ref))
		{
			UE_LOG(LogTemp, Error, TEXT("RX GPU stream parity [%s]: one-graph dispatch failed."), Label);
			return false;
		}

		// Streaming: drive the job to completion in small chunks.
		TSharedPtr<FAcousticGPUJob> Job = BeginBlastJob(P, Cfg.Solid, Sources, Amps, true, DragScale, DiffScale, ProbeIdx);
		if (!Job.IsValid())
		{
			UE_LOG(LogTemp, Error, TEXT("RX GPU stream parity [%s]: BeginBlastJob failed."), Label);
			return false;
		}
		if (!RunJobBlocking(Job, 16, 2000))
		{
			UE_LOG(LogTemp, Error, TEXT("RX GPU stream parity [%s]: streaming job did not resolve."), Label);
			return false;
		}
		TArray<FVector3f> StreamImp; TArray<float> StreamPres;
		if (!JobGetImpulse(Job, StreamImp) || !JobGetSnapshot(Job, StreamPres)
			|| StreamImp.Num() != Ref.Impulse.Num() || StreamPres.Num() != Ref.Pressure.Num())
		{
			UE_LOG(LogTemp, Error, TEXT("RX GPU stream parity [%s]: streaming job outputs unavailable."), Label);
			return false;
		}

		double PeakJ = 0.0, MaxAbsJ = 0.0, PeakP = 0.0, MaxAbsP = 0.0;
		for (int32 i = 0; i < Ref.Impulse.Num(); ++i)
		{
			PeakJ = FMath::Max(PeakJ, static_cast<double>(Ref.Impulse[i].Size()));
			MaxAbsJ = FMath::Max(MaxAbsJ, static_cast<double>((StreamImp[i] - Ref.Impulse[i]).Size()));
		}
		for (int32 i = 0; i < Ref.Pressure.Num(); ++i)
		{
			PeakP = FMath::Max(PeakP, FMath::Abs(static_cast<double>(Ref.Pressure[i])));
			MaxAbsP = FMath::Max(MaxAbsP, FMath::Abs(static_cast<double>(StreamPres[i] - Ref.Pressure[i])));
		}
		const double RelJ = (PeakJ > 0.0) ? MaxAbsJ / PeakJ : MaxAbsJ;
		const double RelP = (PeakP > 0.0) ? MaxAbsP / PeakP : MaxAbsP;
		const bool bPass = (RelJ < 1e-5) && (RelP < 1e-5);

		UE_LOG(LogTemp, Display,
			TEXT("RX GPU stream parity [%s] %s: %d^3, %d steps -> impulse relErr=%.3g, pressure relErr=%.3g (streamed vs one-graph)"),
			Label, bPass ? TEXT("PASS") : TEXT("FAIL"), Dim, NumSteps, RelJ, RelP);
		return bPass;
	}
}

static FAutoConsoleCommand GRXGPUStreamParityCmd(
	TEXT("RX.GPUStreamParity"),
	TEXT("Phase 5 Step 7d-2: confirm the chunked streaming GPU job matches the one-graph DispatchBlastFull "
	     "(impulse + final pressure). PASS if relErr < 1e-5. Optional arg: number of steps (default 80)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		int32 N = 80;
		if (Args.Num() > 0)
		{
			N = FMath::Clamp(FCString::Atoi(*Args[0]), 1, 2000);
		}
		const int32 Dim = 24;
		const bool bSphere   = RunStreamParityCase(Dim, N, EChargeShape::Sphere,   1.0, TEXT("sphere"));
		const bool bCylinder = RunStreamParityCase(Dim, N, EChargeShape::Cylinder, 3.0, TEXT("cylinder"));
		UE_LOG(LogTemp, Display, TEXT("RX GPU stream parity OVERALL: %s"),
			(bSphere && bCylinder) ? TEXT("PASS") : TEXT("FAIL"));
	}));
