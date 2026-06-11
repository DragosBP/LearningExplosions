#include "Voxel/AcousticFDTDSolver.h"

void FAcousticFDTDSolver::Init(const FExplosionVoxelGrid& InGrid, double InDensity_kgm3,
                               double InSoundSpeed_mps, double CourantSafety)
{
	Grid           = InGrid;
	Density_kgm3   = InDensity_kgm3;
	SoundSpeed_mps = InSoundSpeed_mps;
	dx_m           = Grid.CellSize_cm / 100.0;

	// Active dimensions = axes with more than one cell (a 2D slice has Nz == 1 -> D = 2).
	Dimensions = (Grid.Nx > 1 ? 1 : 0) + (Grid.Ny > 1 ? 1 : 0) + (Grid.Nz > 1 ? 1 : 0);
	Dimensions = FMath::Max(Dimensions, 1);

	// CFL: stable when the Courant number S = c*dt/dx <= 1/sqrt(D). dt = (safety/sqrt(D)) * dx/c.
	const double S = CourantSafety / FMath::Sqrt(static_cast<double>(Dimensions));
	dt_s = (InSoundSpeed_mps > 0.0 && dx_m > 0.0) ? S * dx_m / InSoundSpeed_mps : 0.0;

	StepCount = 0;
	Grid.AllocateScalar(Pressure);
	Grid.AllocateScalar(Vx);
	Grid.AllocateScalar(Vy);
	Grid.AllocateScalar(Vz);
	Grid.AllocateScalar(PrevPressure);

	// Step 3 -- solid mask (all air by default -> no walls, identical to Step 2).
	Solid.Reset();
	Solid.SetNumZeroed(Grid.NumCells());
}

void FAcousticFDTDSolver::StepVelocity()
{
	// dv/dt = -(1/rho) grad p  ->  vface -= (dt/(rho dx)) * (p[cell] - p[neighbour-]).
	const double VelCoef = dt_s / (Density_kgm3 * dx_m);
	const int32 Nx = Grid.Nx, Ny = Grid.Ny, Nz = Grid.Nz;
	const bool b3D = (Nz > 1);

	for (int32 k = 0; k < Nz; ++k)
	for (int32 j = 0; j < Ny; ++j)
	for (int32 i = 0; i < Nx; ++i)
	{
		const int32 Idx = Grid.Index(i, j, k);
		const bool bSolidHere = (Solid[Idx] != 0);

		// A face touching ANY solid cell is a rigid wall -> normal velocity stays 0 (no flux).
		if (i >= 1)
		{
			const int32 IdxXm = Grid.Index(i - 1, j, k);
			Vx[Idx] = (bSolidHere || Solid[IdxXm] != 0)
				? 0.0f
				: Vx[Idx] - static_cast<float>(VelCoef * (Pressure[Idx] - Pressure[IdxXm]));
		}
		if (j >= 1)
		{
			const int32 IdxYm = Grid.Index(i, j - 1, k);
			Vy[Idx] = (bSolidHere || Solid[IdxYm] != 0)
				? 0.0f
				: Vy[Idx] - static_cast<float>(VelCoef * (Pressure[Idx] - Pressure[IdxYm]));
		}
		if (b3D && k >= 1)
		{
			const int32 IdxZm = Grid.Index(i, j, k - 1);
			Vz[Idx] = (bSolidHere || Solid[IdxZm] != 0)
				? 0.0f
				: Vz[Idx] - static_cast<float>(VelCoef * (Pressure[Idx] - Pressure[IdxZm]));
		}
		// i==0 / j==0 / k==0 faces are domain edges: left at 0 (rigid) unless the Mur ABC is on.
	}
}

