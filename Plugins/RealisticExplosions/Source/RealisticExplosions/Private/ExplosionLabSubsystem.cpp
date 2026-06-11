#include "ExplosionLabSubsystem.h"

#include "ExplosionEpicenter.h"
#include "Engine/GameInstance.h"
#include "Engine/Engine.h"        // GetWorldFromContextObject
#include "Engine/World.h"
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
