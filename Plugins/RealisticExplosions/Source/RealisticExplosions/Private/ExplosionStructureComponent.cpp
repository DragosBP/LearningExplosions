// Fill out your copyright notice in the Description page of Project Settings.

#include "ExplosionStructureComponent.h"

UExplosionStructureComponent::UExplosionStructureComponent()
{
	// Pure data component -- no per-frame work.
	PrimaryComponentTick.bCanEverTick = false;
}
