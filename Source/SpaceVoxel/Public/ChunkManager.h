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
class UTexture2D;
class UMaterialInstanceDynamic;

UCLASS()
class SPACEVOXEL_API AChunkManager : public AActor
{
	GENERATED_BODY()

public:
	AChunkManager();
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	// Seed du monde. En multijoueur, seule celle de l'hôte compte : les clients reçoivent la sienne.
	UPROPERTY(EditAnywhere, Category = "Voxel")
	int32 Seed = 12345;

	UPROPERTY(EditAnywhere, Category = "Voxel")
	int32 HorizontalRadius = 4;

	UPROPERTY(EditAnywhere, Category = "Voxel")
	int32 VerticalChunks = 2;

	UPROPERTY(EditAnywhere, Category = "Voxel")
	TObjectPtr<UMaterialInterface> ChunkMaterial;

	UPROPERTY(EditAnywhere, Category = "Voxel|Perf")
	int32 MaxMeshPerFrame = 2;

	UPROPERTY(EditAnywhere, Category = "Voxel|Perf")
	int32 MaxPendingGenerations = 8;

	UPROPERTY(EditAnywhere, Category = "Voxel|Save")
	FString WorldName = TEXT("World1");

	UPROPERTY(EditAnywhere, Category = "Voxel|Save")
	float AutosaveSeconds = 30.f;

	uint16 GetBlock(int32 X, int32 Y, int32 Z) const;

	bool IsSolid(int32 X, int32 Y, int32 Z) const
	{
		return Registry.Get(GetBlock(X, Y, Z)).bSolid;
	}

	const FBlockRegistry& GetRegistry() const { return Registry; }

	// Atlas de textures, utilisé aussi par le HUD pour dessiner les icônes.
	UTexture2D* GetAtlasTexture() const { return AtlasTexture; }

	bool IsBlockLoaded(int32 X, int32 Y, int32 Z) const;

	// Modifie un bloc LOCALEMENT (données + mesh). En réseau, on passe par MulticastBlockEdit.
	bool SetBlock(int32 X, int32 Y, int32 Z, uint16 Id);

	bool RaycastBlock(const FVector& Origin, const FVector& Dir, double MaxDist,
		FIntVector& OutBlock, FIntVector& OutPlace) const;

	// --- Réseau ---

	// SERVEUR : la modification demandée est-elle cohérente avec l'état du monde ?
	bool CanApplyEdit(int32 X, int32 Y, int32 Z, FName BlockName) const;

	// Appelée par le serveur : s'exécute chez le serveur ET chez tous les clients.
	// On envoie le NOM du bloc, pas son numéro (le numéro dépend des fichiers chargés).
	UFUNCTION(NetMulticast, Reliable)
	void MulticastBlockEdit(int32 X, int32 Y, int32 Z, FName BlockName);

	// --- Rattrapage du monde ---

    // SERVEUR : prépare l'état d'un chunk à envoyer. Renvoie false s'il est identique à la seed
    // (rien à envoyer : le client a déjà généré la même chose).
	bool BuildChunkSyncPayload(const FIntVector& Coord, TArray<uint8>& OutBytes) const;

	// SERVEUR : une demande de client est-elle plausible ? (anti-abus)
	bool IsValidSyncCoord(const FIntVector& Coord) const { return Coord.Z >= 0 && Coord.Z < VerticalChunks; }

	// CLIENT : remplace un chunk chargé par la version du serveur.
	void ApplyChunkSync(const FIntVector& Coord, const TArray<uint8>& Bytes);

	// CLIENT : récupère jusqu'à Max chunks à demander au serveur (ignore ceux déjà déchargés).
	void TakeSyncRequests(int32 Max, TArray<FIntVector>& Out);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	void TryStartWorld();                     // démarre quand le registre ET la seed sont prêts
	void UpdateFocus();                       // recalcule quoi charger / décharger
	void LaunchGenerations();
	void CollectGenerated();
	void MeshDirtyChunks();
	void MarkDirtyWithNeighbors(const FIntVector& Coord);
	void RebuildChunk(const FIntVector& Coord);
	void SaveModifiedChunks();
	void QueueSyncIfClient(const FIntVector& Coord);

	int32 MinDistSqToCenters(const FIntVector& Coord) const;
	bool IsNearCenter(const FIntVector& Coord, int32 Radius) const;

	// Seed envoyée par le serveur. MIN_int32 = "pas encore reçue" : c'est ce qui garantit que la
	// valeur est toujours transmise (une valeur égale au défaut ne serait pas envoyée).
	UPROPERTY(ReplicatedUsing = OnRep_WorldSeed)
	int32 WorldSeed = MIN_int32;

	UPROPERTY()
	TObjectPtr<UTexture2D> AtlasTexture;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> ChunkMaterialInstance;

	UFUNCTION()
	void OnRep_WorldSeed();

	TMap<FIntVector, TSharedPtr<FChunkData>> Chunks;

	UPROPERTY()
	TMap<FIntVector, TObjectPtr<UProceduralMeshComponent>> ChunkMeshes;

	TSharedPtr<TQueue<TSharedPtr<FChunkData>, EQueueMode::Mpsc>> Finished;

	TSet<FIntVector> PendingCoords;
	TSet<FIntVector> DirtyMesh;
	TArray<FIntVector> LoadQueue;             // le plus proche est à la FIN

	TArray<FIntVector> SyncQueue;    // chunks à demander au serveur (client uniquement)
	TSet<FIntVector> SyncQueued;     // pour éviter les doublons dans la file

	TArray<FIntVector> Centers;               // chunk de chaque joueur connu (tous sur le serveur)

	FBlockRegistry Registry;
	FTerrainBlocks TerrainBlocks;
	FWorldSave Save;
	float AutosaveTimer = 0.f;

	bool bRegistryReady = false;
	bool bWorldStarted = false;
};