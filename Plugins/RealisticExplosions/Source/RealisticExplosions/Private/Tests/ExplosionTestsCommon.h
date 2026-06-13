#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "ExplosionMathLibrary.h"
#include "ExplosionProfile.h"
#include "ExplosionSolverComponent.h"
#include "ExplosionAcousticSolverComponent.h"
#include "ExplosionTypes.h"
#include "Voxel/ExplosionVoxelGrid.h"
#include "Voxel/AcousticFDTDSolver.h"
#include "Voxel/VoxelizeScene.h"
#include "Voxel/BlastFDTDDriver.h"
#include "Voxel/FieldSampling.h"
#include "ExplosionLabDeveloperSettings.h"
#include "ExplosionLabSubsystem.h"
#include "ExplosionProfileInspectorModel.h"

// Shared automation flags for the RealisticExplosions test suite: run in the editor and via the commandline
// ("Automation RunTests RealisticExplosions"); EngineFilter places them in the Session Frontend "Engine"
// category. The anonymous namespace gives each including translation unit its own internal copy.
namespace
{
	constexpr EAutomationTestFlags RX_TEST_FLAGS =
		EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::EngineFilter;
}

using namespace UE::RealisticExplosions::Atmosphere;

#endif // WITH_DEV_AUTOMATION_TESTS
