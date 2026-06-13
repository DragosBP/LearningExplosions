// Phase 5 Step 7a -- GPU plumbing smoke test (compute-shader RHI path).
// Dispatches a trivial compute shader via RDG, reads the result back with FRHIGPUBufferReadback, and
// logs PASS/FAIL by comparing against the exact expected values. This de-risks the GPU/Vulkan path on
// THIS machine before the real FDTD kernels are ported (Step 7b+). Run from the console: "RX.GPUSmokeTest".
// The CPU FAcousticFDTDSolver remains the default + headless oracle; this code never runs under -nullrhi.

#include "CoreMinimal.h"
#include "GlobalShader.h"
#include "ShaderParameterStruct.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "RenderingThread.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"

/** Trivial compute shader: OutputBuffer[i] = InScale * i + InBias. */
class FAcousticGPUSmokeTestCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FAcousticGPUSmokeTestCS);
	SHADER_USE_PARAMETER_STRUCT(FAcousticGPUSmokeTestCS, FGlobalShader);

	static constexpr int32 ThreadGroupSize = 64;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, OutputBuffer)
		SHADER_PARAMETER(uint32, NumElements)
		SHADER_PARAMETER(float, InScale)
		SHADER_PARAMETER(float, InBias)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}
};

IMPLEMENT_GLOBAL_SHADER(FAcousticGPUSmokeTestCS,
	"/Plugin/RealisticExplosions/Private/AcousticGPUSmokeTest.usf", "MainCS", SF_Compute);

namespace UE::RealisticExplosions::GPU
{
	void RunSmokeTest(int32 NumElements, float InScale, float InBias)
	{
		NumElements = FMath::Clamp(NumElements, 1, 1 << 20);

		// Created on the game thread so the poller below can capture it; filled on the render thread.
		TSharedPtr<FRHIGPUBufferReadback, ESPMode::ThreadSafe> Readback =
			MakeShared<FRHIGPUBufferReadback, ESPMode::ThreadSafe>(TEXT("RXGPUSmokeTestReadback"));

		ENQUEUE_RENDER_COMMAND(RXGPUSmokeTest)(
			[NumElements, InScale, InBias, Readback](FRHICommandListImmediate& RHICmdList)
			{
				FRDGBuilder GraphBuilder(RHICmdList);

				const FRDGBufferRef OutputBuffer = GraphBuilder.CreateBuffer(
					FRDGBufferDesc::CreateStructuredDesc(sizeof(float), NumElements),
					TEXT("RXGPUSmokeTest.Output"));

				FAcousticGPUSmokeTestCS::FParameters* Params =
					GraphBuilder.AllocParameters<FAcousticGPUSmokeTestCS::FParameters>();
				Params->OutputBuffer = GraphBuilder.CreateUAV(OutputBuffer);
				Params->NumElements  = static_cast<uint32>(NumElements);
				Params->InScale      = InScale;
				Params->InBias       = InBias;

				TShaderMapRef<FAcousticGPUSmokeTestCS> ComputeShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
				const FIntVector GroupCount = FComputeShaderUtils::GetGroupCount(
					NumElements, FAcousticGPUSmokeTestCS::ThreadGroupSize);
				FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("RXGPUSmokeTest"),
					ComputeShader, Params, GroupCount);

				AddEnqueueCopyPass(GraphBuilder, Readback.Get(), OutputBuffer,
					static_cast<uint32>(NumElements) * sizeof(float));

				GraphBuilder.Execute();
			});

		// Poll readiness on the game thread (IsReady is safe there); but FRHIGPUBufferReadback::Lock must
		// run on the RENDER thread, so do the Lock/verify/log inside a render command once it's ready.
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Readback, NumElements, InScale, InBias](float) -> bool
			{
				if (!Readback->IsReady())
				{
					return true;   // not done yet -> keep polling next frame
				}
				ENQUEUE_RENDER_COMMAND(RXGPUSmokeTestReadbackLock)(
					[Readback, NumElements, InScale, InBias](FRHICommandListImmediate&)
					{
						const float* Data = static_cast<const float*>(Readback->Lock(NumElements * sizeof(float)));
						if (!Data)
						{
							UE_LOG(LogTemp, Error, TEXT("RX GPU smoke test: readback Lock returned null."));
							return;
						}
						double MaxErr = 0.0;
						for (int32 i = 0; i < NumElements; ++i)
						{
							const double Expected = static_cast<double>(InScale) * i + InBias;
							MaxErr = FMath::Max(MaxErr, FMath::Abs(static_cast<double>(Data[i]) - Expected));
						}
						const float First = Data[0];
						const float Last  = Data[NumElements - 1];
						Readback->Unlock();

						const bool bPass = MaxErr < 1e-3;
						UE_LOG(LogTemp, Display,
							TEXT("RX GPU smoke test %s: N=%d, scale=%.2f bias=%.2f -> [0]=%.2f [N-1]=%.2f (expected %.2f), maxErr=%.2g"),
							bPass ? TEXT("PASS") : TEXT("FAIL"), NumElements, InScale, InBias,
							First, Last, static_cast<double>(InScale) * (NumElements - 1) + InBias, MaxErr);
					});
				return false;   // done -> unregister the ticker
			}));
	}
}

static FAutoConsoleCommand GRXGPUSmokeTestCmd(
	TEXT("RX.GPUSmokeTest"),
	TEXT("Phase 5 Step 7a: dispatch a trivial GPU compute shader + read it back; logs PASS/FAIL. "
	     "Optional arg: element count (default 256)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		int32 N = 256;
		if (Args.Num() > 0)
		{
			N = FCString::Atoi(*Args[0]);
		}
		UE::RealisticExplosions::GPU::RunSmokeTest(N, 2.0f, 1.0f);
	}));
