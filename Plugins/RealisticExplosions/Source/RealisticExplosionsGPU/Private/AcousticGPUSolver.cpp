// Phase 5 Step 7b/7c/7d -- GPU acoustic FDTD leapfrog dispatch (compute-shader RHI path).
// Six compute kernels (velocity, pressure(+nonlinear), soft-source ellipsoid, Mur ABC, impulse-accum,
// peak+probe) mirror the CPU FAcousticFDTDSolver/AdvanceBlast exactly. AddFDTDStep() is the ONE per-step
// pass sequence, shared by the blocking DispatchBlastFull (parity harnesses) and the streaming
// FAcousticGPUJob (7d-2: persistent cross-frame buffers, advanced K steps/frame, non-blocking readback).

#include "AcousticGPUSolver.h"

#include "GlobalShader.h"
#include "ShaderParameterStruct.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "RenderingThread.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/PlatformProcess.h"

namespace
{
	constexpr int32 RX_FDTD_THREADGROUP = 64;
}

#define RX_FDTD_SHADER_BOILERPLATE(ClassName) \
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters) \
	{ return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5); } \
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, \
		FShaderCompilerEnvironment& OutEnvironment) \
	{ FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment); \
	  OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), RX_FDTD_THREADGROUP); }

class FAcousticStepVelocityCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FAcousticStepVelocityCS);
	SHADER_USE_PARAMETER_STRUCT(FAcousticStepVelocityCS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Pressure)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Vx)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Vy)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Vz)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Solid)
		SHADER_PARAMETER(uint32, Nx)
		SHADER_PARAMETER(uint32, Ny)
		SHADER_PARAMETER(uint32, Nz)
		SHADER_PARAMETER(uint32, NumCells)
		SHADER_PARAMETER(uint32, b3D)
		SHADER_PARAMETER(float, VelCoef)
	END_SHADER_PARAMETER_STRUCT()
	RX_FDTD_SHADER_BOILERPLATE(FAcousticStepVelocityCS)
};

class FAcousticStepPressureCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FAcousticStepPressureCS);
	SHADER_USE_PARAMETER_STRUCT(FAcousticStepPressureCS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Pressure)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Vx)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Vy)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Vz)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Solid)
		SHADER_PARAMETER(uint32, Nx)
		SHADER_PARAMETER(uint32, Ny)
		SHADER_PARAMETER(uint32, Nz)
		SHADER_PARAMETER(uint32, NumCells)
		SHADER_PARAMETER(uint32, b3D)
		SHADER_PARAMETER(float, PreCoef)
		SHADER_PARAMETER(uint32, bNonlinear)
		SHADER_PARAMETER(float, NonlinearStrength)
		SHADER_PARAMETER(float, NonlinearClamp)
		SHADER_PARAMETER(float, AmbientPa)
	END_SHADER_PARAMETER_STRUCT()
	RX_FDTD_SHADER_BOILERPLATE(FAcousticStepPressureCS)
};

class FAcousticSourceInjectCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FAcousticSourceInjectCS);
	SHADER_USE_PARAMETER_STRUCT(FAcousticSourceInjectCS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Pressure)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Solid)
		SHADER_PARAMETER(uint32, Nx)
		SHADER_PARAMETER(uint32, Ny)
		SHADER_PARAMETER(uint32, Nz)
		SHADER_PARAMETER(uint32, NumCells)
		SHADER_PARAMETER(int32, CellX)
		SHADER_PARAMETER(int32, CellY)
		SHADER_PARAMETER(int32, CellZ)
		SHADER_PARAMETER(int32, SrcRadius)
		SHADER_PARAMETER(float, TwoPar2)
		SHADER_PARAMETER(float, TwoPerp2)
		SHADER_PARAMETER(float, AxisX)
		SHADER_PARAMETER(float, AxisY)
		SHADER_PARAMETER(float, AxisZ)
		SHADER_PARAMETER(uint32, bHasAxis)
		SHADER_PARAMETER(float, Amp)
	END_SHADER_PARAMETER_STRUCT()
	RX_FDTD_SHADER_BOILERPLATE(FAcousticSourceInjectCS)
};

class FAcousticMurABCCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FAcousticMurABCCS);
	SHADER_USE_PARAMETER_STRUCT(FAcousticMurABCCS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Pressure)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, PrevPressure)
		SHADER_PARAMETER(uint32, Nx)
		SHADER_PARAMETER(uint32, Ny)
		SHADER_PARAMETER(uint32, Nz)
		SHADER_PARAMETER(uint32, NumCells)
		SHADER_PARAMETER(float, MurK)
		SHADER_PARAMETER(uint32, MurAxis)
	END_SHADER_PARAMETER_STRUCT()
	RX_FDTD_SHADER_BOILERPLATE(FAcousticMurABCCS)
};

class FAcousticImpulseAccumCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FAcousticImpulseAccumCS);
	SHADER_USE_PARAMETER_STRUCT(FAcousticImpulseAccumCS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Pressure)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Vx)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Vy)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Vz)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Solid)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, ImpulseX)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, ImpulseY)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, ImpulseZ)
		SHADER_PARAMETER(uint32, Nx)
		SHADER_PARAMETER(uint32, Ny)
		SHADER_PARAMETER(uint32, Nz)
		SHADER_PARAMETER(uint32, NumCells)
		SHADER_PARAMETER(float, DragScale)
		SHADER_PARAMETER(float, DiffScale)
	END_SHADER_PARAMETER_STRUCT()
	RX_FDTD_SHADER_BOILERPLATE(FAcousticImpulseAccumCS)
};

class FAcousticPeakProbeCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FAcousticPeakProbeCS);
	SHADER_USE_PARAMETER_STRUCT(FAcousticPeakProbeCS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Pressure)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, PeakField)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, ProbeOut)
		SHADER_PARAMETER(uint32, NumCells)
		SHADER_PARAMETER(int32, ProbeIdx)
		SHADER_PARAMETER(uint32, StepIndex)
	END_SHADER_PARAMETER_STRUCT()
	RX_FDTD_SHADER_BOILERPLATE(FAcousticPeakProbeCS)
};

