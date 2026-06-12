#include "ExplosionLabSubsystem.h"

#include "ExplosionEpicenter.h"
#include "ExplosionAcousticSolverComponent.h"   // Phase 5 Step 5b -- acoustic-lead clustering
#include "ExplosionLabDeveloperSettings.h"      // Phase 5 Step 5b -- cluster radius/window
#include "Engine/GameInstance.h"
#include "Engine/Engine.h"        // GetWorldFromContextObject
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"      // Phase 5 Step 8 -- view distance for LOD
#include "Camera/PlayerCameraManager.h"          // Phase 5 Step 8 -- GetCameraLocation
#include "Kismet/GameplayStatics.h"

void UExplosionLabSubsystem::RegisterExplosion(AExplosionEpicenter* Epicenter)
{
	if (Epicenter)
	{
		ActiveExplosions.AddUnique(Epicenter);
	}
}

void UExplosionLabSubsystem::UnregisterExplosion(AExplosionEpicenter* Epicenter)
{
	// Drop the target AND any entries that have since gone stale.
	ActiveExplosions.RemoveAll([Epicenter](const TWeakObjectPtr<AExplosionEpicenter>& W)
	{
		return !W.IsValid() || W.Get() == Epicenter;
	});
}

TArray<AExplosionEpicenter*> UExplosionLabSubsystem::GetActiveExplosions() const
{
	TArray<AExplosionEpicenter*> Out;
	Out.Reserve(ActiveExplosions.Num());
	for (const TWeakObjectPtr<AExplosionEpicenter>& W : ActiveExplosions)
	{
		if (AExplosionEpicenter* E = W.Get())
		{
			Out.Add(E);
		}
	}
	return Out;
}

int32 UExplosionLabSubsystem::GetActiveExplosionCount() const
{
	int32 Count = 0;
	for (const TWeakObjectPtr<AExplosionEpicenter>& W : ActiveExplosions)
	{
		if (W.IsValid())
		{
			++Count;
		}
	}
	return Count;
}

// ----- Phase 5 Step 5b: multi-blast acoustic clustering -----

void UExplosionLabSubsystem::RegisterAcousticLead(UExplosionAcousticSolverComponent* Comp, const FVector& Pos)
{
	if (!Comp)
	{
		return;
	}
	double Now = 0.0;
	if (const UGameInstance* GI = GetGameInstance())
	{
		if (const UWorld* W = GI->GetWorld()) { Now = W->GetTimeSeconds(); }
	}
	// Idempotent: refresh an existing lead's position + time (e.g. when its cluster grows on a join).
	for (FAcousticLead& L : AcousticLeads)
	{
		if (L.Comp.Get() == Comp) { L.Pos = Pos; L.Time_s = Now; return; }
	}
	FAcousticLead Lead;
	Lead.Comp   = Comp;
	Lead.Pos    = Pos;
	Lead.Time_s = Now;
	AcousticLeads.Add(Lead);
}

void UExplosionLabSubsystem::UnregisterAcousticLead(UExplosionAcousticSolverComponent* Comp)
{
	AcousticLeads.RemoveAll([Comp](const FAcousticLead& L)
	{
		return !L.Comp.IsValid() || L.Comp.Get() == Comp;
	});
}

UExplosionAcousticSolverComponent* UExplosionLabSubsystem::FindJoinableLead(const FVector& Pos) const
{
	const UExplosionLabDeveloperSettings* Settings = UExplosionLabDeveloperSettings::Get();
	const double Radius_cm = Settings->AcousticClusterRadius_m * 100.0;   // m -> cm (world units)
	const double Window_s  = Settings->AcousticClusterWindow_s;
	const double R2        = Radius_cm * Radius_cm;
	double Now = 0.0;
	if (const UGameInstance* GI = GetGameInstance())
	{
		if (const UWorld* W = GI->GetWorld()) { Now = W->GetTimeSeconds(); }
	}
	UExplosionAcousticSolverComponent* Best = nullptr;
	double BestTime = -1.0;
	for (const FAcousticLead& L : AcousticLeads)
	{
		UExplosionAcousticSolverComponent* C = L.Comp.Get();
		if (!C || (Now - L.Time_s) > Window_s)
		{
			continue;   // stale lead, or it detonated too long ago to be "near-simultaneous"
		}
		if (FVector::DistSquared(L.Pos, Pos) <= R2 && L.Time_s > BestTime)
		{
			BestTime = L.Time_s;
			Best     = C;
		}
	}
	return Best;
}

bool UExplosionLabSubsystem::IsPointInActiveAcousticGrid(const FVector& WorldPos) const
{
	for (const FAcousticLead& L : AcousticLeads)
	{
		if (const UExplosionAcousticSolverComponent* C = L.Comp.Get())
		{
			if (C->IsActiveAndContains(WorldPos))
			{
				return true;
			}
		}
	}
	return false;
}

// ----- Phase 5 Step 8: acoustic LOD / concurrent-grid budget -----

