#pragma once

#include "CoreMinimal.h"
#include "PlanetParams.h"

struct FChunkData;
class FVoxelBiomeTable;

// Numéros des blocs utilisés par le terrain, résolus depuis le registre AVANT de lancer les
// tâches asynchrones. Le générateur ne touche donc jamais au registre.
struct FTerrainBlocks
{
	uint16 Stone = 0;
	uint16 Dirt = 0;
	uint16 Grass = 0;
};

namespace ChunkGenerator
{
	// Fonction pure : elle n'écrit que dans le chunk reçu, donc plusieurs chunks
	// peuvent être générés en parallèle sans risque.
	void Generate(FChunkData& Chunk, int32 Seed, const FTerrainBlocks& Blocks,
		const FPlanetParams& Planet, const FVoxelBiomeTable& Biomes);
}