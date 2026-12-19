#pragma once

#include "CoreMinimal.h"

// Forme d'une planète sphérique. Toutes les valeurs sont en BLOCS.
struct FPlanetParams
{
	FVector Center = FVector::ZeroVector;
	double Radius = 128.0;       // rayon moyen de la surface
	double Amplitude = 10.0;     // hauteur maximale des reliefs, au-dessus et au-dessous du rayon
	
	// Relief : plusieurs couches superposées (fBm).
	double NoiseScale = 0.02;    // fréquence de la 1re couche, en cycles PAR BLOC (0.02 = collines de ~50 blocs)
	int32 Octaves = 1;           // nombre de couches (1 = comme avant)
	double Lacunarity = 2.0;     // chaque couche est 2x plus fine...
	double Gain = 0.5;           // ...et 2x moins haute

	// --- Climat (valeurs de 0 = froid / sec à 1 = chaud / humide) ---
	double TempBase = 0.8;          // température à l'équateur
	double TempLatitude = 0.6;      // refroidissement vers les pôles (axe Z)
	double TempNoise = 0.3;         // variation locale
	double HumidityBase = 0.5;
	double HumidityNoise = 0.5;
	double ClimateScale = 0.015;    // taille des zones climatiques (plus grand = zones plus petites)
	double TempOffset = 0.0;        // décalages globaux : c'est ce que la terraformation fera varier
	double HumidityOffset = 0.0;

	double OuterRadius() const { return Radius + Amplitude; }   // au-delà : toujours du vide
	double InnerRadius() const { return Radius - Amplitude; }   // en deçà : toujours de la roche
};