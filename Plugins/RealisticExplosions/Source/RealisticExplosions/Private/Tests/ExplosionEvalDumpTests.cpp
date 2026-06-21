// Evaluation data-dump tests: write CSVs under <Project>/Evaluation/data/ for the thesis accuracy graphs.
// These are NOT pass/fail validation -- they always succeed and exist only to export computed values so the
// Python scripts in Evaluation/scripts/ can plot them. Run headless:
//   UnrealEditor <uproject> -ExecCmds="Automation RunTests RealisticExplosions.DataDump;Quit"
//                -unattended -nopause -nullrhi -abslog=/tmp/rx_dump.log
#include "ExplosionTestsCommon.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
	// Writes Csv to <Project>/Evaluation/data/<FileName>; logs the absolute path. Returns success.
	bool WriteEvalCsv(const FString& FileName, const FString& Csv)
	{
		const FString Path = FPaths::ProjectDir() / TEXT("Evaluation/data") / FileName;
		const bool bOk = FFileHelper::SaveStringToFile(Csv, *Path);
		UE_LOG(LogTemp, Display, TEXT("RX Eval dump: %s -> %s"),
			bOk ? TEXT("WROTE") : TEXT("FAILED"), *FPaths::ConvertRelativePathToFull(Path));
		return bOk;
	}

	// Log-spaced Z in [Lo, Hi].
	double LogZ(int32 i, int32 N, double Lo, double Hi)
	{
		const double t = (N > 1) ? static_cast<double>(i) / (N - 1) : 0.0;
		return Lo * FMath::Pow(Hi / Lo, t);
	}
}

// --- 1) Analytical blast curves vs scaled distance Z (free-air + surface) ---------------------------------
// Note (unit): impulse in Pa*s is numerically identical to kPa*ms (1 Pa*s = 1 kPa*ms), so no conversion.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Dump_AnalyticalCurves,
	"RealisticExplosions.DataDump.AnalyticalCurves", RX_TEST_FLAGS)
bool FRX_Dump_AnalyticalCurves::RunTest(const FString&)
{
	using M = UExplosionMathLibrary;
	const double W = 1.0;   // 1 kg TNT reference charge
	const int32 N = 80;
	const EBlastGeometry Geoms[2] = { EBlastGeometry::FreeAir, EBlastGeometry::Surface };
	const TCHAR* Names[2] = { TEXT("freeair"), TEXT("surface") };

	FString Csv = TEXT("geometry,Z,Pso_kPa,tplus_ms,b,i_plus_kPa_ms,i_drag_kPa_ms,i_neg_kPa_ms\n");
	for (int32 g = 0; g < 2; ++g)
	{
		for (int32 i = 0; i < N; ++i)
		{
			const double Z   = LogZ(i, N, 0.2, 40.0);
			const double Pso = M::PeakOverpressure(Z, Geoms[g]);                       // Pa
			const double Tp  = M::PositiveDuration(Z, W, Geoms[g]);                    // s
			const double b   = M::DecayCoefficient(Z, Geoms[g], EWaveTarget::Incident);
			const double ip  = M::PositiveImpulse(Pso, Tp, b);                         // Pa*s
			const double idr = M::DynamicPressureImpulse(Pso, Tp, b);                  // Pa*s
			const double ine = M::IncidentNegativeImpulse(Pso, Tp, Z);                 // Pa*s
			Csv += FString::Printf(TEXT("%s,%.5g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g\n"),
				Names[g], Z, Pso / 1000.0, Tp * 1000.0, b, ip, idr, ine);
		}
	}
	TestTrue(TEXT("accuracy_curves.csv written"), WriteEvalCsv(TEXT("accuracy_curves.csv"), Csv));
	return true;
}

// --- 2) FDTD vs analytical: free-field DECAY LAW (normalized) ---------------------------------------------
// We compare the NORMALIZED decay of the FDTD momentum-flux impulse to the analytical drag impulse over
// far-field radii. Normalizing removes the arbitrary voxel-field scale (the same reason the throw normalizes
// it) and isolates the physical question: does the numerical solver reproduce the analytical free-field
// decay? Absolute peak is NOT compared -- in the near field the analytical curve carries strong-shock
// (nonlinear) decay a LINEAR acoustic solver cannot reproduce; the acoustic (far-field) regime is the fair
// comparison. One simulation, sampled at several radii (the per-cell impulse field is integrated over the blast).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Dump_FDTDvsAnalytical,
	"RealisticExplosions.DataDump.FDTDvsAnalytical", RX_TEST_FLAGS)
