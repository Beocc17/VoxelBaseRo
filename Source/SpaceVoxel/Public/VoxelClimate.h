#pragma once

#include "CoreMinimal.h"
#include "PlanetParams.h"

// Climat d'une planète. Fonction pure : utilisable depuis les threads de génération.
namespace VoxelClimate
{
	// Température et humidité (entre 0 et 1) pour une DIRECTION (vecteur unitaire, depuis le centre).
	void Sample(const FVector& Dir, const FPlanetParams& Planet, int32 Seed, double& OutTemp, double& OutHum);
}