void FAcousticFDTDSolver::StepPressure()
{
	// dp/dt = -rho c^2 div v  ->  p -= (rho c^2 dt/dx) * ((vx[+x]-vx[-x]) + (vy..) + (vz..)).
	const double PreCoef = Density_kgm3 * SoundSpeed_mps * SoundSpeed_mps * dt_s / dx_m;
	const int32 Nx = Grid.Nx, Ny = Grid.Ny, Nz = Grid.Nz;
	const bool b3D = (Nz > 1);

	for (int32 k = 0; k < Nz; ++k)
	for (int32 j = 0; j < Ny; ++j)
	for (int32 i = 0; i < Nx; ++i)
	{
		const int32 Idx = Grid.Index(i, j, k);
		if (Solid[Idx] != 0)
		{
			continue;   // solid cells carry no acoustic pressure
		}

		// -face velocity is this cell's stored face; +face velocity is the next cell's -face
		// (0 at the far domain edge -> rigid).
		const float VxMinus = Vx[Idx];
		const float VxPlus  = (i + 1 < Nx) ? Vx[Grid.Index(i + 1, j, k)] : 0.0f;
		double Div = static_cast<double>(VxPlus - VxMinus);

		const float VyMinus = Vy[Idx];
		const float VyPlus  = (j + 1 < Ny) ? Vy[Grid.Index(i, j + 1, k)] : 0.0f;
		Div += static_cast<double>(VyPlus - VyMinus);

		if (b3D)
		{
			const float VzMinus = Vz[Idx];
			const float VzPlus  = (k + 1 < Nz) ? Vz[Grid.Index(i, j, k + 1)] : 0.0f;
			Div += static_cast<double>(VzPlus - VzMinus);
		}

		// Phase 5 Step 6 -- weakly-nonlinear: the local stiffness rises with pressure (c^2 ~ (P0+p)/P0), so
		// high-pressure regions propagate faster -> shocks steepen and overlapping shocks AMPLIFY (Mach
		// stem). Clamped so c_local stays CFL-stable. bNonlinear=false -> bit-identical to the linear path.
		double LocalPre = PreCoef;
		if (bNonlinear)
		{
			const double Rel    = static_cast<double>(Pressure[Idx]) / AmbientPressure_Pa;
			const double Factor = 1.0 + NonlinearStrength * FMath::Clamp(Rel, -NonlinearClamp, NonlinearClamp);
			LocalPre = PreCoef * Factor;
		}
		Pressure[Idx] -= static_cast<float>(LocalPre * Div);
	}
}

void FAcousticFDTDSolver::Step()
{
	StepVelocity();
	if (bAbsorbingBoundaries)
	{
		PrevPressure = Pressure;   // p^n (velocity step does not touch pressure) for the Mur ABC
	}
	StepPressure();
	if (bAbsorbingBoundaries)
	{
		ApplyMurABC();
	}
	++StepCount;
}

void FAcousticFDTDSolver::ApplyMurABC()
{
	// Mur 1st-order: p_bnd^{n+1} = p_int^n + kappa (p_int^{n+1} - p_bnd^n), one-way wave eq at the
	// open edge. Source: Mur (1981); Engquist-Majda (1977). Near-exact at normal incidence + S=1.
	const int32 Nx = Grid.Nx, Ny = Grid.Ny, Nz = Grid.Nz;
	const double Denom = SoundSpeed_mps * dt_s + dx_m;
	if (Denom <= 0.0)
	{
		return;
	}
	const float K = static_cast<float>((SoundSpeed_mps * dt_s - dx_m) / Denom);

	if (Nx >= 2)
	{
		for (int32 k = 0; k < Nz; ++k)
		for (int32 j = 0; j < Ny; ++j)
		{
			const int32 B0 = Grid.Index(0, j, k),      I1 = Grid.Index(1, j, k);
			Pressure[B0] = PrevPressure[I1] + K * (Pressure[I1] - PrevPressure[B0]);
			const int32 Bn = Grid.Index(Nx - 1, j, k), In = Grid.Index(Nx - 2, j, k);
			Pressure[Bn] = PrevPressure[In] + K * (Pressure[In] - PrevPressure[Bn]);
		}
	}
	if (Ny >= 2)
	{
		for (int32 k = 0; k < Nz; ++k)
		for (int32 i = 0; i < Nx; ++i)
		{
			const int32 B0 = Grid.Index(i, 0, k),      J1 = Grid.Index(i, 1, k);
			Pressure[B0] = PrevPressure[J1] + K * (Pressure[J1] - PrevPressure[B0]);
			const int32 Bn = Grid.Index(i, Ny - 1, k), Jn = Grid.Index(i, Ny - 2, k);
			Pressure[Bn] = PrevPressure[Jn] + K * (Pressure[Jn] - PrevPressure[Bn]);
		}
	}
	if (Nz >= 2)
	{
		for (int32 j = 0; j < Ny; ++j)
		for (int32 i = 0; i < Nx; ++i)
		{
			const int32 B0 = Grid.Index(i, j, 0),      K1 = Grid.Index(i, j, 1);
			Pressure[B0] = PrevPressure[K1] + K * (Pressure[K1] - PrevPressure[B0]);
			const int32 Bn = Grid.Index(i, j, Nz - 1), Kn = Grid.Index(i, j, Nz - 2);
			Pressure[Bn] = PrevPressure[Kn] + K * (Pressure[Kn] - PrevPressure[Bn]);
		}
	}
}

