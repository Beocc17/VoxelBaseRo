#pragma once

#include "CoreMinimal.h"

struct FChunkData;

// Numéros des blocs utilisés par le terrain, résolus depuis le registre AVANT de lancer les
// tâches asynchrones. Le générateur ne touche donc jamais au registre (pas de partage entre threads).
struct FTerrainBlocks
{
	uint16 Stone = 0;
	uint16 Dirt = 0;
	uint16 Grass = 0;
};

namespace ChunkGenerator
{
	void Generate(FChunkData& Chunk, int32 Seed, const FTerrainBlocks& Blocks);
}