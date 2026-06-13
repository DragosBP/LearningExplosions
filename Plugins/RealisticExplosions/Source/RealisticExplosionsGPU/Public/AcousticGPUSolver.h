#pragma once

#include "CoreMinimal.h"

// Phase 5 Step 7b/7c -- plain C++ entry points to the GPU acoustic FDTD leapfrog. No UObjects / no Engine
// types, so the gameplay module (and a console parity harness) can call it. Coefficients are computed
// CPU-side and passed in, so the GPU never re-derives dt -> exact coefficient parity with the CPU solver.
namespace UE::RealisticExplosions::GPU
{
	// ===== 7b: linear core leapfrog (no source / ABC / nonlinear) =====

	/** Grid + leapfrog coefficients. VelCoef = dt/(rho*dx); PreCoef = rho*c^2*dt/dx. */
	struct FAcousticGPULeapfrogParams
	{
		int32  Nx = 0;
		int32  Ny = 0;
		int32  Nz = 0;
		uint32 NumSteps = 0;
		float  VelCoef = 0.0f;
		float  PreCoef = 0.0f;
	};

	/** Run NumSteps of the LINEAR leapfrog (velocity then pressure) on the GPU from InitialPressure and read
	 *  the final Pressure back. Velocities start at 0. BLOCKING. (Thin wrapper over DispatchBlastBlocking.) */
	REALISTICEXPLOSIONSGPU_API bool DispatchLeapfrogBlocking(
		const FAcousticGPULeapfrogParams& Params,
		TConstArrayView<uint8> Solid,
		TConstArrayView<float> InitialPressure,
		TArray<float>& OutPressure);

	// ===== 7c: full blast (soft source + Mur ABC + nonlinear) =====

	/** One soft-source: cell + anisotropic Gaussian widths (cells) + axis (need not be normalised). */
	struct FAcousticGPUSourceSpec
	{
		int32 CellX = 0, CellY = 0, CellZ = 0;
		float SigPar = 1.5f;   // width along Axis
		float SigPerp = 1.5f;  // width across Axis
		float AxisX = 0.0f, AxisY = 0.0f, AxisZ = 1.0f;
	};

	/** Full leapfrog parameters incl. Mur ABC + nonlinear stiffness (mirrors the CPU solver members). */
	struct FAcousticGPUBlastParams
	{
		int32  Nx = 0, Ny = 0, Nz = 0;
		uint32 NumSteps = 0;
		float  VelCoef = 0.0f;
		float  PreCoef = 0.0f;
		// Mur 1st-order absorbing boundary: K = (c*dt - dx)/(c*dt + dx).
		bool   bAbsorbing = false;
		float  MurK = 0.0f;
		// Weakly-nonlinear stiffness: LocalPre = PreCoef * (1 + Strength*clamp(p/AmbientPa, -Clamp, Clamp)).
		bool   bNonlinear = false;
		float  NonlinearStrength = 0.0f;
		float  NonlinearClamp = 0.3f;
		float  AmbientPa = 101325.0f;
	};

	/**
	 * Run a full blast on the GPU: each step injects every source's soft Gaussian (scaled by its precomputed
	 * per-step amplitude), then velocity -> [copy P->PrevP] -> pressure(+nonlinear) -> [Mur X/Y/Z]. Reads the
	 * final Pressure back. BLOCKING -- the Step-7c parity harness; the per-frame runtime path is 7d.
	 *
	 * @param Amplitudes  flattened [step * Sources.Num() + sourceIndex]; size NumSteps*Sources.Num()
	 *                    (empty if Sources is empty). Precompute s(t)=FriedlanderPressure(t,...) CPU-side.
	 * @return true on success.
	 */
	REALISTICEXPLOSIONSGPU_API bool DispatchBlastBlocking(
		const FAcousticGPUBlastParams& Params,
		TConstArrayView<uint8> Solid,
		TConstArrayView<float> InitialPressure,
		TConstArrayView<FAcousticGPUSourceSpec> Sources,
		TConstArrayView<float> Amplitudes,
		TArray<float>& OutPressure);

	// ===== 7d: full outputs for the gameplay path (throw + damage + probe) =====

