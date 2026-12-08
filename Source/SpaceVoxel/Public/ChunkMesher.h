#pragma once

#include "CoreMinimal.h"
#include "ChunkData.h"

class FBlockRegistry;

// Résultat du meshing : des tableaux de données pures, sans aucun composant Unreal.
struct FChunkMeshData
{
	TArray<FVector> Vertices;
	TArray<int32> Triangles;   // 3 indices par triangle
	TArray<FVector> Normals;
	TArray<FColor> Colors;     // une couleur par type de bloc (atlas plus tard)
	TArray<FVector2D> UV0;     // coordonnées de texture dans l'atlas
};

// Pointeurs vers les 6 chunks voisins. nullptr = voisin non chargé = air.
// Ordre : 0=+X, 1=-X, 2=+Y, 3=-Y, 4=+Z, 5=-Z
// (Plus besoin du "chunk d'air" d'Unity : un pointeur nul suffit en C++.)
struct FChunkNeighbors
{
	const FChunkData* Data[6] = { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr };
};

namespace ChunkMesher
{
	void Build(const FChunkData& Chunk, const FChunkNeighbors& Neighbors,
		const FBlockRegistry& Registry, FChunkMeshData& Out);
}