#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Containers/Queue.h"
#include "ChunkData.h"
#include "BlockRegistry.h"
#include "ChunkGenerator.h"
#include "WorldSave.h"
#include "ChunkManager.generated.h"

class UProceduralMeshComponent;
class UMaterialInterface;

UCLASS()
class SPACEVOXEL_API AChunkManager : public AActor
{
	GENERATED_BODY()

public:
	AChunkManager();
	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY(EditAnywhere, Category = "Voxel")
	int32 Seed = 12345;

	// Rayon de chargement autour du joueur, en chunks. 4 → environ 128 blocs de distance.
	UPROPERTY(EditAnywhere, Category = "Voxel")
	int32 HorizontalRadius = 4;

	// Bande verticale chargée : chunks Z = 0 .. VerticalChunks-1 (altitudes 0 à 63 pour 2).
	UPROPERTY(EditAnywhere, Category = "Voxel")
	int32 VerticalChunks = 2;

	UPROPERTY(EditAnywhere, Category = "Voxel")
	TObjectPtr<UMaterialInterface> ChunkMaterial;

	// Budget : nombre max de chunks (re)meshés par frame. Baisse-le si tu vois des à-coups.
	UPROPERTY(EditAnywhere, Category = "Voxel|Perf")
	int32 MaxMeshPerFrame = 2;

	// Nombre max de générations simultanées sur les threads de calcul.
	UPROPERTY(EditAnywhere, Category = "Voxel|Perf")
	int32 MaxPendingGenerations = 8;

	// Dossier du monde : Saved/Worlds/<WorldName>/. Change le nom pour créer un nouveau monde.
	UPROPERTY(EditAnywhere, Category = "Voxel|Save")
	FString WorldName = TEXT("World1");

	// Sauvegarde automatique des chunks modifiés. 0 = désactivée.
	UPROPERTY(EditAnywhere, Category = "Voxel|Save")
	float AutosaveSeconds = 30.f;

	uint16 GetBlock(int32 X, int32 Y, int32 Z) const;

	bool IsSolid(int32 X, int32 Y, int32 Z) const
	{
		return Registry.Get(GetBlock(X, Y, Z)).bSolid;
	}

	const FBlockRegistry& GetRegistry() const { return Registry; }

	// Vrai si les données de ce bloc sont prêtes (ou si on est hors de la bande verticale, donc vide).
	// Le joueur s'en sert pour ne pas tomber à travers un chunk pas encore chargé.
	bool IsBlockLoaded(int32 X, int32 Y, int32 Z) const;

	// Modifie un bloc (crée le chunk s'il est absent et qu'on pose un bloc) et remesh.
	bool SetBlock(int32 X, int32 Y, int32 Z, uint16 Id);

	bool RaycastBlock(const FVector& Origin, const FVector& Dir, double MaxDist,
		FIntVector& OutBlock, FIntVector& OutPlace) const;

protected:
	virtual void BeginPlay() override;

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	void UpdateFocus();                       // recalcule quoi charger / décharger si le joueur a changé de chunk
	void LaunchGenerations();                 // lance des générations asynchrones (nearest first)
	void CollectGenerated();                  // récupère les chunks générés par les threads
	void MeshDirtyChunks();                   // remesh avec budget, les plus proches d'abord
	void MarkDirtyWithNeighbors(const FIntVector& Coord);
	void RebuildChunk(const FIntVector& Coord);
	void SaveModifiedChunks();

	FWorldSave Save;
	float AutosaveTimer = 0.f;

	FBlockRegistry Registry;
	FTerrainBlocks TerrainBlocks;

	// Données : structs simples, hors GC.
	TMap<FIntVector, TSharedPtr<FChunkData>> Chunks;

	// Visuels : UObject, donc UPROPERTY pour le GC.
	UPROPERTY()
	TMap<FIntVector, TObjectPtr<UProceduralMeshComponent>> ChunkMeshes;

	// File des chunks terminés par les threads de calcul. Partagée (TSharedPtr) : les tâches
	// qui tournent encore à l'arrêt du jeu gardent la file en vie, donc aucun pointeur ne pend.
	TSharedPtr<TQueue<TSharedPtr<FChunkData>, EQueueMode::Mpsc>> Finished;

	TSet<FIntVector> PendingCoords;   // générations en cours
	TSet<FIntVector> DirtyMesh;       // chunks à (re)mesher
	TArray<FIntVector> LoadQueue;     // à générer, triés : le plus proche est à la FIN du tableau


	FIntVector CurrentCenter = FIntVector(0, 0, 0);
	bool bHasCenter = false;
};