	/** All blast outputs read back from the GPU. Arrays are filled only when requested (see DispatchBlastFull). */
	struct FAcousticGPUBlastOutputs
	{
		TArray<float>     Pressure;   // final pressure field (NumCells) -- always
		TArray<float>     Peak;       // per-cell max |p| over the blast (NumCells) -- damage sampling
		TArray<FVector3f> Impulse;    // per-cell momentum-flux integral (NumCells) -- the throw (if bAccumulateImpulse)
		TArray<float>     Probe;      // per-step probe pressure (NumSteps) -- if ProbeIdx >= 0
	};

	/**
	 * Superset of DispatchBlastBlocking: also accumulates the per-cell UFC total IMPULSE (the throw =
	 * diffraction + drag), the per-cell PEAK |p| (damage), and a per-step PROBE history, and reads them all
	 * back. BLOCKING.
	 *
	 * @param DragScale  G_drag * dt / c -- the drag (momentum-flux p*v, quadratic) term gain*scale.
	 * @param DiffScale  G_diff * dt     -- the diffraction (positive-pressure p+ along v_hat, linear) term.
	 *                   Both only used when bAccumulateImpulse; pass DiffScale=0 for drag-only / legacy.
	 * @param ProbeIdx   linear cell index to record each step (-1 = none).
	 */
	REALISTICEXPLOSIONSGPU_API bool DispatchBlastFull(
		const FAcousticGPUBlastParams& Params,
		TConstArrayView<uint8> Solid,
		TConstArrayView<float> InitialPressure,
		TConstArrayView<FAcousticGPUSourceSpec> Sources,
		TConstArrayView<float> Amplitudes,
		bool bAccumulateImpulse,
		float DragScale,
		float DiffScale,
		int32 ProbeIdx,
		FAcousticGPUBlastOutputs& Out);

	// ===== 7d-2: streaming job (persistent cross-frame GPU buffers, advanced K steps/frame) =====

	/** Opaque streaming-blast job (defined in the .cpp; holds persistent pooled buffers + readbacks). */
	class FAcousticGPUJob;

	/** Create a streaming job (game thread; config + zero initial field, source-driven). Returns null on
	 *  bad sizes. Initial pressure is implicitly zero; drive with AdvanceBlastJob + PollBlastJob. */
	REALISTICEXPLOSIONSGPU_API TSharedPtr<FAcousticGPUJob> BeginBlastJob(
		const FAcousticGPUBlastParams& Params,
		TConstArrayView<uint8> Solid,
		TConstArrayView<FAcousticGPUSourceSpec> Sources,
		TConstArrayView<float> Amplitudes,
		bool bAccumulateImpulse,
		float DragScale,
		float DiffScale,
		int32 ProbeIdx);

	/** Enqueue up to MaxSteps more FDTD steps on the job's persistent GPU buffers (does NOT block). */
	REALISTICEXPLOSIONSGPU_API void AdvanceBlastJob(const TSharedPtr<FAcousticGPUJob>& Job, int32 MaxSteps);

	/** Enqueue a non-blocking poll: when the readbacks are ready, cache the snapshot / outputs (no block). */
	REALISTICEXPLOSIONSGPU_API void PollBlastJob(const TSharedPtr<FAcousticGPUJob>& Job);

	/** True once all steps ran AND the final impulse/peak/probe readbacks have been cached. */
	REALISTICEXPLOSIONSGPU_API bool JobIsResolved(const TSharedPtr<FAcousticGPUJob>& Job);

	/** Latest pressure snapshot (true once any snapshot readback has resolved). */
	REALISTICEXPLOSIONSGPU_API bool JobGetSnapshot(const TSharedPtr<FAcousticGPUJob>& Job, TArray<float>& Out);
	REALISTICEXPLOSIONSGPU_API bool JobGetPeak(const TSharedPtr<FAcousticGPUJob>& Job, TArray<float>& Out);
	REALISTICEXPLOSIONSGPU_API bool JobGetImpulse(const TSharedPtr<FAcousticGPUJob>& Job, TArray<FVector3f>& Out);
	REALISTICEXPLOSIONSGPU_API bool JobGetProbe(const TSharedPtr<FAcousticGPUJob>& Job, TArray<float>& Out);

	/** Blocking convenience for offline / console use: loop Advance + Poll (+ a render flush each iter) until
	 *  the job resolves or MaxIters is hit. Returns JobIsResolved. The runtime runner instead advances across
	 *  frames (no manual flush). Lives here so the gameplay module needn't depend on RenderCore. */
	REALISTICEXPLOSIONSGPU_API bool RunJobBlocking(const TSharedPtr<FAcousticGPUJob>& Job, int32 ChunkSteps, int32 MaxIters);
}