IMPLEMENT_GLOBAL_SHADER(FAcousticStepVelocityCS, "/Plugin/RealisticExplosions/Private/AcousticFDTD.usf", "MainVelocityCS",     SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FAcousticStepPressureCS, "/Plugin/RealisticExplosions/Private/AcousticFDTD.usf", "MainPressureCS",     SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FAcousticSourceInjectCS, "/Plugin/RealisticExplosions/Private/AcousticFDTD.usf", "MainSourceCS",       SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FAcousticMurABCCS,       "/Plugin/RealisticExplosions/Private/AcousticFDTD.usf", "MainMurCS",          SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FAcousticImpulseAccumCS, "/Plugin/RealisticExplosions/Private/AcousticFDTD.usf", "MainImpulseAccumCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FAcousticPeakProbeCS,    "/Plugin/RealisticExplosions/Private/AcousticFDTD.usf", "MainPeakProbeCS",    SF_Compute);

namespace UE::RealisticExplosions::GPU
{
	struct FPreparedGPUSource
	{
		int32  CellX, CellY, CellZ, Radius;
		float  TwoPar2, TwoPerp2, AxX, AxY, AxZ;
		uint32 bHasAxis;
	};

	// CPU-side derive of the per-source ellipsoid params (mirrors AddSoftSourceEllipsoid's clamps + radius).
	static void PrepareSources(TConstArrayView<FAcousticGPUSourceSpec> Sources, TArray<FPreparedGPUSource>& Out)
	{
		Out.Reserve(Sources.Num());
		for (const FAcousticGPUSourceSpec& S : Sources)
		{
			const double SigPar  = FMath::Max(static_cast<double>(S.SigPar), 0.25);
			const double SigPerp = FMath::Max(static_cast<double>(S.SigPerp), 0.25);
			FVector Axis(S.AxisX, S.AxisY, S.AxisZ);
			const bool bHasAxis = Axis.Normalize();
			FPreparedGPUSource Pr;
			Pr.CellX = S.CellX; Pr.CellY = S.CellY; Pr.CellZ = S.CellZ;
			Pr.Radius = FMath::Max(1, FMath::CeilToInt(3.0 * FMath::Max(SigPar, SigPerp)));
			Pr.TwoPar2  = static_cast<float>(2.0 * SigPar * SigPar);
			Pr.TwoPerp2 = static_cast<float>(2.0 * SigPerp * SigPerp);
			Pr.AxX = static_cast<float>(Axis.X); Pr.AxY = static_cast<float>(Axis.Y); Pr.AxZ = static_cast<float>(Axis.Z);
			Pr.bHasAxis = bHasAxis ? 1u : 0u;
			Out.Add(Pr);
		}
	}

	// Shared per-step pass context (UAV/SRV refs valid for THIS graph + the resolved shaders + config).
	struct FFDTDStepContext
	{
		FFDTDStepContext()
			: VelCS(GetGlobalShaderMap(GMaxRHIFeatureLevel)), PreCS(GetGlobalShaderMap(GMaxRHIFeatureLevel))
			, SrcCS(GetGlobalShaderMap(GMaxRHIFeatureLevel)), MurCS(GetGlobalShaderMap(GMaxRHIFeatureLevel))
			, ImpCS(GetGlobalShaderMap(GMaxRHIFeatureLevel)), PkCS(GetGlobalShaderMap(GMaxRHIFeatureLevel))
		{}

		FRDGBufferRef PressureBuf = nullptr, PrevPBuf = nullptr;
		FRDGBufferUAVRef PressureUAV = nullptr, VxUAV = nullptr, VyUAV = nullptr, VzUAV = nullptr;
		FRDGBufferUAVRef ImpXUAV = nullptr, ImpYUAV = nullptr, ImpZUAV = nullptr, PeakUAV = nullptr, ProbeUAV = nullptr;
		FRDGBufferSRVRef SolidSRV = nullptr, PrevPSRV = nullptr;
		FAcousticGPUBlastParams BP;
		uint32 Num = 0, b3D = 0; int32 NumSources = 0;
		bool bRunImpulse = false, bRunPeakProbe = false; int32 ProbeIdx = -1;
		float DragScale = 0.0f, DiffScale = 0.0f;
		const TArray<FPreparedGPUSource>* Prep = nullptr;
		const TArray<float>* Amps = nullptr;
		FIntVector CellGroups = FIntVector(1, 1, 1);

		TShaderMapRef<FAcousticStepVelocityCS> VelCS;
		TShaderMapRef<FAcousticStepPressureCS> PreCS;
		TShaderMapRef<FAcousticSourceInjectCS> SrcCS;
		TShaderMapRef<FAcousticMurABCCS>       MurCS;
		TShaderMapRef<FAcousticImpulseAccumCS> ImpCS;
		TShaderMapRef<FAcousticPeakProbeCS>    PkCS;
	};

	// One FDTD step (inject -> velocity -> [copy P->PrevP] -> pressure(+nl) -> [Mur X/Y/Z] -> [impulse] ->
	// [peak+probe]). Identical for the blocking + streaming paths -> the self-check is meaningful.
	static void AddFDTDStep(FRDGBuilder& GraphBuilder, const FFDTDStepContext& C, int32 Step)
	{
		for (int32 s = 0; s < C.NumSources; ++s)
		{
			const float Amp = (*C.Amps)[Step * C.NumSources + s];
			if (Amp == 0.0f) { continue; }
			const FPreparedGPUSource& Pr = (*C.Prep)[s];
			const int32 Span = 2 * Pr.Radius + 1;
			FAcousticSourceInjectCS::FParameters* SP = GraphBuilder.AllocParameters<FAcousticSourceInjectCS::FParameters>();
			SP->Pressure = C.PressureUAV; SP->Solid = C.SolidSRV;
			SP->Nx = C.BP.Nx; SP->Ny = C.BP.Ny; SP->Nz = C.BP.Nz; SP->NumCells = C.Num;
			SP->CellX = Pr.CellX; SP->CellY = Pr.CellY; SP->CellZ = Pr.CellZ; SP->SrcRadius = Pr.Radius;
			SP->TwoPar2 = Pr.TwoPar2; SP->TwoPerp2 = Pr.TwoPerp2;
			SP->AxisX = Pr.AxX; SP->AxisY = Pr.AxY; SP->AxisZ = Pr.AxZ; SP->bHasAxis = Pr.bHasAxis; SP->Amp = Amp;
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("RX.SourceInject"), C.SrcCS, SP,
				FComputeShaderUtils::GetGroupCount(Span * Span * Span, RX_FDTD_THREADGROUP));
		}

		{
			FAcousticStepVelocityCS::FParameters* VP = GraphBuilder.AllocParameters<FAcousticStepVelocityCS::FParameters>();
			VP->Pressure = C.PressureUAV; VP->Vx = C.VxUAV; VP->Vy = C.VyUAV; VP->Vz = C.VzUAV; VP->Solid = C.SolidSRV;
			VP->Nx = C.BP.Nx; VP->Ny = C.BP.Ny; VP->Nz = C.BP.Nz; VP->NumCells = C.Num; VP->b3D = C.b3D; VP->VelCoef = C.BP.VelCoef;
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("RX.StepVelocity"), C.VelCS, VP, C.CellGroups);
		}

		if (C.BP.bAbsorbing) { AddCopyBufferPass(GraphBuilder, C.PrevPBuf, C.PressureBuf); }

		{
			FAcousticStepPressureCS::FParameters* PP = GraphBuilder.AllocParameters<FAcousticStepPressureCS::FParameters>();
			PP->Pressure = C.PressureUAV; PP->Vx = C.VxUAV; PP->Vy = C.VyUAV; PP->Vz = C.VzUAV; PP->Solid = C.SolidSRV;
			PP->Nx = C.BP.Nx; PP->Ny = C.BP.Ny; PP->Nz = C.BP.Nz; PP->NumCells = C.Num; PP->b3D = C.b3D; PP->PreCoef = C.BP.PreCoef;
			PP->bNonlinear = C.BP.bNonlinear ? 1u : 0u; PP->NonlinearStrength = C.BP.NonlinearStrength;
			PP->NonlinearClamp = C.BP.NonlinearClamp; PP->AmbientPa = C.BP.AmbientPa;
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("RX.StepPressure"), C.PreCS, PP, C.CellGroups);
		}

		if (C.BP.bAbsorbing)
		{
			const int32 NumAxes = (C.BP.Nz > 1) ? 3 : 2;
			for (int32 Axis = 0; Axis < NumAxes; ++Axis)
			{
				FAcousticMurABCCS::FParameters* MP = GraphBuilder.AllocParameters<FAcousticMurABCCS::FParameters>();
				MP->Pressure = C.PressureUAV; MP->PrevPressure = C.PrevPSRV;
				MP->Nx = C.BP.Nx; MP->Ny = C.BP.Ny; MP->Nz = C.BP.Nz; MP->NumCells = C.Num;
				MP->MurK = C.BP.MurK; MP->MurAxis = static_cast<uint32>(Axis);
				FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("RX.MurABC"), C.MurCS, MP, C.CellGroups);
			}
		}

		if (C.bRunImpulse)
		{
			FAcousticImpulseAccumCS::FParameters* IP = GraphBuilder.AllocParameters<FAcousticImpulseAccumCS::FParameters>();
			IP->Pressure = C.PressureUAV; IP->Vx = C.VxUAV; IP->Vy = C.VyUAV; IP->Vz = C.VzUAV; IP->Solid = C.SolidSRV;
			IP->ImpulseX = C.ImpXUAV; IP->ImpulseY = C.ImpYUAV; IP->ImpulseZ = C.ImpZUAV;
			IP->Nx = C.BP.Nx; IP->Ny = C.BP.Ny; IP->Nz = C.BP.Nz; IP->NumCells = C.Num;
			IP->DragScale = C.DragScale; IP->DiffScale = C.DiffScale;
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("RX.ImpulseAccum"), C.ImpCS, IP, C.CellGroups);
		}
		if (C.bRunPeakProbe)
		{
			FAcousticPeakProbeCS::FParameters* KP = GraphBuilder.AllocParameters<FAcousticPeakProbeCS::FParameters>();
			KP->Pressure = C.PressureUAV; KP->PeakField = C.PeakUAV; KP->ProbeOut = C.ProbeUAV;
			KP->NumCells = C.Num; KP->ProbeIdx = C.ProbeIdx; KP->StepIndex = static_cast<uint32>(Step);
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("RX.PeakProbe"), C.PkCS, KP, C.CellGroups);
		}
	}

	bool DispatchBlastFull(const FAcousticGPUBlastParams& Params, TConstArrayView<uint8> Solid,
		TConstArrayView<float> InitialPressure, TConstArrayView<FAcousticGPUSourceSpec> Sources,
		TConstArrayView<float> Amplitudes, bool bAccumulateImpulse, float DragScale, float DiffScale,
		int32 ProbeIdx, FAcousticGPUBlastOutputs& Out)
	{
		const int64 N64 = static_cast<int64>(Params.Nx) * Params.Ny * Params.Nz;
		if (N64 <= 0 || Solid.Num() != N64 || InitialPressure.Num() != N64) { return false; }
		const int32 Num = static_cast<int32>(N64);
		const int32 NumSources = Sources.Num();
		if (NumSources > 0 && Amplitudes.Num() != static_cast<int64>(Params.NumSteps) * NumSources) { return false; }

		TArray<uint32> Solid32; Solid32.SetNumUninitialized(Num);
		for (int32 i = 0; i < Num; ++i) { Solid32[i] = Solid[i] ? 1u : 0u; }
		TArray<float> InitP(InitialPressure.GetData(), Num);
		TArray<float> Amps(Amplitudes.GetData(), Amplitudes.Num());
		TArray<FPreparedGPUSource> Prep; PrepareSources(Sources, Prep);

		const bool bRunImpulse = bAccumulateImpulse;
		const bool bWantProbe  = (ProbeIdx >= 0);
		const bool bRunPeakProbe = bRunImpulse || bWantProbe;
		const int32 NumSteps = static_cast<int32>(Params.NumSteps);

		Out.Pressure.SetNumUninitialized(Num);
		if (bRunImpulse)   { Out.Impulse.SetNumUninitialized(Num); }
		if (bRunPeakProbe) { Out.Peak.SetNumUninitialized(Num); }
		if (bWantProbe)    { Out.Probe.SetNumUninitialized(FMath::Max(1, NumSteps)); }
		FAcousticGPUBlastOutputs* OutPtr = &Out;
		bool bOk = false;

		const FAcousticGPUBlastParams BP = Params;
		const float DragScaleV = DragScale, DiffScaleV = DiffScale; const int32 ProbeIdxV = ProbeIdx;

		ENQUEUE_RENDER_COMMAND(RXGPUBlastFull)(
			[BP, Num, NumSources, NumSteps, bRunImpulse, bRunPeakProbe, bWantProbe, DragScaleV, DiffScaleV, ProbeIdxV,
			 Solid32 = MoveTemp(Solid32), InitP = MoveTemp(InitP), Amps = MoveTemp(Amps), Prep = MoveTemp(Prep),
			 OutPtr, &bOk](FRHICommandListImmediate& RHICmdList)
			{
				FRDGBuilder GraphBuilder(RHICmdList);
				const uint32 Bytes = static_cast<uint32>(Num) * sizeof(float);

				FFDTDStepContext C;
				C.BP = BP; C.Num = static_cast<uint32>(Num); C.b3D = (BP.Nz > 1) ? 1u : 0u; C.NumSources = NumSources;
				C.bRunImpulse = bRunImpulse; C.bRunPeakProbe = bRunPeakProbe; C.ProbeIdx = bWantProbe ? ProbeIdxV : -1;
				C.DragScale = DragScaleV; C.DiffScale = DiffScaleV; C.Prep = &Prep; C.Amps = &Amps;
				C.CellGroups = FComputeShaderUtils::GetGroupCount(Num, RX_FDTD_THREADGROUP);

				C.PressureBuf = CreateStructuredBuffer(GraphBuilder, TEXT("RX.FDTD.Pressure"), sizeof(float), Num, InitP.GetData(), Bytes);
				FRDGBufferRef SolidBuf = CreateStructuredBuffer(GraphBuilder, TEXT("RX.FDTD.Solid"), sizeof(uint32), Num, Solid32.GetData(), static_cast<uint32>(Num) * sizeof(uint32));
				FRDGBufferRef VxBuf = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), Num), TEXT("RX.FDTD.Vx"));
				FRDGBufferRef VyBuf = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), Num), TEXT("RX.FDTD.Vy"));
				FRDGBufferRef VzBuf = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), Num), TEXT("RX.FDTD.Vz"));
				C.PrevPBuf = BP.bAbsorbing ? GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), Num), TEXT("RX.FDTD.PrevP")) : nullptr;

				C.PressureUAV = GraphBuilder.CreateUAV(C.PressureBuf);
				C.VxUAV = GraphBuilder.CreateUAV(VxBuf); C.VyUAV = GraphBuilder.CreateUAV(VyBuf); C.VzUAV = GraphBuilder.CreateUAV(VzBuf);
				C.SolidSRV = GraphBuilder.CreateSRV(SolidBuf);
				C.PrevPSRV = C.PrevPBuf ? GraphBuilder.CreateSRV(C.PrevPBuf) : nullptr;
				AddClearUAVPass(GraphBuilder, C.VxUAV, 0u); AddClearUAVPass(GraphBuilder, C.VyUAV, 0u); AddClearUAVPass(GraphBuilder, C.VzUAV, 0u);

				FRDGBufferRef ImpXBuf = nullptr, ImpYBuf = nullptr, ImpZBuf = nullptr, PeakBuf = nullptr, ProbeBuf = nullptr;
				if (bRunImpulse)
				{
					ImpXBuf = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), Num), TEXT("RX.FDTD.ImpX"));
					ImpYBuf = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), Num), TEXT("RX.FDTD.ImpY"));
					ImpZBuf = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), Num), TEXT("RX.FDTD.ImpZ"));
					C.ImpXUAV = GraphBuilder.CreateUAV(ImpXBuf); C.ImpYUAV = GraphBuilder.CreateUAV(ImpYBuf); C.ImpZUAV = GraphBuilder.CreateUAV(ImpZBuf);
					AddClearUAVPass(GraphBuilder, C.ImpXUAV, 0u); AddClearUAVPass(GraphBuilder, C.ImpYUAV, 0u); AddClearUAVPass(GraphBuilder, C.ImpZUAV, 0u);
				}
				if (bRunPeakProbe)
				{
					PeakBuf  = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), Num), TEXT("RX.FDTD.Peak"));
					ProbeBuf = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), FMath::Max(1, NumSteps)), TEXT("RX.FDTD.Probe"));
					C.PeakUAV = GraphBuilder.CreateUAV(PeakBuf); C.ProbeUAV = GraphBuilder.CreateUAV(ProbeBuf);
					AddClearUAVPass(GraphBuilder, C.PeakUAV, 0u); AddClearUAVPass(GraphBuilder, C.ProbeUAV, 0u);
				}

				for (int32 Step = 0; Step < NumSteps; ++Step) { AddFDTDStep(GraphBuilder, C, Step); }

				FRHIGPUBufferReadback RBPressure(TEXT("RX.RB.Pressure"));
				AddEnqueueCopyPass(GraphBuilder, &RBPressure, C.PressureBuf, Bytes);
				FRHIGPUBufferReadback RBImpX(TEXT("RX.RB.ImpX")), RBImpY(TEXT("RX.RB.ImpY")), RBImpZ(TEXT("RX.RB.ImpZ"));
				FRHIGPUBufferReadback RBPeak(TEXT("RX.RB.Peak")), RBProbe(TEXT("RX.RB.Probe"));
				if (bRunImpulse) { AddEnqueueCopyPass(GraphBuilder, &RBImpX, ImpXBuf, Bytes); AddEnqueueCopyPass(GraphBuilder, &RBImpY, ImpYBuf, Bytes); AddEnqueueCopyPass(GraphBuilder, &RBImpZ, ImpZBuf, Bytes); }
				if (bRunPeakProbe) { AddEnqueueCopyPass(GraphBuilder, &RBPeak, PeakBuf, Bytes); }
				if (bWantProbe)    { AddEnqueueCopyPass(GraphBuilder, &RBProbe, ProbeBuf, static_cast<uint32>(FMath::Max(1, NumSteps)) * sizeof(float)); }

				GraphBuilder.Execute();
				RHICmdList.BlockUntilGPUIdle();

				auto LockFloats = [](FRHIGPUBufferReadback& RB, float* Dst, int32 Count) -> bool
				{
					const float* Data = static_cast<const float*>(RB.Lock(Count * sizeof(float)));
					if (!Data) { return false; }
					FMemory::Memcpy(Dst, Data, Count * sizeof(float)); RB.Unlock(); return true;
				};

				bool bAll = RBPressure.IsReady() && LockFloats(RBPressure, OutPtr->Pressure.GetData(), Num);
				if (bAll && bRunImpulse)
				{
					TArray<float> Ix, Iy, Iz; Ix.SetNumUninitialized(Num); Iy.SetNumUninitialized(Num); Iz.SetNumUninitialized(Num);
					bAll = RBImpX.IsReady() && RBImpY.IsReady() && RBImpZ.IsReady()
						&& LockFloats(RBImpX, Ix.GetData(), Num) && LockFloats(RBImpY, Iy.GetData(), Num) && LockFloats(RBImpZ, Iz.GetData(), Num);
					if (bAll) { for (int32 i = 0; i < Num; ++i) { OutPtr->Impulse[i] = FVector3f(Ix[i], Iy[i], Iz[i]); } }
				}
				if (bAll && bRunPeakProbe) { bAll = RBPeak.IsReady() && LockFloats(RBPeak, OutPtr->Peak.GetData(), Num); }
				if (bAll && bWantProbe)    { bAll = RBProbe.IsReady() && LockFloats(RBProbe, OutPtr->Probe.GetData(), FMath::Max(1, NumSteps)); }
				bOk = bAll;
			});

		FlushRenderingCommands();
		return bOk;
	}

	bool DispatchBlastBlocking(const FAcousticGPUBlastParams& Params, TConstArrayView<uint8> Solid,
		TConstArrayView<float> InitialPressure, TConstArrayView<FAcousticGPUSourceSpec> Sources,
		TConstArrayView<float> Amplitudes, TArray<float>& OutPressure)
	{
		FAcousticGPUBlastOutputs Out;
		if (!DispatchBlastFull(Params, Solid, InitialPressure, Sources, Amplitudes, false, 0.0f, 0.0f, -1, Out)) { return false; }
		OutPressure = MoveTemp(Out.Pressure);
		return true;
	}

	bool DispatchLeapfrogBlocking(const FAcousticGPULeapfrogParams& Params, TConstArrayView<uint8> Solid,
		TConstArrayView<float> InitialPressure, TArray<float>& OutPressure)
	{
		FAcousticGPUBlastParams BP;
		BP.Nx = Params.Nx; BP.Ny = Params.Ny; BP.Nz = Params.Nz; BP.NumSteps = Params.NumSteps;
		BP.VelCoef = Params.VelCoef; BP.PreCoef = Params.PreCoef; BP.bAbsorbing = false; BP.bNonlinear = false;
		return DispatchBlastBlocking(BP, Solid, InitialPressure, TConstArrayView<FAcousticGPUSourceSpec>(), TConstArrayView<float>(), OutPressure);
	}

	// ===== 7d-2: streaming job (persistent cross-frame buffers, advanced K steps/frame) =====

	class FAcousticGPUJob
	{
	public:
		// Config (set on the game thread in BeginBlastJob).
		FAcousticGPUBlastParams BP;
		int32 Num = 0, NumSteps = 0, NumSources = 0;
		bool bAccumImpulse = false, bWantProbe = false, bRunPeakProbe = false;
		float DragScale = 0.0f, DiffScale = 0.0f; int32 ProbeIdx = -1;
		TArray<uint32> Solid32;
		TArray<float> Amps;
		TArray<FPreparedGPUSource> Prep;

		// Render-thread-only state.
		int32 StepsDone = 0;
		bool bInit = false, bFinishCopied = false;
		TRefCountPtr<FRDGPooledBuffer> PoolPressure, PoolVx, PoolVy, PoolVz, PoolSolid, PoolPrevP, PoolImpX, PoolImpY, PoolImpZ, PoolPeak, PoolProbe;
		TSharedPtr<FRHIGPUBufferReadback> SnapshotRB, ImpXRB, ImpYRB, ImpZRB, PeakRB, ProbeRB;

		// Published outputs (render writes under Lock; game reads under Lock).
		FCriticalSection Lock;
		TArray<float> CachedSnapshot, CachedPeak, CachedProbe;
		TArray<FVector3f> CachedImpulse;
		bool bResolved = false;
	};

	TSharedPtr<FAcousticGPUJob> BeginBlastJob(const FAcousticGPUBlastParams& Params, TConstArrayView<uint8> Solid,
		TConstArrayView<FAcousticGPUSourceSpec> Sources, TConstArrayView<float> Amplitudes,
		bool bAccumulateImpulse, float DragScale, float DiffScale, int32 ProbeIdx)
	{
		const int64 N64 = static_cast<int64>(Params.Nx) * Params.Ny * Params.Nz;
		if (N64 <= 0 || Solid.Num() != N64) { return nullptr; }
		const int32 NumSources = Sources.Num();
		if (NumSources > 0 && Amplitudes.Num() != static_cast<int64>(Params.NumSteps) * NumSources) { return nullptr; }

		TSharedPtr<FAcousticGPUJob> Job = MakeShared<FAcousticGPUJob>();
		Job->BP = Params; Job->Num = static_cast<int32>(N64); Job->NumSteps = static_cast<int32>(Params.NumSteps);
		Job->NumSources = NumSources; Job->bAccumImpulse = bAccumulateImpulse; Job->bWantProbe = (ProbeIdx >= 0);
		Job->bRunPeakProbe = Job->bAccumImpulse || Job->bWantProbe;
		Job->DragScale = DragScale; Job->DiffScale = DiffScale; Job->ProbeIdx = ProbeIdx;
		Job->Solid32.SetNumUninitialized(Job->Num);
		for (int32 i = 0; i < Job->Num; ++i) { Job->Solid32[i] = Solid[i] ? 1u : 0u; }
		Job->Amps = TArray<float>(Amplitudes.GetData(), Amplitudes.Num());
		PrepareSources(Sources, Job->Prep);
		Job->SnapshotRB = MakeShared<FRHIGPUBufferReadback>(TEXT("RX.Job.Snapshot"));
		if (Job->bAccumImpulse)
		{
			Job->ImpXRB = MakeShared<FRHIGPUBufferReadback>(TEXT("RX.Job.ImpX"));
			Job->ImpYRB = MakeShared<FRHIGPUBufferReadback>(TEXT("RX.Job.ImpY"));
			Job->ImpZRB = MakeShared<FRHIGPUBufferReadback>(TEXT("RX.Job.ImpZ"));
		}
		if (Job->bRunPeakProbe) { Job->PeakRB = MakeShared<FRHIGPUBufferReadback>(TEXT("RX.Job.Peak")); }
		if (Job->bWantProbe)    { Job->ProbeRB = MakeShared<FRHIGPUBufferReadback>(TEXT("RX.Job.Probe")); }
		return Job;
	}

	void AdvanceBlastJob(const TSharedPtr<FAcousticGPUJob>& Job, int32 MaxSteps)
	{
		if (!Job.IsValid() || MaxSteps <= 0) { return; }
		ENQUEUE_RENDER_COMMAND(RXGPUJobAdvance)([Job, MaxSteps](FRHICommandListImmediate& RHICmdList)
		{
			if (Job->StepsDone >= Job->NumSteps) { return; }
			FRDGBuilder GraphBuilder(RHICmdList);
			const int32 Num = Job->Num;
			const uint32 Bytes = static_cast<uint32>(Num) * sizeof(float);

			FFDTDStepContext C;
			C.BP = Job->BP; C.Num = static_cast<uint32>(Num); C.b3D = (Job->BP.Nz > 1) ? 1u : 0u; C.NumSources = Job->NumSources;
			C.bRunImpulse = Job->bAccumImpulse; C.bRunPeakProbe = Job->bRunPeakProbe; C.ProbeIdx = Job->bWantProbe ? Job->ProbeIdx : -1;
			C.DragScale = Job->DragScale; C.DiffScale = Job->DiffScale; C.Prep = &Job->Prep; C.Amps = &Job->Amps;
			C.CellGroups = FComputeShaderUtils::GetGroupCount(Num, RX_FDTD_THREADGROUP);

			// Kept for the end-of-blast readback copies (registered/created ONCE per graph).
			FRDGBufferRef ImpXRef = nullptr, ImpYRef = nullptr, ImpZRef = nullptr, PeakRef = nullptr, ProbeRef = nullptr;
			const FRDGBufferDesc CellDesc = FRDGBufferDesc::CreateStructuredDesc(sizeof(float), Num);

			if (!Job->bInit)
			{
				C.PressureBuf = GraphBuilder.CreateBuffer(CellDesc, TEXT("RX.Job.Pressure"));
				FRDGBufferRef SolidBuf = CreateStructuredBuffer(GraphBuilder, TEXT("RX.Job.Solid"), sizeof(uint32), Num, Job->Solid32.GetData(), static_cast<uint32>(Num) * sizeof(uint32));
				FRDGBufferRef VxBuf = GraphBuilder.CreateBuffer(CellDesc, TEXT("RX.Job.Vx"));
				FRDGBufferRef VyBuf = GraphBuilder.CreateBuffer(CellDesc, TEXT("RX.Job.Vy"));
				FRDGBufferRef VzBuf = GraphBuilder.CreateBuffer(CellDesc, TEXT("RX.Job.Vz"));
				C.PressureUAV = GraphBuilder.CreateUAV(C.PressureBuf);
				C.VxUAV = GraphBuilder.CreateUAV(VxBuf); C.VyUAV = GraphBuilder.CreateUAV(VyBuf); C.VzUAV = GraphBuilder.CreateUAV(VzBuf);
				C.SolidSRV = GraphBuilder.CreateSRV(SolidBuf);
				AddClearUAVPass(GraphBuilder, C.PressureUAV, 0u);   // source-driven blast: zero initial field
				AddClearUAVPass(GraphBuilder, C.VxUAV, 0u); AddClearUAVPass(GraphBuilder, C.VyUAV, 0u); AddClearUAVPass(GraphBuilder, C.VzUAV, 0u);
				if (Job->BP.bAbsorbing)
				{
					C.PrevPBuf = GraphBuilder.CreateBuffer(CellDesc, TEXT("RX.Job.PrevP"));
					C.PrevPSRV = GraphBuilder.CreateSRV(C.PrevPBuf);
				}
				if (Job->bAccumImpulse)
				{
					ImpXRef = GraphBuilder.CreateBuffer(CellDesc, TEXT("RX.Job.ImpX"));
					ImpYRef = GraphBuilder.CreateBuffer(CellDesc, TEXT("RX.Job.ImpY"));
					ImpZRef = GraphBuilder.CreateBuffer(CellDesc, TEXT("RX.Job.ImpZ"));
					C.ImpXUAV = GraphBuilder.CreateUAV(ImpXRef); C.ImpYUAV = GraphBuilder.CreateUAV(ImpYRef); C.ImpZUAV = GraphBuilder.CreateUAV(ImpZRef);
					AddClearUAVPass(GraphBuilder, C.ImpXUAV, 0u); AddClearUAVPass(GraphBuilder, C.ImpYUAV, 0u); AddClearUAVPass(GraphBuilder, C.ImpZUAV, 0u);
				}
				if (Job->bRunPeakProbe)
				{
					PeakRef  = GraphBuilder.CreateBuffer(CellDesc, TEXT("RX.Job.Peak"));
					ProbeRef = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), FMath::Max(1, Job->NumSteps)), TEXT("RX.Job.Probe"));
					C.PeakUAV = GraphBuilder.CreateUAV(PeakRef); C.ProbeUAV = GraphBuilder.CreateUAV(ProbeRef);
					AddClearUAVPass(GraphBuilder, C.PeakUAV, 0u); AddClearUAVPass(GraphBuilder, C.ProbeUAV, 0u);
				}
				// Persist all buffers for subsequent advances.
				Job->PoolPressure = GraphBuilder.ConvertToExternalBuffer(C.PressureBuf);
				Job->PoolSolid = GraphBuilder.ConvertToExternalBuffer(SolidBuf);
				Job->PoolVx = GraphBuilder.ConvertToExternalBuffer(VxBuf); Job->PoolVy = GraphBuilder.ConvertToExternalBuffer(VyBuf); Job->PoolVz = GraphBuilder.ConvertToExternalBuffer(VzBuf);
				if (C.PrevPBuf) { Job->PoolPrevP = GraphBuilder.ConvertToExternalBuffer(C.PrevPBuf); }
				if (ImpXRef)    { Job->PoolImpX = GraphBuilder.ConvertToExternalBuffer(ImpXRef); Job->PoolImpY = GraphBuilder.ConvertToExternalBuffer(ImpYRef); Job->PoolImpZ = GraphBuilder.ConvertToExternalBuffer(ImpZRef); }
				if (PeakRef)    { Job->PoolPeak = GraphBuilder.ConvertToExternalBuffer(PeakRef); Job->PoolProbe = GraphBuilder.ConvertToExternalBuffer(ProbeRef); }
				Job->bInit = true;
			}
			else
			{
				C.PressureBuf = GraphBuilder.RegisterExternalBuffer(Job->PoolPressure, TEXT("RX.Job.Pressure"));
				FRDGBufferRef SolidBuf = GraphBuilder.RegisterExternalBuffer(Job->PoolSolid, TEXT("RX.Job.Solid"));
				FRDGBufferRef VxBuf = GraphBuilder.RegisterExternalBuffer(Job->PoolVx, TEXT("RX.Job.Vx"));
				FRDGBufferRef VyBuf = GraphBuilder.RegisterExternalBuffer(Job->PoolVy, TEXT("RX.Job.Vy"));
				FRDGBufferRef VzBuf = GraphBuilder.RegisterExternalBuffer(Job->PoolVz, TEXT("RX.Job.Vz"));
				C.PressureUAV = GraphBuilder.CreateUAV(C.PressureBuf);
				C.VxUAV = GraphBuilder.CreateUAV(VxBuf); C.VyUAV = GraphBuilder.CreateUAV(VyBuf); C.VzUAV = GraphBuilder.CreateUAV(VzBuf);
				C.SolidSRV = GraphBuilder.CreateSRV(SolidBuf);
				if (Job->PoolPrevP) { C.PrevPBuf = GraphBuilder.RegisterExternalBuffer(Job->PoolPrevP, TEXT("RX.Job.PrevP")); C.PrevPSRV = GraphBuilder.CreateSRV(C.PrevPBuf); }
				if (Job->PoolImpX)
				{
					ImpXRef = GraphBuilder.RegisterExternalBuffer(Job->PoolImpX, TEXT("RX.Job.ImpX"));
					ImpYRef = GraphBuilder.RegisterExternalBuffer(Job->PoolImpY, TEXT("RX.Job.ImpY"));
					ImpZRef = GraphBuilder.RegisterExternalBuffer(Job->PoolImpZ, TEXT("RX.Job.ImpZ"));
					C.ImpXUAV = GraphBuilder.CreateUAV(ImpXRef); C.ImpYUAV = GraphBuilder.CreateUAV(ImpYRef); C.ImpZUAV = GraphBuilder.CreateUAV(ImpZRef);
				}
				if (Job->PoolPeak)
				{
					PeakRef = GraphBuilder.RegisterExternalBuffer(Job->PoolPeak, TEXT("RX.Job.Peak"));
					ProbeRef = GraphBuilder.RegisterExternalBuffer(Job->PoolProbe, TEXT("RX.Job.Probe"));
					C.PeakUAV = GraphBuilder.CreateUAV(PeakRef); C.ProbeUAV = GraphBuilder.CreateUAV(ProbeRef);
				}
			}

			const int32 K = FMath::Min(MaxSteps, Job->NumSteps - Job->StepsDone);
			for (int32 i = 0; i < K; ++i) { AddFDTDStep(GraphBuilder, C, Job->StepsDone + i); }
			Job->StepsDone += K;

			if (Job->StepsDone >= Job->NumSteps && !Job->bFinishCopied)
			{
				// Final pressure snapshot (deterministic: after the last step) + the integrated outputs.
				AddEnqueueCopyPass(GraphBuilder, Job->SnapshotRB.Get(), C.PressureBuf, Bytes);
				if (Job->bAccumImpulse)
				{
					AddEnqueueCopyPass(GraphBuilder, Job->ImpXRB.Get(), ImpXRef, Bytes);
					AddEnqueueCopyPass(GraphBuilder, Job->ImpYRB.Get(), ImpYRef, Bytes);
					AddEnqueueCopyPass(GraphBuilder, Job->ImpZRB.Get(), ImpZRef, Bytes);
				}
				if (Job->bRunPeakProbe) { AddEnqueueCopyPass(GraphBuilder, Job->PeakRB.Get(), PeakRef, Bytes); }
				if (Job->bWantProbe)    { AddEnqueueCopyPass(GraphBuilder, Job->ProbeRB.Get(), ProbeRef, static_cast<uint32>(FMath::Max(1, Job->NumSteps)) * sizeof(float)); }
				Job->bFinishCopied = true;
			}
			GraphBuilder.Execute();
		});
	}

	void PollBlastJob(const TSharedPtr<FAcousticGPUJob>& Job)
	{
		if (!Job.IsValid()) { return; }
		ENQUEUE_RENDER_COMMAND(RXGPUJobPoll)([Job](FRHICommandListImmediate& RHICmdList)
		{
			if (!Job->bInit || !Job->bFinishCopied || Job->bResolved) { return; }
			const int32 Num = Job->Num;
			const bool bSnapReady  = Job->SnapshotRB->IsReady();
			const bool bImpReady   = !Job->bAccumImpulse || (Job->ImpXRB->IsReady() && Job->ImpYRB->IsReady() && Job->ImpZRB->IsReady());
			const bool bPeakReady  = !Job->bRunPeakProbe || Job->PeakRB->IsReady();
			const bool bProbeReady = !Job->bWantProbe || Job->ProbeRB->IsReady();
			if (!(bSnapReady && bImpReady && bPeakReady && bProbeReady)) { return; }

			FScopeLock L(&Job->Lock);
			{
				const float* D = static_cast<const float*>(Job->SnapshotRB->Lock(Num * sizeof(float)));
				if (D) { Job->CachedSnapshot.SetNumUninitialized(Num); FMemory::Memcpy(Job->CachedSnapshot.GetData(), D, Num * sizeof(float)); }
				Job->SnapshotRB->Unlock();
			}
			if (Job->bAccumImpulse)
			{
				const float* X = static_cast<const float*>(Job->ImpXRB->Lock(Num * sizeof(float)));
				const float* Y = static_cast<const float*>(Job->ImpYRB->Lock(Num * sizeof(float)));
				const float* Z = static_cast<const float*>(Job->ImpZRB->Lock(Num * sizeof(float)));
				if (X && Y && Z) { Job->CachedImpulse.SetNumUninitialized(Num); for (int32 i = 0; i < Num; ++i) { Job->CachedImpulse[i] = FVector3f(X[i], Y[i], Z[i]); } }
				Job->ImpXRB->Unlock(); Job->ImpYRB->Unlock(); Job->ImpZRB->Unlock();
			}
			if (Job->bRunPeakProbe)
			{
				const float* P = static_cast<const float*>(Job->PeakRB->Lock(Num * sizeof(float)));
				if (P) { Job->CachedPeak.SetNumUninitialized(Num); FMemory::Memcpy(Job->CachedPeak.GetData(), P, Num * sizeof(float)); }
				Job->PeakRB->Unlock();
			}
			if (Job->bWantProbe)
			{
				const int32 PN = FMath::Max(1, Job->NumSteps);
				const float* Pr = static_cast<const float*>(Job->ProbeRB->Lock(PN * sizeof(float)));
				if (Pr) { Job->CachedProbe.SetNumUninitialized(PN); FMemory::Memcpy(Job->CachedProbe.GetData(), Pr, PN * sizeof(float)); }
				Job->ProbeRB->Unlock();
			}
			Job->bResolved = true;
		});
	}

	bool JobIsResolved(const TSharedPtr<FAcousticGPUJob>& Job)
	{
		if (!Job.IsValid()) { return false; }
		FScopeLock L(&Job->Lock); return Job->bResolved;
	}
	bool JobGetSnapshot(const TSharedPtr<FAcousticGPUJob>& Job, TArray<float>& Out)
	{
		if (!Job.IsValid()) { return false; }
		FScopeLock L(&Job->Lock); if (!Job->bResolved || Job->CachedSnapshot.Num() == 0) { return false; } Out = Job->CachedSnapshot; return true;
	}
	bool JobGetPeak(const TSharedPtr<FAcousticGPUJob>& Job, TArray<float>& Out)
	{
		if (!Job.IsValid()) { return false; }
		FScopeLock L(&Job->Lock); if (!Job->bResolved || Job->CachedPeak.Num() == 0) { return false; } Out = Job->CachedPeak; return true;
	}
	bool JobGetImpulse(const TSharedPtr<FAcousticGPUJob>& Job, TArray<FVector3f>& Out)
	{
		if (!Job.IsValid()) { return false; }
		FScopeLock L(&Job->Lock); if (!Job->bResolved || Job->CachedImpulse.Num() == 0) { return false; } Out = Job->CachedImpulse; return true;
	}
	bool JobGetProbe(const TSharedPtr<FAcousticGPUJob>& Job, TArray<float>& Out)
	{
		if (!Job.IsValid()) { return false; }
		FScopeLock L(&Job->Lock); if (!Job->bResolved || Job->CachedProbe.Num() == 0) { return false; } Out = Job->CachedProbe; return true;
	}

	bool RunJobBlocking(const TSharedPtr<FAcousticGPUJob>& Job, int32 ChunkSteps, int32 MaxIters)
	{
		if (!Job.IsValid()) { return false; }
		int32 Iter = 0;
		while (!JobIsResolved(Job) && Iter++ < MaxIters)
		{
			AdvanceBlastJob(Job, ChunkSteps);
			PollBlastJob(Job);
			FlushRenderingCommands();
			FPlatformProcess::Sleep(0.0005f);
		}
		return JobIsResolved(Job);
	}
}
