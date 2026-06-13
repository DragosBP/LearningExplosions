// Fill out your copyright notice in the Description page of Project Settings.


#include "ExplosionEpicenter.h"

#include "ExplosionProfile.h"
#include "ExplosionSolverComponent.h"
#include "ExplosionAcousticSolverComponent.h"
#include "ExplosionLabDeveloperSettings.h"   // Phase 4 Step 3: project-wide DefaultProfile fallback
#include "ExplosionLabSubsystem.h"           // Phase 4 Step 4: register the active explosion
#include "Engine/Engine.h"            // GEngine (on-screen diagnostic messages)
#include "Engine/World.h"
#include "CollisionQueryParams.h"

AExplosionEpicenter::AExplosionEpicenter()
{
	// Actor itself doesn't need to tick -- the solver subobject does.
	PrimaryActorTick.bCanEverTick = false;

	Solver = CreateDefaultSubobject<UExplosionSolverComponent>(TEXT("Solver"));
	SetRootComponent(Solver);

	// Phase 3 -- auto-create the acoustic (voxel FDTD) solver so it is present without the editor
	// "Add Component" dropdown (which crashes on the NVIDIA 595 open driver). UActorComponent -> no
	// scene attachment needed.
	AcousticSolver = CreateDefaultSubobject<UExplosionAcousticSolverComponent>(TEXT("AcousticSolver"));
}

void AExplosionEpicenter::BeginPlay()
{
	Super::BeginPlay();

	if (bDetonateOnBeginPlay)
	{
		Detonate();
	}
}

EBlastGeometry AExplosionEpicenter::DetectBurstGeometry() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return EBlastGeometry::FreeAir;
	}

	// Ray-cast straight down up to 5 m of search distance. UE world units are cm.
	constexpr double SearchDistance_cm = 500.0;

	FHitResult Hit;
	const FVector Start = GetActorLocation();
	const FVector End   = Start - FVector(0.0, 0.0, SearchDistance_cm);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(BurstGeometryTrace), /*bTraceComplex=*/ false, this);

	if (World->LineTraceSingleByChannel(Hit, Start, End, ECC_WorldStatic, Params))
	{
		const double HOB_m = (Start.Z - Hit.ImpactPoint.Z) * 0.01;  // cm -> m
		if (HOB_m <= SurfaceBurstHeightThreshold_m)
		{
			return EBlastGeometry::Surface;
		}
	}
	return EBlastGeometry::FreeAir;
}

void AExplosionEpicenter::Detonate()
{
	// Phase 4 Step 3 -- fall back to the project-wide DefaultProfile if this epicenter has none, so a
	// freshly-placed epicenter still detonates. Resolved BEFORE the solvers run, so both see one profile.
	if (!Profile)
	{
		Profile = UExplosionLabDeveloperSettings::Get()->DefaultProfile.LoadSynchronous();
		if (Profile)
		{
			UE_LOG(LogTemp, Log,
				TEXT("AExplosionEpicenter: no Profile set -> using project DefaultProfile '%s'."),
				*Profile->GetName());
		}
	}

	if (!Solver || !Profile)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("AExplosionEpicenter::Detonate called with %s -- ignoring."),
			!Solver ? TEXT("no Solver") : TEXT("no Profile (and no project DefaultProfile)"));
		return;
	}

	// Phase 4 Step 4 -- register as an active explosion with the Lab subsystem (unregistered by the
	// solver when its blast window ends). Drives the runtime registry + perf/inspector tooling.
	if (UExplosionLabSubsystem* Lab = UExplosionLabSubsystem::Get(this))
	{
		Lab->RegisterExplosion(this);
	}

	// Phase 4 Step 2 -- single source of truth for the active-blast window: drive BOTH paths from the
	// epicenter's BlastDuration_s so the analytical dispatch window and the acoustic FDTD can't desync.
	Solver->MaxBlastDuration_s = BlastDuration_s;
	const EBlastGeometry BurstGeometry = DetectBurstGeometry();
	Solver->Detonate(Profile, GetActorLocation(), BurstGeometry);

	// Phase 3 Step 7b -- start the voxel acoustic field WITH the detonation so its geometry-aware
	// forces + damage are synced to the blast (StartSolverWorker no-ops if the solver is disabled).
	if (AcousticSolver)
	{
		AcousticSolver->BlastDuration_s = BlastDuration_s;
		// Phase 5 -- hand the burst geometry over so the in-grid analytical throw magnitude matches Path B.
		AcousticSolver->SetBurstGeometry(BurstGeometry);
		AcousticSolver->StartSolverWorker(GetActorLocation());
	}
}