double FAcousticFDTDSolver::AcousticEnergy() const
{
	// E = potential (pressure) + kinetic (velocity). Cell-volume factor omitted (ratios cancel).
	const double PeCoef = 1.0 / (2.0 * Density_kgm3 * SoundSpeed_mps * SoundSpeed_mps);
	const double KeCoef = 0.5 * Density_kgm3;
	double E = 0.0;
	for (const float P : Pressure) { E += PeCoef * static_cast<double>(P) * static_cast<double>(P); }
	for (const float V : Vx)       { E += KeCoef * static_cast<double>(V) * static_cast<double>(V); }
	for (const float V : Vy)       { E += KeCoef * static_cast<double>(V) * static_cast<double>(V); }
	if (Grid.Nz > 1)
	{
		for (const float V : Vz)   { E += KeCoef * static_cast<double>(V) * static_cast<double>(V); }
	}
	return E;
}

void FAcousticFDTDSolver::AddSoftSource(const FIntVector& Center, double SigmaCells, float Amplitude)
{
	// Isotropic special case of the ellipsoidal source (equal widths -> axis irrelevant).
	AddSoftSourceEllipsoid(Center, SigmaCells, SigmaCells, FVector::ZeroVector, Amplitude);
}

void FAcousticFDTDSolver::AddSoftSourceEllipsoid(const FIntVector& Center, double SigmaParallel,
	double SigmaPerp, const FVector& Axis, float Amplitude)
{
	// Additive (soft / transparent) Gaussian blob with anisotropic widths: SigmaParallel along Axis,
	// SigmaPerp across it. Prolate (par > perp) = LINE source -> broadside radiation; oblate = DISC ->
	// axial radiation; equal widths = isotropic. Sources: Schneider, "Understanding the FDTD Method"
	// (soft vs hard); Sheaffer & Fazenda (2012) DAFx (additive source ~ analytic); line/disc-source
	// directivity: Kinsler & Frey, "Fundamentals of Acoustics" (a coherent line source = broadside lobe).
	const double SigPar   = FMath::Max(SigmaParallel, 0.25);
	const double SigPerp  = FMath::Max(SigmaPerp,     0.25);
	const double TwoPar2  = 2.0 * SigPar  * SigPar;
	const double TwoPerp2 = 2.0 * SigPerp * SigPerp;
	const int32  Radius   = FMath::Max(1, FMath::CeilToInt(3.0 * FMath::Max(SigPar, SigPerp)));
	FVector AxisN = Axis;
	const bool bHasAxis = AxisN.Normalize();   // false (-> treat as isotropic) for a degenerate axis

	for (int32 dk = -Radius; dk <= Radius; ++dk)
	for (int32 dj = -Radius; dj <= Radius; ++dj)
	for (int32 di = -Radius; di <= Radius; ++di)
	{
		const int32 i = Center.X + di, j = Center.Y + dj, k = Center.Z + dk;
		if (!Grid.InBounds(i, j, k))
		{
			continue;
		}
		const int32 Idx = Grid.Index(i, j, k);
		if (Solid[Idx] != 0)
		{
			continue;
		}
		const FVector R(static_cast<double>(di), static_cast<double>(dj), static_cast<double>(dk));
		const double RPar   = bHasAxis ? FVector::DotProduct(R, AxisN) : 0.0;   // component along the axis
		const double RPerp2 = FMath::Max(0.0, R.SizeSquared() - RPar * RPar);   // squared perpendicular dist
		const double W = FMath::Exp(-(RPar * RPar) / TwoPar2 - RPerp2 / TwoPerp2);
		Pressure[Idx] += Amplitude * static_cast<float>(W);
	}
}

float FAcousticFDTDSolver::MaxAbsPressure() const
{
	float Max = 0.0f;
	for (const float P : Pressure)
	{
		if (!FMath::IsFinite(P))
		{
			return TNumericLimits<float>::Max();   // signal "blew up" (NaN/Inf)
		}
		Max = FMath::Max(Max, FMath::Abs(P));
	}
	return Max;
}
