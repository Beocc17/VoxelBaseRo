#pragma once

#include "CoreMinimal.h"

class UTexture2D;
class FBlockRegistry;

// Assemble les textures des blocs en un seul atlas.
class FVoxelTextureAtlas
{
public:
	// Lit les PNG référencés par les blocs, les assemble, renseigne TileTop/TileSide/TileBottom
	// de chaque bloc dans le registre, et renvoie la texture d'atlas (jamais nullptr sauf échec
	// de création). À appeler UNE fois, sur le thread principal, après le chargement du registre.
	static UTexture2D* Build(const FString& TexturesDir, FBlockRegistry& Registry);
};