bool FRX_Dump_FDTDvsAnalytical::RunTest(const FString&)
{
	using M = UExplosionMathLibrary;
	using namespace UE::RealisticExplosions::Voxel;
	const double c = 343.0, rho = 1.225, W = 1.0;
	const double dx_cm = 20.0, dx_m = 0.20;
	const int32 N = 91, Cc = N / 2;                         // +-9 m grid, centred source, free-field edges
	const double Radii[] = { 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0 };

	FExplosionVoxelGrid G; G.Init(FVector::ZeroVector, dx_cm, N, N, N);
	FAcousticFDTDSolver S; S.Init(G, rho, c, 0.5);
	S.SetAbsorbingBoundaries(true);
	const FIntVector Src(Cc, Cc, Cc);
	TArray<FVector3f> Imp; Imp.Init(FVector3f::ZeroVector, G.NumCells());
	AdvanceBlast(S, Src, W, EBlastGeometry::FreeAir, /*TargetSimTime*/ 0.045,
		FIntVector(-1, -1, -1), nullptr, &Imp, FChargeGeometry());

	TArray<double> Fdtd;
	for (double R : Radii)
	{
		const int32 rCells = FMath::RoundToInt(R / dx_m);
		Fdtd.Add(static_cast<double>(Imp[G.Index(Cc + rCells, Cc, Cc)].Size()));   // |momentum-flux impulse|
	}
	const double F0 = (Fdtd.Num() && Fdtd[0] > 0.0) ? Fdtd[0] : 1.0;
	const double R0 = Radii[0];

	// Reference = ideal spherical spreading of the momentum flux (p ~ 1/R  =>  p^2 ~ 1/R^2). The solver
	// SHOULD reproduce this in free field; the empirical (nonlinear) Kinney-Graham decay is faster and is a
	// separate limitation, not what we validate the numerical solver against here.
	FString Csv = TEXT("radius_m,fdtd_norm,analytical_norm,rel_error\n");
	for (int32 i = 0; i < UE_ARRAY_COUNT(Radii); ++i)
	{
		const double Fn = Fdtd[i] / F0;
		const double An = FMath::Pow(Radii[i] / R0, -2.0);
		const double Rel = (An > 0.0) ? (Fn - An) / An : 0.0;
		Csv += FString::Printf(TEXT("%.4g,%.6g,%.6g,%.5g\n"), Radii[i], Fn, An, Rel);
	}
	TestTrue(TEXT("fdtd_vs_analytical.csv written"), WriteEvalCsv(TEXT("fdtd_vs_analytical.csv"), Csv));
	return true;
}

// --- 3) Throw driver (net specific impulse) vs Z -- calibration curve against Rigby et al. (2014) Table 2 -
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_Dump_ThrowCalibration,
	"RealisticExplosions.DataDump.ThrowCalibration", RX_TEST_FLAGS)
bool FRX_Dump_ThrowCalibration::RunTest(const FString&)
{
	using M = UExplosionMathLibrary;
	const double W = 1.0;
	const int32 N = 60;

	FString Csv = TEXT("Z,i_plus_kPa_ms,i_net_kPa_ms\n");
	for (int32 i = 0; i < N; ++i)
	{
		const double Z   = LogZ(i, N, 0.2, 40.0);
		const double Pso = M::PeakOverpressure(Z, EBlastGeometry::FreeAir);
		const double Tp  = M::PositiveDuration(Z, W, EBlastGeometry::FreeAir);
		const double b   = M::DecayCoefficient(Z, EBlastGeometry::FreeAir, EWaveTarget::Incident);
		const double ip  = M::PositiveImpulse(Pso, Tp, b);            // diffraction (Pa*s == kPa*ms)
		const double idr = M::DynamicPressureImpulse(Pso, Tp, b);     // drag
		const double ine = M::IncidentNegativeImpulse(Pso, Tp, Z);   // suction (uncapped)
		const double Push    = ip + idr;
		const double Suction = FMath::Min(ine, 0.5 * Push);          // capped at 0.5*push
		const double Net     = Push - Suction;                       // net outward throw driver
		Csv += FString::Printf(TEXT("%.5g,%.6g,%.6g\n"), Z, ip, Net);
	}
	TestTrue(TEXT("throw_calibration.csv written"), WriteEvalCsv(TEXT("throw_calibration.csv"), Csv));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
