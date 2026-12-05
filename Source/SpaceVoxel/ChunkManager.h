#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Voxel/ChunkData.h"
#include "ChunkManager.generated.h"

UCLASS()
class SPACEVOXEL_API AChunkManager : public AActor
{
	GENERATED_BODY()

public:
	AChunkManager();

	UPROPERTY(EditAnywhere, Category = "Voxel")
	int32 Seed = 12345;

	// Rayon horizontal en chunks : 2 → grille de 5×5.
	UPROPERTY(EditAnywhere, Category = "Voxel")
	int32 HorizontalRadius = 2;

	// Nombre de chunks en hauteur : 2 → altitudes de blocs 0 à 63.
	UPROPERTY(EditAnywhere, Category = "Voxel")
	int32 VerticalChunks = 2;

protected:
	virtual void BeginPlay() override;

private:
	// Pas de UPROPERTY ici : ce ne sont pas des UObject, le GC n'a rien à surveiller.
	// TSharedPtr libère le chunk automatiquement quand plus personne ne le référence.
	TMap<FIntVector, TSharedPtr<FChunkData>> Chunks;
};