#include "ChunkGenerator.h"
#include "ChunkData.h"

void ChunkGenerator::Generate(FChunkData& Chunk, int32 Seed, const FTerrainBlocks& Blocks)
{
	using namespace VoxelConstants;

	// Origine du chunk en coordonnées de BLOCS.
	const FIntVector Origin = Chunk.Coord * ChunkSize;

	// Décalage dérivé de la seed : deux seeds différentes donnent deux terrains différents.
	const float OffsetX = (Seed % 10000) * 0.137f;
	const float OffsetY = (Seed % 10000) * 0.291f;

	for (int32 Y = 0; Y < ChunkSize; Y++)
		for (int32 X = 0; X < ChunkSize; X++)
		{
			// Une seule valeur de bruit par colonne (X,Y) : la hauteur du terrain.
			// PerlinNoise2D renvoie à peu près -1..1.
			const FVector2D P(
				(Origin.X + X) * 0.01f + OffsetX,
				(Origin.Y + Y) * 0.01f + OffsetY);
			const int32 Height = 32 + FMath::RoundToInt(FMath::PerlinNoise2D(P) * 16.f);

			// On remplit la colonne de bas en haut. Z = altitude.
			for (int32 Z = 0; Z < ChunkSize; Z++)
			{
				const int32 WorldZ = Origin.Z + Z;

				uint16 Id;
				if (WorldZ > Height)     Id = BlockIds::Air;
				else if (WorldZ == Height)    Id = Blocks.Grass;
				else if (WorldZ > Height - 4) Id = Blocks.Dirt;
				else                          Id = Blocks.Stone;

				Chunk.Blocks[Index(X, Y, Z)] = Id;

			}
		}
}