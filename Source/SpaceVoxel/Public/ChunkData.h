#pragma once

#include "CoreMinimal.h"
#include "VoxelConstants.h"

// Données pures d'un chunk. "struct F" : pas de UObject, pas de garbage collector.
struct FChunkData
{
	FIntVector Coord;        // coordonnées du chunk (pas des blocs)
	TArray<uint16> Blocks;   // ≈ std::vector<uint16>
	bool bNeedsRemesh = false;
	bool bModified = false;  // à sauvegarder / synchroniser

	// Cases touchées par un joueur (posées OU cassées) : la terraformation n'y touche jamais.
	TSet<uint16> EditedBlocks;
	bool bNeedsEditRebuild = false;   // ancienne sauvegarde (v1) : liste à reconstituer

	// Climat avec lequel la surface a été calculée. Valeur impossible = "à recalculer".
	double AppliedTemp = TNumericLimits<double>::Max();
	double AppliedHum = TNumericLimits<double>::Max();

	FChunkData() = default;

	explicit FChunkData(const FIntVector& InCoord)
		: Coord(InCoord)
	{
		Blocks.SetNumZeroed(VoxelConstants::ChunkVolume);
	}

	uint16 Get(int32 X, int32 Y, int32 Z) const
	{
		return Blocks[VoxelConstants::Index(X, Y, Z)];
	}

	// Réservé aux actions des joueurs (la génération écrit directement dans Blocks).
	void Set(int32 X, int32 Y, int32 Z, uint16 Id)
	{
		const int32 I = VoxelConstants::Index(X, Y, Z);
		Blocks[I] = Id;
		EditedBlocks.Add(static_cast<uint16>(I));
		bNeedsRemesh = true;
		bModified = true;
	}
};
