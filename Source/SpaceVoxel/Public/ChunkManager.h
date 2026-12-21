#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Containers/Queue.h"
#include "ChunkData.h"
#include "BlockRegistry.h"
#include "ChunkGenerator.h"
#include "PlanetParams.h"
#include "WorldSave.h"
#include "VoxelBiomes.h"
#include "StarSystemManager.h"
#include "ChunkManager.generated.h"

class UProceduralMeshComponent;
class UMaterialInterface;
class UTexture2D;
class UMaterialInstanceDynamic;

// Décalages de climat de la planète (ce que la terraformation fait varier).
USTRUCT(BlueprintType)
struct FClimateState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Voxel|Climate") float TempOffset = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Voxel|Climate") float HumidityOffset = 0.f;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnClimateChanged);

UCLASS()
class SPACEVOXEL_API AChunkManager : public AActor
{
	GENERATED_BODY()

public:
	AChunkManager();
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	
	// Mode créatif : blocs infinis, rien n'est collecté. Désactivé = inventaire actif (survie).
	UPROPERTY(EditAnywhere, Category = "Voxel|Rules")
	bool bCreativeMode = false;

	// Seed du monde. En multijoueur, seule celle de l'hôte compte.
	UPROPERTY(EditAnywhere, Category = "Voxel")
	int32 Seed = 12345;

	// Rayon de chargement autour de chaque joueur, en CHUNKS, dans les 3 dimensions.
	// 8 = toute une planète de rayon 128 blocs, 4 = environ la moitié proche du joueur.
	UPROPERTY(EditAnywhere, Category = "Voxel")
	int32 LoadRadius = 8;

	// --- Planète (en blocs). Doivent être identiques chez l'hôte et les clients : ils viennent du niveau. ---
	UPROPERTY(EditAnywhere, Category = "Voxel|Planet")
	double PlanetRadius = 128.0;

	UPROPERTY(EditAnywhere, Category = "Voxel|Planet")
	double PlanetAmplitude = 10.0;

	UPROPERTY(EditAnywhere, Category = "Voxel|Planet")
	double PlanetNoiseScale = 0.02;

	UPROPERTY(EditAnywhere, Category = "Voxel|Planet")
	int32 PlanetOctaves = 1;

