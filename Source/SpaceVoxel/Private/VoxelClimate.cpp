#include "VoxelClimate.h"

void VoxelClimate::Sample(const FVector& Dir, const FPlanetParams& Planet, int32 Seed, double& OutTemp, double& OutHum)
{
	// Décalage dérivé de la seed : deux seeds donnent deux climats différents.
	const double Off = (Seed % 10000) * 0.137;
	const FVector P = Dir * (Planet.Radius * Planet.ClimateScale);

	// Deux bruits indépendants : décalages différents, pour que température et humidité ne se suivent pas.
	const double NT = FMath::Clamp<double>(FMath::PerlinNoise3D(P + FVector(101.3 + Off, 57.1, 211.7 - Off)), -1.0, 1.0);
	const double NH = FMath::Clamp<double>(FMath::PerlinNoise3D(P + FVector(-73.9, 311.1 + Off, 19.3)), -1.0, 1.0);

	// Température : chaude à l'équateur, plus froide vers les pôles (axe Z), plus du bruit.
	OutTemp = FMath::Clamp(Planet.TempBase - FMath::Abs(Dir.Z) * Planet.TempLatitude
		+ NT * Planet.TempNoise + Planet.TempOffset, 0.0, 1.0);

	OutHum = FMath::Clamp(Planet.HumidityBase + NH * Planet.HumidityNoise + Planet.HumidityOffset, 0.0, 1.0);
}