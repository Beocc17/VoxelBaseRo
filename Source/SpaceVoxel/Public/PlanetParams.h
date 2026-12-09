#pragma once

#include "CoreMinimal.h"

// Forme d'une planète sphérique. Toutes les valeurs sont en BLOCS.
struct FPlanetParams
{
	FVector Center = FVector::ZeroVector;
	double Radius = 128.0;       // rayon moyen de la surface
	double Amplitude = 10.0;     // hauteur maximale des reliefs, au-dessus et au-dessous du rayon
	double NoiseScale = 0.02;    // fréquence du relief (plus grand = plus de collines)

	double OuterRadius() const { return Radius + Amplitude; }   // au-delà : toujours du vide
	double InnerRadius() const { return Radius - Amplitude; }   // en deçà : toujours de la roche
};