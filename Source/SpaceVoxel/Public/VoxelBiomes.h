#pragma once

#include "CoreMinimal.h"

class FBlockRegistry;

// Un biome : une zone du plan (température, humidité) et les blocs de surface qui vont avec.
struct FVoxelBiome
{
	FName Name;                          // "base:plains"
	FString DisplayName;
	double TempMin = 0.0, TempMax = 1.0;
	double HumMin = 0.0, HumMax = 1.0;
	int32 Priority = 0;                  // départage deux biomes qui se chevauchent
	int32 FillerDepth = 3;               // épaisseur du remplissage sous le bloc de surface (0 à 3)

	FName TopName, FillerName;           // noms de blocs, lus dans le JSON
	uint16 Top = 0, Filler = 0;          // numéros de blocs, résolus après le chargement du registre
};

// Table des biomes. Une fois ResolveBlocks appelée, elle ne change plus : on peut la partager
// en lecture seule avec les threads de génération (TSharedPtr<const ...>).
class FVoxelBiomeTable
{
public:
	int32 LoadFromDirectory(const FString& Dir);   // *.json, ordre alphabétique
	void RegisterDefaults();                       // une seule "plaine", si aucun fichier n'est trouvé
	void ResolveBlocks(const FBlockRegistry& Registry, uint16 FallbackTop, uint16 FallbackFiller);

	// Le biome qui correspond à (température, humidité), ou le plus proche.
	const FVoxelBiome& Select(double Temp, double Hum) const;

private:
	void Add(const FVoxelBiome& Biome);   // remplace un biome de même nom (un mod peut en redéfinir un)

	TArray<FVoxelBiome> Biomes;
	FVoxelBiome Fallback;
};