	// --- Climat de la planète. Doit être identique chez l'hôte et les clients (il vient du niveau). ---
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Voxel|Climate") double TemperatureBase = 0.8;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Voxel|Climate") double TemperatureLatitude = 0.6;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Voxel|Climate") double TemperatureNoise = 0.3;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Voxel|Climate") double HumidityBase = 0.5;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Voxel|Climate") double HumidityNoise = 0.5;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Voxel|Climate") double ClimateScale = 0.015;

	// Utilisables depuis un Blueprint : biome et climat à une position MONDE (en centimètres).
	UFUNCTION(BlueprintCallable, Category = "Voxel|Climate")
	FString GetBiomeNameAt(FVector WorldLocation) const;

	UFUNCTION(BlueprintCallable, Category = "Voxel|Climate")
	void GetClimateAt(FVector WorldLocation, float& Temperature, float& Humidity) const;

	UPROPERTY(EditAnywhere, Category = "Voxel")
	TObjectPtr<UMaterialInterface> ChunkMaterial;

	// --- Ciel ---

	// Matériau étoilé appliqué au dôme de chaque joueur (M_Sky, voir plus bas).
	UPROPERTY(EditAnywhere, Category = "Voxel|Sky")
	TObjectPtr<UMaterialInterface> SkyMaterial;

	// Soleil : la Directional Light du niveau (trouvée automatiquement si le champ est vide).
	UPROPERTY(EditAnywhere, Category = "Voxel|Sky")
	TObjectPtr<AActor> Sun;

	// Durée d'un jour complet, en secondes. 0 = soleil fixe.
	UPROPERTY(EditAnywhere, Category = "Voxel|Sky")
	float DayLengthSeconds = 600.f;

	// Angle de départ du soleil, en degrés. -55 = ton réglage actuel (soleil haut au pôle nord).
	UPROPERTY(EditAnywhere, Category = "Voxel|Sky")
	float SunStartAngle = -55.f;

	UPROPERTY(EditAnywhere, Category = "Voxel|Perf")
	int32 MaxMeshPerFrame = 2;

	UPROPERTY(EditAnywhere, Category = "Voxel|Perf")
	int32 MaxPendingGenerations = 8;

	UPROPERTY(EditAnywhere, Category = "Voxel|Save")
	FString WorldName = TEXT("Planet1");

	UPROPERTY(EditAnywhere, Category = "Voxel|Save")
	float AutosaveSeconds = 30.f;
	
	// --- Terraformation (hôte uniquement pour les deux premières) ---
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Voxel|Climate")
	void SetClimateTarget(float Temperature, float Humidity);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Voxel|Climate")
	void AddClimateTarget(float DeltaTemperature, float DeltaHumidity);

	UFUNCTION(BlueprintPure, Category = "Voxel|Climate")
	FClimateState GetClimateState() const { return ClimateState; }

	// Pour tes Blueprints : sons, couleur du ciel, interface...
	UPROPERTY(BlueprintAssignable, Category = "Voxel|Climate")
	FOnClimateChanged OnClimateChanged;

	UPROPERTY(EditAnywhere, Category = "Voxel|Climate") float ClimateStepSeconds = 1.f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Climate") float ClimateStep = 0.02f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Perf") int32 MaxRefreshPerFrame = 1;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Voxel") FPlanetDesc Desc;
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Voxel") int32 PlanetIndex = INDEX_NONE;
	bool IsWorldReady() const { return bWorldStarted; }

	// Atlas de textures, utilisé aussi par le HUD pour dessiner les icônes.
	UTexture2D* GetAtlasTexture() const { return AtlasTexture; }

	uint16 GetBlock(int32 X, int32 Y, int32 Z) const;

	bool IsSolid(int32 X, int32 Y, int32 Z) const
	{
		return Registry->Get(GetBlock(X, Y, Z)).bSolid;
	}

	const FBlockRegistry& GetRegistry() const { return *Registry; }
	const FPlanetParams& GetPlanet() const { return Planet; }

	// Position monde (cm) <-> position en blocs par rapport à CETTE planète.
	FVector WorldToBlocks(const FVector& World) const
	{
		return (World - GetActorLocation()) / VoxelConstants::BlockSize;
	}
	FVector BlocksToWorld(const FVector& Blocks) const
	{
		return GetActorLocation() + Blocks * VoxelConstants::BlockSize;
	}

	// Vrai si ce chunk contient (ou peut contenir) une partie de la planète. Sinon c'est du vide.
	bool ChunkTouchesPlanet(const FIntVector& Coord) const;

	// Vrai si cette position (en blocs) est très loin de la planète : le joueur est perdu.
	bool IsOutOfBounds(const FVector& BlockPos) const
	{
		return (BlockPos - Planet.Center).Size() > Planet.OuterRadius() * 4.0;
	}

	// Vrai si les données de ce bloc sont prêtes (ou si le chunk est dans le vide : rien à attendre).
	bool IsBlockLoaded(int32 X, int32 Y, int32 Z) const;

	// Modifie un bloc LOCALEMENT (données + mesh). En réseau, on passe par MulticastBlockEdit.
	bool SetBlock(int32 X, int32 Y, int32 Z, uint16 Id);

	bool RaycastBlock(const FVector& Origin, const FVector& Dir, double MaxDist,
		FIntVector& OutBlock, FIntVector& OutPlace) const;

	// --- Réseau ---

	// SERVEUR : la modification demandée est-elle cohérente avec l'état du monde ?
	bool CanApplyEdit(int32 X, int32 Y, int32 Z, FName BlockName) const;

	// Appelée par le serveur : s'exécute chez le serveur ET chez tous les clients.
	UFUNCTION(NetMulticast, Reliable)
	void MulticastBlockEdit(int32 X, int32 Y, int32 Z, FName BlockName);

	// --- Rattrapage du monde ---

	// SERVEUR : prépare l'état d'un chunk à envoyer. Renvoie false s'il est identique à la seed.
	bool BuildChunkSyncPayload(const FIntVector& Coord, TArray<uint8>& OutBytes) const;

	// SERVEUR : une demande de client est-elle plausible ? (anti-abus)
	bool IsValidSyncCoord(const FIntVector& Coord) const { return ChunkTouchesPlanet(Coord); }

	// CLIENT : remplace un chunk chargé par la version du serveur.
	void ApplyChunkSync(const FIntVector& Coord, const TArray<uint8>& Bytes);

	// CLIENT : récupère jusqu'à Max chunks à demander au serveur.
	void TakeSyncRequests(int32 Max, TArray<FIntVector>& Out);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	void TryStartWorld();
	void UpdateFocus();
	void LaunchGenerations();
	void CollectGenerated();
	void MeshDirtyChunks();
	void MarkDirtyWithNeighbors(const FIntVector& Coord);
	void RebuildChunk(const FIntVector& Coord);
	void SaveModifiedChunks();
	void QueueSyncIfClient(const FIntVector& Coord);
	void UpdateSun();

	int32 MinDistSqToCenters(const FIntVector& Coord) const;
	bool IsNearCenter(const FIntVector& Coord, int32 Radius) const;

	// Seed envoyée par le serveur. MIN_int32 = "pas encore reçue".
	UPROPERTY(ReplicatedUsing = OnRep_WorldSeed)
	int32 WorldSeed = MIN_int32;

	UFUNCTION()
	void OnRep_WorldSeed();

	TMap<FIntVector, TSharedPtr<FChunkData>> Chunks;

	UPROPERTY()
	TMap<FIntVector, TObjectPtr<UProceduralMeshComponent>> ChunkMeshes;

	UPROPERTY()
	TObjectPtr<UTexture2D> AtlasTexture;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> ChunkMaterialInstance;
	
	UPROPERTY(ReplicatedUsing = OnRep_Climate)
	FClimateState ClimateState;

	UFUNCTION()
	void OnRep_Climate();

	void UpdateClimate(float DeltaSeconds);
	void ApplyClimate();
	bool RefreshChunk(FChunkData& Chunk) const;
	void LoadClimate();
	void SaveClimate() const;

	FClimateState TargetClimate;       // hôte uniquement
	float ClimateTimer = 0.f;
	TArray<FIntVector> RefreshQueue;   // chunks à transformer
	TSet<FIntVector> RefreshQueued;

	TSharedPtr<TQueue<TSharedPtr<FChunkData>, EQueueMode::Mpsc>> Finished;

	TSet<FIntVector> PendingCoords;
	TSet<FIntVector> DirtyMesh;
	TArray<FIntVector> LoadQueue;             // le plus proche est à la FIN

	TArray<FIntVector> Centers;               // chunk de chaque joueur connu (tous sur le serveur)

	TArray<FIntVector> SyncQueue;             // chunks à demander au serveur (client uniquement)
	TSet<FIntVector> SyncQueued;

	// Table des biomes, figée après le chargement et partagée en lecture seule avec les threads.
	TSharedPtr<const FVoxelBiomeTable> Biomes;

	FBlockRegistry* Registry = nullptr;   // appartient au sous-système de données, partagé entre planètes
	FTerrainBlocks TerrainBlocks;
	FPlanetParams Planet;
	FWorldSave Save;
	float AutosaveTimer = 0.f;

	bool bRegistryReady = false;
	bool bWorldStarted = false;
};