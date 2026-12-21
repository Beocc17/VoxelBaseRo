#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "BlockRegistry.h"
#include "VoxelBiomes.h"
#include "ChunkGenerator.h"
#include "VoxelDataSubsystem.generated.h"

class UTexture2D;

// Données du jeu chargées UNE seule fois (blocs, biomes, atlas) et partagées par toutes les planètes.
// Vit autant que la partie. Le registre n'est lu que par le thread principal.
UCLASS()
class SPACEVOXEL_API UVoxelDataSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	// Raccourci : le sous-système de la partie à laquelle appartient cet objet (nullptr si introuvable).
	static UVoxelDataSubsystem* Get(const UObject* WorldContext);

	// Non-const : FWorldSave::Open peut y ajouter des blocs "manquants" (thread principal uniquement).
	FBlockRegistry& GetRegistry() { return Registry; }

	TSharedPtr<const FVoxelBiomeTable> GetBiomes() const { return Biomes; }
	const FTerrainBlocks& GetTerrainBlocks() const { return TerrainBlocks; }
	UTexture2D* GetAtlasTexture() const { return AtlasTexture; }

private:
	FBlockRegistry Registry;
	TSharedPtr<const FVoxelBiomeTable> Biomes;
	FTerrainBlocks TerrainBlocks;

	UPROPERTY()
	TObjectPtr<UTexture2D> AtlasTexture;   // UPROPERTY : sinon le garbage collector la détruirait
};