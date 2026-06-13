#pragma once

#include "CoreMinimal.h"
#include "ExplosionTypes.h"            // Atmosphere::c0_mps, RhoAir_kgm3
#include "Voxel/ExplosionVoxelGrid.h"

/**
 * Phase 3 (Step 2) -- linear acoustic FDTD solver on a staggered (Yee) grid with leapfrog time
 * integration. Propagates a LINEAR acoustic field (the weakened blast wave) through the voxel grid;
 * the strong near-field shock stays analytical (Phase 2). Pure C++ (no UObject) -> headless-testable.
 *
 * Governing equations (linear acoustics, SI):
 *     dv/dt = -(1/rho) grad p ;   dp/dt = -rho c^2 div v
 * Staggered grid: pressure p at cell CENTRES, velocity components on cell FACES; leapfrog in time
 * (velocity half-step, pressure full step); 2nd-order central differences:
 *     vx[i] -= (dt/(rho dx)) (p[i] - p[i-1])
 *     p[i]  -= (rho c^2 dt/dx) ((vx[i+1]-vx[i]) + (vy..) + (vz..))
 * Stability (CFL / Courant): dt <= dx / (c sqrt(D)), D = active dimensions.
 *
 * Sources: Yee (1966) IEEE TAP 14:302; Virieux (1986) Geophysics 51:889 (velocity-stress);
 * Botteldooren (1995) JASA 98:3302 (acoustic FDTD); "Acoustic Wave Modeling Using 2D FDTD:
 * Applications in Unreal Engine," arXiv:2507.09376 (2025), Eqs. 3-7; Courant-Friedrichs-Lewy (1928).
 *
 * Units: the grid is in cm (world mapping); the solver works internally in SI (m, s, Pa, kg/m^3).
 * Convention: Vx[Index(i,j,k)] is the velocity on the -X face of cell (i,j,k) (between cells i-1 and
 * i); Vy / Vz analogously on the -Y / -Z faces. Domain-edge faces stay 0 (rigid) until Step 3.
 */
struct FAcousticFDTDSolver
{
	FExplosionVoxelGrid Grid;

	TArray<float> Pressure;   // Pa,  cell-centred       (NumCells)
	TArray<float> Vx;         // m/s, on -X cell faces   (NumCells)
	TArray<float> Vy;         // m/s, on -Y cell faces   (NumCells)
	TArray<float> Vz;         // m/s, on -Z cell faces   (NumCells; unused when Nz == 1)

	// Step 3 -- boundaries.
	TArray<uint8> Solid;         // 0 = air, 1 = solid (rigid wall); all-0 -> open air (no walls)
	TArray<float> PrevPressure;  // p^n scratch for the Mur ABC (used only when absorbing)
	bool bAbsorbingBoundaries = false;  // false = rigid outer edges; true = Mur 1st-order open ABC

	double Density_kgm3   = UE::RealisticExplosions::Atmosphere::RhoAir_kgm3;
	double SoundSpeed_mps = UE::RealisticExplosions::Atmosphere::c0_mps;
	double dx_m           = 0.1;   // grid cell size in metres (= Grid.CellSize_cm / 100)
	double dt_s           = 0.0;   // timestep, set by Init from the CFL limit
	int32  Dimensions     = 3;     // active dimensions (axes with N > 1)
	int64  StepCount      = 0;

	// Phase 5 Step 6 -- weakly-NONLINEAR shock-on-shock (opt-in; default OFF = linear reference). The local
	// stiffness scales as (P0 + p)/P0 = 1 + p/P0 (ideal-gas adiabatic c^2 = gamma*P/rho), CLAMPED so the
	// local sound speed stays CFL-stable. Higher pressure -> faster wave -> steepening + overlap amplify.
	bool   bNonlinear         = false;
	double NonlinearStrength  = 0.0;   // 0 = linear; ~0.5 weak; scales the (p/P0) stiffness bump
	double NonlinearClamp     = 0.3;   // |p/P0| clamp -> bounds c_local for stability
	double AmbientPressure_Pa = UE::RealisticExplosions::Atmosphere::P0_Pa;

	// Phase 5 -- throw-coupling gains (gameplay) baked into the per-cell impulse integral when OutImpulse is
	// accumulated: a DIFFRACTION term (LINEAR positive-pressure impulse p+ along v_hat) + a DRAG term
	// (QUADRATIC momentum-flux p*v/c). Together = the UFC 3-340-02 total object loading, matching the
	// analytical Path B throw so in-grid and out-of-grid scale identically with charge. Defaults (0, 1) =
	// drag-only, unweighted (legacy / headless-test behaviour); the component sets them from the Profile's
	// VelocityGain (diffraction) + the component's AcousticForceGain (drag).
	double ImpulseDiffGain = 0.0;
	double ImpulseDragGain = 1.0;