UExplosionLabSubsystem::FAcousticLODDecision UExplosionLabSubsystem::ResolveAcousticLOD(
	int32 ActiveGridCount, int32 MaxGrids, double DistToView_m,
	double Near_m, double Far_m, double MinFraction, int32 BaseCellBudget)
{
	FAcousticLODDecision Out;
	// Concurrent-grid cap: once the active grids reach the cap, deny a NEW grid (analytical-only fallback).
	// MaxGrids <= 0 disables the cap entirely.
	if (MaxGrids > 0 && ActiveGridCount >= MaxGrids)
	{
		Out.bAllowGrid = false;
		Out.CellBudget = 0;
		return Out;
	}
	// Distance LOD: full budget within Near, MinFraction at/beyond Far, linear in between (floored at 1 cell).
	const double Span = FMath::Max(Far_m - Near_m, KINDA_SMALL_NUMBER);
	const double T    = FMath::Clamp((DistToView_m - Near_m) / Span, 0.0, 1.0);
	const double Frac = FMath::Lerp(1.0, FMath::Clamp(MinFraction, 0.0, 1.0), T);
	Out.bAllowGrid = true;
	Out.CellBudget = FMath::Max(1, static_cast<int32>(FMath::FloorToInt(BaseCellBudget * Frac)));
	return Out;
}

int32 UExplosionLabSubsystem::GetActiveAcousticGridCount() const
{
	int32 Count = 0;
	for (const FAcousticLead& L : AcousticLeads)
	{
		if (L.Comp.IsValid())
		{
			++Count;
		}
	}
	return Count;
}

UExplosionLabSubsystem::FAcousticLODDecision UExplosionLabSubsystem::ResolveAcousticLODForBlast(
	const FVector& Pos, int32 BaseCellBudget) const
{
	const UExplosionLabDeveloperSettings* S = UExplosionLabDeveloperSettings::Get();
	double DistToView_m = 0.0;   // no view (e.g. headless) -> treat as near -> full budget
	if (const UGameInstance* GI = GetGameInstance())
	{
		if (const UWorld* W = GI->GetWorld())
		{
			if (const APlayerController* PC = W->GetFirstPlayerController())
			{
				if (const APlayerCameraManager* CM = PC->PlayerCameraManager)
				{
					DistToView_m = FVector::Dist(CM->GetCameraLocation(), Pos) * 0.01;   // cm -> m
				}
			}
		}
	}
	return ResolveAcousticLOD(GetActiveAcousticGridCount(), S->MaxConcurrentAcousticGrids, DistToView_m,
		S->AcousticLODNearDistance_m, S->AcousticLODFarDistance_m, S->AcousticLODMinFraction, BaseCellBudget);
}

void UExplosionLabSubsystem::PushPerfSample(const FExplosionPerfSample& Sample)
{
	// Phase 4 Step 6 -- fold in the latest worker-reported voxel step time, so the solver's per-frame
	// sample carries it without the solver needing a reference to the acoustic component.
	FExplosionPerfSample Folded = Sample;
	Folded.VoxelStepMs = LatestVoxelStepMs;
	PerfRing.Push(Folded);
}

FExplosionPerfSample UExplosionLabSubsystem::GetLatestPerfSample() const
{
	return PerfRing.Latest();
}

FExplosionPerfSample UExplosionLabSubsystem::GetAveragePerfSample() const
{
	return PerfRing.Average();
}

void UExplosionLabSubsystem::SetLatestVoxelStepMs(float Ms)
{
	LatestVoxelStepMs = Ms;
}

FExplosionPerfReadout UExplosionLabSubsystem::FormatReadout(const FExplosionPerfSample& Latest,
                                                           const FExplosionPerfSample& Average)
{
	FExplosionPerfReadout Out;
	// Smoothed ms from the windowed average; instantaneous counts from the latest sample.
	Out.SolverMs = FString::Printf(TEXT("%.2f ms"), Average.SolverTickMs);
	Out.VoxelMs  = FString::Printf(TEXT("%.2f ms"), Average.VoxelStepMs);
	Out.Breaks   = FString::Printf(TEXT("%d"), Latest.BreakEvents);
	Out.Active   = FString::Printf(TEXT("%d"), Latest.ActiveExplosions);
	return Out;
}

FExplosionPerfReadout UExplosionLabSubsystem::GetPerfReadout() const
{
	return FormatReadout(GetLatestPerfSample(), GetAveragePerfSample());
}

void UExplosionLabSubsystem::SetBlastTimeDilation(float Dilation)
{
	if (UGameInstance* GI = GetGameInstance())
	{
		UGameplayStatics::SetGlobalTimeDilation(GI, FMath::Max(Dilation, KINDA_SMALL_NUMBER));
	}
}

UExplosionLabSubsystem* UExplosionLabSubsystem::Get(const UObject* WorldContext)
{
	if (!WorldContext || !GEngine)
	{
		return nullptr;
	}
	if (const UWorld* World = GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull))
	{
		if (UGameInstance* GI = World->GetGameInstance())
		{
			return GI->GetSubsystem<UExplosionLabSubsystem>();
		}
	}
	return nullptr;
}
