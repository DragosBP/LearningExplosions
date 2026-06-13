// Tooling: developer settings, perf ring/readout, acoustic LOD, profile inspector model.
#include "ExplosionTestsCommon.h"

#if WITH_DEV_AUTOMATION_TESTS


// ===========================================================================
// Project settings
// ===========================================================================

// The UDeveloperSettings CDO is reachable headlessly, so we can smoke-test that the class is
// registered and its defaults are sane (the profile-fallback / ceiling-clamp / debug-gate consumers
// are world/editor-dependent and are verified in PIE).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_DeveloperSettings_DefaultsSane,
	"RealisticExplosions.Settings.DeveloperSettings_DefaultsSane", RX_TEST_FLAGS)
bool FRX_DeveloperSettings_DefaultsSane::RunTest(const FString&)
{
	const UExplosionLabDeveloperSettings* S = UExplosionLabDeveloperSettings::Get();
	TestNotNull(TEXT("DeveloperSettings CDO is registered"), S);
	if (S)
	{
		TestTrue(TEXT("Master debug defaults ON (so existing behaviour is unchanged)"), S->bMasterDebugEnable);
		TestTrue(TEXT("Voxel-cell ceiling is sane (>= ClampMin 1000)"), S->MaxVoxelCellsCeiling >= 1000);
	}
	return true;
}

// The Lab subsystem's perf ring is a plain value type, so the rolling-window logic is testable without
// a world. (The registry + slow-mo helper are subsystem/world-dependent -> PIE-verified.)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_PerfRing_RollingWindow,
	"RealisticExplosions.Settings.PerfRing_RollingWindow", RX_TEST_FLAGS)
bool FRX_PerfRing_RollingWindow::RunTest(const FString&)
{
	FExplosionPerfRing Ring(120);
	TestEqual(TEXT("empty Num"), Ring.Num(), 0);
	TestNearlyEqual(TEXT("empty Latest is zeroed"), Ring.Latest().SolverTickMs, 0.0f, 1e-6f);

	// Small fill (no wrap): 3 samples -> Num 3, Latest is the last.
	for (int32 i = 0; i < 3; ++i)
	{
		FExplosionPerfSample S;
		S.SolverTickMs = static_cast<float>(i);
		Ring.Push(S);
	}
	TestEqual(TEXT("Num after 3 pushes"), Ring.Num(), 3);
	TestNearlyEqual(TEXT("Latest after 3 pushes"), Ring.Latest().SolverTickMs, 2.0f, 1e-6f);

	// Overfill: push 200 with SolverTickMs = i -> keeps the most recent 120 (i = 80..199).
	Ring.Reset();
	for (int32 i = 0; i < 200; ++i)
	{
		FExplosionPerfSample S;
		S.SolverTickMs = static_cast<float>(i);
		S.BreakEvents  = 2;
		Ring.Push(S);
	}
	TestEqual(TEXT("Num caps at capacity"), Ring.Num(), 120);
	TestNearlyEqual(TEXT("Latest is the last pushed (199)"), Ring.Latest().SolverTickMs, 199.0f, 1e-3f);
	TestNearlyEqual(TEXT("Average over the 80..199 window"), Ring.Average().SolverTickMs, 139.5f, 1e-2f);
	TestEqual(TEXT("Average BreakEvents == 2"), Ring.Average().BreakEvents, 2);
	return true;
}

// the LOD decision is a PURE static (no world), so the cap + distance-scaling policy is
// testable headlessly. The view-distance fetch + the runtime analytical-only fallback are PIE-verified.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_AcousticLOD_Decision,
	"RealisticExplosions.Settings.AcousticLOD_Decision", RX_TEST_FLAGS)