	FAcousticFDTDSolver() = default;

	/**
	 * Allocate fields for InGrid and set a CFL-stable timestep.
	 * CourantSafety in (0,1]: Courant number S = CourantSafety / sqrt(D), so dt = S * dx / c.
	 * Pass CourantSafety > 1 deliberately to drive the scheme unstable (stability test).
	 */
	void Init(const FExplosionVoxelGrid& InGrid, double InDensity_kgm3, double InSoundSpeed_mps,
	          double CourantSafety = 0.5);

	/** Advance one leapfrog step: velocity (half) then pressure (full). */
	void Step();

	void StepVelocity();   // velocity update from grad p
	void StepPressure();   // pressure update from div v

	/** Add dP (Pa) to a cell -- soft source (caller guarantees in-bounds). */
	void AddPressure(int32 i, int32 j, int32 k, float dP) { Pressure[Grid.Index(i, j, k)] += dP; }

	/**
	 * Phase 3 Step 4 -- inject an ADDITIVE (soft / transparent) Gaussian pressure blob around Center:
	 * Pressure[r] += Amplitude * exp(-r^2 / (2 sigma^2)) over a few-cell radius. Soft = it does NOT
	 * scatter incoming / returning waves (unlike a hard overwrite), so it won't corrupt diffracted /
	 * reflected returns. The blob is a few cells wide -> well-resolved (low dispersion). The TEMPORAL
	 * drive (Amplitude per step, from the analytical waveform) is supplied by the caller. Solid cells
	 * are skipped. Out-of-bounds neighbours are ignored.
	 */
	void AddSoftSource(const FIntVector& Center, double SigmaCells, float Amplitude);

	/**
	 * Phase 5 Step 2 -- ANISOTROPIC (ellipsoidal) soft source: an additive Gaussian blob with separate
	 * widths ALONG the axis (SigmaParallel) and PERPENDICULAR to it (SigmaPerp). A PROLATE blob
	 * (SigmaParallel > SigmaPerp) is a LINE source -> radiates broadside-strong (a rod charge); an
	 * OBLATE blob (SigmaParallel < SigmaPerp) is a DISC -> radiates axial-strong (a plate). Equal widths
	 * (or a degenerate Axis) reduce EXACTLY to the isotropic AddSoftSource. The directivity is the
	 * line/disc-source far-field pattern -- NOT a per-cell amplitude weight (which radiates the dual /
	 * inverted lobe for a finite source). Solid cells skipped; out-of-bounds neighbours ignored.
	 */
	void AddSoftSourceEllipsoid(const FIntVector& Center, double SigmaParallel, double SigmaPerp,
	                            const FVector& Axis, float Amplitude);

	/** Pressure (Pa) at a cell (caller guarantees in-bounds). */
	float SamplePressure(int32 i, int32 j, int32 k) const { return Pressure[Grid.Index(i, j, k)]; }

	/** Max |pressure| over the grid (NaN-aware: returns the running max which propagates NaN). */
	float MaxAbsPressure() const;

	// --- Step 3: boundaries ---
	/** Mark a cell solid/air (rigid wall). Caller guarantees in-bounds. */
	void SetSolid(int32 i, int32 j, int32 k, bool bSolid) { Solid[Grid.Index(i, j, k)] = bSolid ? 1 : 0; }
	bool IsSolid(int32 i, int32 j, int32 k) const { return Solid[Grid.Index(i, j, k)] != 0; }

	/** Switch the outer domain edges between rigid (false) and Mur 1st-order absorbing (true). */
	void SetAbsorbingBoundaries(bool bEnable) { bAbsorbingBoundaries = bEnable; }

	/** Phase 5 Step 6 -- enable the weakly-nonlinear stiffness term (Strength 0 = linear). */
	void SetNonlinear(bool bEnable, double Strength) { bNonlinear = bEnable; NonlinearStrength = Strength; }

	/** Mur 1st-order absorbing update on the open domain edges (called by Step when absorbing). */
	void ApplyMurABC();

	/** Total discrete acoustic energy (PE + KE); conserved for rigid domains, ~0 after absorption. */
	double AcousticEnergy() const;

	/** Realized Courant number S = c*dt/dx (CFL-stable when S <= 1/sqrt(D)). */
	double CourantNumber() const { return (dx_m > 0.0) ? SoundSpeed_mps * dt_s / dx_m : 0.0; }
};
