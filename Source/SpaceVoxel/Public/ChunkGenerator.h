#pragma once

#include "CoreMinimal.h"
#include "PlanetParams.h"

struct FChunkData;
class FVoxelBiomeTable;

// Numéros des blocs utilisés par le terrain, résolus AVANT de lancer les tâches asynchrones.
struct FTerrainBlocks
{
	uint16 Stone = 0;
	uint16 Dirt = 0;
	uint16 Grass = 0;
};

namespace ChunkGenerator
{
	// Fonction pure : elle n'écrit que dans le chunk reçu.
	void Generate(FChunkData& Chunk, int32 Seed, const FTerrainBlocks& Blocks,
		const FPlanetParams& Planet, const FVoxelBiomeTable& Biomes);

	// Recalcule la surface selon le climat actuel, sans toucher aux cases des joueurs.
	// Renvoie true si au moins un bloc a changé.
	bool RefreshSurface(FChunkData& Chunk, int32 Seed, const FTerrainBlocks& Blocks,
		const FPlanetParams& Planet, const FVoxelBiomeTable& Biomes);
}
