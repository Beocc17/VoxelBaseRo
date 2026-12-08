#pragma once

#include "CoreMinimal.h"

// Un namespace de constantes : équivalent de la static class VoxelConstants d'Unity.
namespace VoxelConstants
{
	// Seule valeur à changer pour passer en 16³ (bits = 4).
	constexpr int32 ChunkSizeBits = 5;

	constexpr int32 ChunkSize = 1 << ChunkSizeBits;                 // 32
	constexpr int32 ChunkSizeMask = ChunkSize - 1;                    // 31
	constexpr int32 ChunkVolume = ChunkSize * ChunkSize * ChunkSize;  // 32768
	
	constexpr int32 AtlasTilesPerRow = 16;

	// Taille d'un bloc dans le monde : Unreal travaille en centimètres.
	constexpr float BlockSize = 100.f;

	// Index linéaire d'un bloc local (0..ChunkSize-1 sur chaque axe).
	// Z est l'axe vertical, donc le plus "lent" dans le tableau.
	FORCEINLINE int32 Index(int32 X, int32 Y, int32 Z)
	{
		return X | (Y << ChunkSizeBits) | (Z << (ChunkSizeBits * 2));
	}
}

// Seul bloc connu du code : l'air. Tous les autres sont définis dans les fichiers JSON.
namespace BlockIds
{
	constexpr uint16 Air = 0;
}