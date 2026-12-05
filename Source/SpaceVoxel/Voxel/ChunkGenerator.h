#pragma once

#include "CoreMinimal.h"

struct FChunkData;

// Génération du terrain par bruit. Fonction pure : elle n'écrit que dans le chunk
// reçu, donc plusieurs chunks peuvent être générés en parallèle sans risque.
namespace ChunkGenerator
{
	void Generate(FChunkData& Chunk, int32 Seed);
}