bool FRX_AcousticLOD_Decision::RunTest(const FString&)
{
	using FDecision = UExplosionLabSubsystem::FAcousticLODDecision;
	const int32  Base = 250000;
	const double Near = 20.0, Far = 80.0, MinFrac = 0.25;

	// Over the concurrent-grid cap -> denied (analytical-only), budget 0.
	const FDecision Over = UExplosionLabSubsystem::ResolveAcousticLOD(3, 3, 0.0, Near, Far, MinFrac, Base);
	TestFalse(TEXT("at cap -> !bAllowGrid"), Over.bAllowGrid);
	TestEqual(TEXT("at cap -> budget 0"), Over.CellBudget, 0);

	// Under the cap + near (dist <= Near) -> full budget.
	const FDecision NearD = UExplosionLabSubsystem::ResolveAcousticLOD(0, 3, 10.0, Near, Far, MinFrac, Base);
	TestTrue(TEXT("near -> allowed"), NearD.bAllowGrid);
	TestEqual(TEXT("near -> full budget"), NearD.CellBudget, Base);

	// Under the cap + far (dist >= Far) -> smallest budget (~Base*MinFraction).
	const FDecision FarD = UExplosionLabSubsystem::ResolveAcousticLOD(1, 3, 200.0, Near, Far, MinFrac, Base);
	TestTrue(TEXT("far -> allowed"), FarD.bAllowGrid);
	TestEqual(TEXT("far -> min-fraction budget"), FarD.CellBudget,
		FMath::Max(1, static_cast<int32>(FMath::FloorToInt(Base * MinFrac))));

	// Midway (dist = halfway) -> interpolated, strictly between the far and near budgets.
	const FDecision MidD = UExplosionLabSubsystem::ResolveAcousticLOD(0, 3, 50.0, Near, Far, MinFrac, Base);
	TestTrue(TEXT("mid > far budget"), MidD.CellBudget > FarD.CellBudget);
	TestTrue(TEXT("mid < near budget"), MidD.CellBudget < NearD.CellBudget);

	// MaxGrids <= 0 disables the cap entirely (always allowed even with many active grids).
	const FDecision NoCap = UExplosionLabSubsystem::ResolveAcousticLOD(99, 0, 0.0, Near, Far, MinFrac, Base);
	TestTrue(TEXT("MaxGrids=0 -> cap disabled, allowed"), NoCap.bAllowGrid);
	return true;
}

// The inspector model is a plain UObject (no world), so the reflection walk + get/set + the critical
// duplicate-isolation guarantee are testable headlessly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_ProfileInspectorModel_WalkAndEdit,
	"RealisticExplosions.Settings.ProfileInspectorModel_WalkAndEdit", RX_TEST_FLAGS)
