#pragma once

#include "CoreMinimal.h"
#include "VoxelConstants.h"

// Données pures d'un chunk. "struct F" : pas de UObject, pas de garbage collector.
// Aucune dépendance à un Actor ou à un composant visuel.
struct FChunkData
{
	FIntVector Coord;        // coordonnées du chunk (pas des blocs)
	TArray<uint16> Blocks;   // ≈ std::vector<uint16>
	bool bNeedsRemesh = false;
	bool bModified = false;  // à sauvegarder / synchroniser

	FChunkData() = default;

	explicit FChunkData(const FIntVector& InCoord)
		: Coord(InCoord)
	{
		// Alloue ChunkVolume éléments, tous à 0 (= air).
		Blocks.SetNumZeroed(VoxelConstants::ChunkVolume);
	}

	uint16 Get(int32 X, int32 Y, int32 Z) const
	{
		return Blocks[VoxelConstants::Index(X, Y, Z)];
	}

	void Set(int32 X, int32 Y, int32 Z, uint16 Id)
	{
		Blocks[VoxelConstants::Index(X, Y, Z)] = Id;
		bNeedsRemesh = true;
		bModified = true;
	}
};