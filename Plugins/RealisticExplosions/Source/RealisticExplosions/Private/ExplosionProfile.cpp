// Fill out your copyright notice in the Description page of Project Settings.


#include "ExplosionProfile.h"
#include "ExplosionMathLibrary.h"

double UExplosionProfile::GetEffectiveTNTMass_kg() const
{
	if (ExplosiveType == EExplosiveType::Custom)
	{
		return ChargeMass_kg * CustomRelativeEffectiveness;
	}
	return UExplosionMathLibrary::TNTEquivalentMass(ChargeMass_kg, ExplosiveType);
}