bool FRX_ProfileInspectorModel_WalkAndEdit::RunTest(const FString&)
{
	UExplosionProfile* Src = NewObject<UExplosionProfile>(GetTransientPackage());
	Src->ChargeMass_kg = 2.0;
	Src->ExplosiveType = EExplosiveType::TNT;

	UExplosionProfileInspectorModel* M = NewObject<UExplosionProfileInspectorModel>(GetTransientPackage());
	M->BuildFromProfile(Src);

	UExplosionProfile* Edited = M->GetEditedProfile();
	TestNotNull(TEXT("EditedProfile created"), Edited);
	TestTrue(TEXT("EditedProfile is a distinct duplicate (not the source)"), Edited != Src);

	auto FindRow = [&](FName N) -> const FExplosionParamRow*
	{
		for (const FExplosionParamRow& R : M->Rows) { if (R.Name == N) { return &R; } }
		return nullptr;
	};

	const FExplosionParamRow* Mass   = FindRow(TEXT("ChargeMass_kg"));
	const FExplosionParamRow* EType  = FindRow(TEXT("ExplosiveType"));
	const FExplosionParamRow* Dmg    = FindRow(TEXT("bApplyExplosionDamage"));
	const FExplosionParamRow* Shape  = FindRow(TEXT("Shape"));
	const FExplosionParamRow* Aspect = FindRow(TEXT("AspectRatio"));
	const FExplosionParamRow* Axis   = FindRow(TEXT("AxisDirection"));

	TestTrue(TEXT("ChargeMass_kg row is Real"),       Mass   && Mass->Type   == EExplosionParamType::Real);
	TestTrue(TEXT("ExplosiveType row is Enum"),       EType  && EType->Type   == EExplosionParamType::Enum);
	TestTrue(TEXT("bApplyExplosionDamage row is Bool"), Dmg  && Dmg->Type     == EExplosionParamType::Bool);
	TestTrue(TEXT("Geometry.Shape row is Enum"),      Shape  && Shape->Type   == EExplosionParamType::Enum);
	TestTrue(TEXT("Geometry.AspectRatio row is Real"), Aspect && Aspect->Type == EExplosionParamType::Real);
	TestTrue(TEXT("Geometry.AxisDirection row is Vector"), Axis && Axis->Type == EExplosionParamType::Vector);

	TestTrue(TEXT("nested rows carry GroupName=Geometry"), Shape && Shape->GroupName == FName(TEXT("Geometry")));
	TestTrue(TEXT("ExplosiveType options include TNT"), EType && EType->EnumOptions.Contains(TEXT("TNT")));

	// Round-trip + the headline guarantee: edits hit the duplicate, NEVER the source asset.
	if (Mass)
	{
		TestNearlyEqual(TEXT("duplicated mass read back"), M->GetRowReal(Mass->Index), 2.0, 1e-9);
		M->SetRowReal(Mass->Index, 5.0);
		TestNearlyEqual(TEXT("set/get round-trip"), M->GetRowReal(Mass->Index), 5.0, 1e-9);
		TestNearlyEqual(TEXT("edit landed on the duplicate"), Edited->ChargeMass_kg, 5.0, 1e-9);
		TestNearlyEqual(TEXT("SOURCE asset UNCHANGED"), Src->ChargeMass_kg, 2.0, 1e-9);
	}
	if (Dmg)
	{
		const bool b0 = M->GetRowBool(Dmg->Index);
		M->SetRowBool(Dmg->Index, !b0);
		TestTrue(TEXT("bool round-trip"), M->GetRowBool(Dmg->Index) == !b0);
	}
	if (Axis)
	{
		M->SetRowVector(Axis->Index, FVector(1, 0, 0));
		TestTrue(TEXT("vector round-trip"), M->GetRowVector(Axis->Index).Equals(FVector(1, 0, 0), 1e-6));
	}
	return true;
}

// The perf-monitor formatter is a pure static, so the HUD-string formatting is testable headlessly
// (smoothed ms from the average; instantaneous counts from the latest sample).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRX_PerfReadout_Formats,
	"RealisticExplosions.Settings.PerfReadout_Formats", RX_TEST_FLAGS)
bool FRX_PerfReadout_Formats::RunTest(const FString&)
{
	FExplosionPerfSample Latest;
	Latest.SolverTickMs = 0.42f; Latest.BreakEvents = 12; Latest.ActiveExplosions = 1; Latest.VoxelStepMs = 1.80f;
	FExplosionPerfSample Average;
	Average.SolverTickMs = 0.40f; Average.BreakEvents = 10; Average.ActiveExplosions = 1; Average.VoxelStepMs = 1.70f;

	const FExplosionPerfReadout R = UExplosionLabSubsystem::FormatReadout(Latest, Average);
	TestEqual(TEXT("SolverMs uses the smoothed average"), R.SolverMs, FString(TEXT("0.40 ms")));
	TestEqual(TEXT("VoxelMs uses the smoothed average"),  R.VoxelMs,  FString(TEXT("1.70 ms")));
	TestEqual(TEXT("Breaks uses the latest sample"),      R.Breaks,   FString(TEXT("12")));
	TestEqual(TEXT("Active uses the latest sample"),      R.Active,   FString(TEXT("1")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
