#include "ChunkManager.h"
#include "ChunkMesher.h"
#include "ChunkNetCodec.h"
#include "VoxelTextureAtlas.h"
#include "VoxelClimate.h"
#include "ProceduralMeshComponent.h"
#include "Async/Async.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Engine/World.h"
#include "Engine/Texture2D.h"
#include "Engine/DirectionalLight.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/GameStateBase.h"
#include "Kismet/GameplayStatics.h"

namespace
{
	const FIntVector NeighborOffsets[6] =
	{
		FIntVector(1, 0, 0), FIntVector(-1, 0, 0), FIntVector(0, 1, 0),
		FIntVector(0, -1, 0), FIntVector(0, 0, 1), FIntVector(0, 0, -1)
	};

	int32 DistSq(const FIntVector& A, const FIntVector& B)
	{
		const FIntVector D = A - B;
		return D.X * D.X + D.Y * D.Y + D.Z * D.Z;
	}
}

AChunkManager::AChunkManager()
{
	PrimaryActorTick.bCanEverTick = true;

	bReplicates = true;
	bAlwaysRelevant = true;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
}

void AChunkManager::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AChunkManager, WorldSeed);
	DOREPLIFETIME(AChunkManager, ClimateState);
	DOREPLIFETIME_CONDITION(AChunkManager, Desc, COND_InitialOnly);
	DOREPLIFETIME_CONDITION(AChunkManager, PlanetIndex, COND_InitialOnly);
}

void AChunkManager::BeginPlay()
{
	Super::BeginPlay();

	if (PlanetIndex != INDEX_NONE)
	{
		Seed = Desc.Seed;
		PlanetRadius = Desc.Radius;
		PlanetAmplitude = Desc.Amplitude;
		TemperatureBase = Desc.Temperature;
		HumidityBase = Desc.Humidity;
		PlanetNoiseScale = Desc.NoiseScale;
		PlanetOctaves = Desc.Octaves;
		ClimateScale = Desc.ClimateScale;
	}

	Finished = MakeShared<TQueue<TSharedPtr<FChunkData>, EQueueMode::Mpsc>>();

	// Blocs depuis Content/Data/Blocks/*.json (hôte ET clients : mêmes fichiers requis).
	const FString BlocksDir = FPaths::ProjectContentDir() / TEXT("Data/Blocks");
	if (Registry.LoadFromDirectory(BlocksDir) == 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("Aucun bloc trouvé dans %s : blocs par défaut utilisés."), *BlocksDir);
		Registry.RegisterDefaults();
	}

	// SEUL le serveur (ou le jeu solo) ouvre le monde sauvegardé et décide de la seed.
	if (GetNetMode() != NM_Client)
	{
		const FString SaveDir = FPaths::ProjectSavedDir() / TEXT("Worlds") / WorldName;
		const int32 DiskSeed = Save.Open(SaveDir, Registry, Seed);
		if (DiskSeed != Seed)
		{
			UE_LOG(LogTemp, Warning, TEXT("Seed du monde sauvegardé (%d) utilisée à la place de %d."), DiskSeed, Seed);
			Seed = DiskSeed;
		}
		WorldSeed = Seed;
		LoadClimate();
	}

	// Atlas de textures : APRÈS le registre et la sauvegarde (qui peut y ajouter des blocs "manquants").
	AtlasTexture = FVoxelTextureAtlas::Build(FPaths::ProjectContentDir() / TEXT("Data/Textures"), Registry);
	if (ChunkMaterial && AtlasTexture)
	{
		ChunkMaterialInstance = UMaterialInstanceDynamic::Create(ChunkMaterial, this);
		ChunkMaterialInstance->SetTextureParameterValue(TEXT("Atlas"), AtlasTexture);
	}

	TerrainBlocks.Stone = Registry.FindId(FName(TEXT("base:stone")));
	TerrainBlocks.Dirt = Registry.FindId(FName(TEXT("base:dirt")));
	TerrainBlocks.Grass = Registry.FindId(FName(TEXT("base:grass")));
	if (TerrainBlocks.Stone == FBlockRegistry::InvalidId || TerrainBlocks.Dirt == FBlockRegistry::InvalidId
		|| TerrainBlocks.Grass == FBlockRegistry::InvalidId)
	{
		UE_LOG(LogTemp, Error, TEXT("base:stone, base:dirt ou base:grass manquant : le terrain sera incorrect."));
	}

	// Biomes : lus depuis Content/Data/Biomes/*.json, puis figés (la table ne change plus).
	TSharedRef<FVoxelBiomeTable> BiomeTable = MakeShared<FVoxelBiomeTable>();
	if (BiomeTable->LoadFromDirectory(FPaths::ProjectContentDir() / TEXT("Data/Biomes")) == 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("Aucun biome trouvé : biome par défaut utilisé."));
		BiomeTable->RegisterDefaults();
	}
	BiomeTable->ResolveBlocks(Registry, TerrainBlocks.Grass, TerrainBlocks.Dirt);
	Biomes = BiomeTable;

	// Forme de la planète : centrée sur l'origine du monde.
	Planet.Center = FVector::ZeroVector;
	Planet.Radius = PlanetRadius;
	Planet.Amplitude = PlanetAmplitude;
	Planet.NoiseScale = PlanetNoiseScale;
	Planet.Octaves = FMath::Clamp(PlanetOctaves, 1, 8);

	Planet.TempBase = TemperatureBase;
	Planet.TempLatitude = TemperatureLatitude;
	Planet.TempNoise = TemperatureNoise;
	Planet.HumidityBase = HumidityBase;
	Planet.HumidityNoise = HumidityNoise;
	Planet.ClimateScale = ClimateScale;

	bRegistryReady = true;
	TryStartWorld();
}

void AChunkManager::OnRep_WorldSeed()
{
	TryStartWorld();
}

void AChunkManager::TryStartWorld()
{
	if (bWorldStarted || !bRegistryReady || WorldSeed == MIN_int32) return;

	Seed = WorldSeed;
	Planet.TempOffset = ClimateState.TempOffset;
	Planet.HumidityOffset = ClimateState.HumidityOffset;
	bWorldStarted = true;
	UE_LOG(LogTemp, Warning, TEXT("Monde démarré : seed %d, planète de rayon %.0f, mode réseau %d."),
		Seed, Planet.Radius, static_cast<int32>(GetNetMode()));
}

void AChunkManager::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UpdateSun();
	if (!bWorldStarted) return;

	UpdateFocus();
	LaunchGenerations();
	CollectGenerated();
	UpdateClimate(DeltaSeconds);
	MeshDirtyChunks();

	if (GetNetMode() != NM_Client && AutosaveSeconds > 0.f)
	{
		AutosaveTimer += DeltaSeconds;
		if (AutosaveTimer >= AutosaveSeconds)
		{
			AutosaveTimer = 0.f;
			SaveModifiedChunks();
		}
	}
}

int32 AChunkManager::MinDistSqToCenters(const FIntVector& Coord) const
{
	int32 Best = MAX_int32;
	for (const FIntVector& C : Centers) Best = FMath::Min(Best, DistSq(Coord, C));
	return Best;
}

bool AChunkManager::IsNearCenter(const FIntVector& Coord, int32 Radius) const
{
	// Cube de chunks autour de chaque joueur, dans les 3 dimensions.
	for (const FIntVector& C : Centers)
	{
		if (FMath::Abs(Coord.X - C.X) <= Radius
			&& FMath::Abs(Coord.Y - C.Y) <= Radius
			&& FMath::Abs(Coord.Z - C.Z) <= Radius) return true;
	}
	return false;
}

bool AChunkManager::ChunkTouchesPlanet(const FIntVector& Coord) const
{
	using namespace VoxelConstants;

	// Le chunk est dans une sphère de rayon "demi-diagonale" autour de son centre.
	// S'il est entièrement au-delà du rayon extérieur de la planète, c'est du vide.
	const double Half = ChunkSize * 0.5;
	const FVector Center(Coord.X * ChunkSize + Half, Coord.Y * ChunkSize + Half, Coord.Z * ChunkSize + Half);
	const double Dist = (Center - Planet.Center).Size();
	return Dist - Half * 1.7320508 <= Planet.OuterRadius();
}

void AChunkManager::UpdateFocus()
{
	using namespace VoxelConstants;
	const double ChunkWorld = ChunkSize * BlockSize;

	// Chunk de chaque joueur. Le serveur connaît tous les contrôleurs, un client seulement le sien.
	TArray<FIntVector> NewCenters;
	if (UWorld* World = GetWorld())
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			const APlayerController* PC = It->Get();
			const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
			if (!Pawn) continue;

			const FVector P = Pawn->GetActorLocation() - GetActorLocation();
			NewCenters.Add(FIntVector(
				FMath::FloorToInt(P.X / ChunkWorld),
				FMath::FloorToInt(P.Y / ChunkWorld),
				FMath::FloorToInt(P.Z / ChunkWorld)));
		}
	}
	if (NewCenters.Num() == 0) NewCenters.Add(FIntVector(0, 0, 0));

	// On ne recalcule que si un joueur a changé de chunk (dans n'importe quel axe) ou si leur nombre a changé.
	bool bChanged = NewCenters.Num() != Centers.Num();
	if (!bChanged)
	{
		for (int32 i = 0; i < NewCenters.Num(); i++)
		{
			if (NewCenters[i] != Centers[i]) { bChanged = true; break; }
		}
	}
	Centers = NewCenters;
	if (!bChanged) return;

	// --- 1. Chunks voulus : une sphère autour de CHAQUE joueur, limitée à ceux qui touchent la planète ---
	LoadQueue.Reset();
	TSet<FIntVector> Wanted;
	const int32 R = LoadRadius;
	for (const FIntVector& C : Centers)
		for (int32 DZ = -R; DZ <= R; DZ++)
			for (int32 DY = -R; DY <= R; DY++)
				for (int32 DX = -R; DX <= R; DX++)
				{
					if (DX * DX + DY * DY + DZ * DZ > R * R + R) continue;

					const FIntVector Coord(C.X + DX, C.Y + DY, C.Z + DZ);
					if (!ChunkTouchesPlanet(Coord)) continue;   // le vide n'est jamais alloué
					if (Chunks.Contains(Coord) || PendingCoords.Contains(Coord)) continue;

					bool bAlready = false;
					Wanted.Add(Coord, &bAlready);
					if (!bAlready) LoadQueue.Add(Coord);
				}

	// Tri décroissant : Pop() retire le dernier, donc le chunk le plus proche d'UN joueur.
	LoadQueue.Sort([this](const FIntVector& A, const FIntVector& B)
		{
			return MinDistSqToCenters(A) > MinDistSqToCenters(B);
		});

	// --- 2. Déchargement : seulement ce qui est loin de TOUS les joueurs ---
	const int32 UnloadR = LoadRadius + 1;
	TArray<FIntVector> ToRemove;
	for (TPair<FIntVector, TSharedPtr<FChunkData>>& Pair : Chunks)
	{
		if (IsNearCenter(Pair.Key, UnloadR)) continue;

		// Un client ne sauvegarde jamais : le serveur lui renverra le chunk s'il revient.
		// Le serveur, lui, l'écrit sur disque d'abord.
		if (Pair.Value->bModified && GetNetMode() != NM_Client)
		{
			if (!Save.SaveChunk(*Pair.Value, Registry)) continue;
			Pair.Value->bModified = false;
		}
		ToRemove.Add(Pair.Key);
	}

	for (const FIntVector& K : ToRemove)
	{
		TObjectPtr<UProceduralMeshComponent>* Comp = ChunkMeshes.Find(K);
		if (Comp && *Comp) (*Comp)->DestroyComponent();
		ChunkMeshes.Remove(K);

		Chunks.Remove(K);
		DirtyMesh.Remove(K);

		for (const FIntVector& Offset : NeighborOffsets)
		{
			if (Chunks.Contains(K + Offset)) DirtyMesh.Add(K + Offset);
		}
	}
}

void AChunkManager::LaunchGenerations()
{
	while (PendingCoords.Num() < MaxPendingGenerations && LoadQueue.Num() > 0)
	{
		const FIntVector Coord = LoadQueue.Pop();

		if (Chunks.Contains(Coord) || PendingCoords.Contains(Coord)) continue;
		PendingCoords.Add(Coord);

		// Tout ce que la tâche emporte est une copie : elle n'accède jamais à "this".
		TSharedPtr<TQueue<TSharedPtr<FChunkData>, EQueueMode::Mpsc>> Out = Finished;
		const int32 SeedCopy = Seed;
		const FTerrainBlocks TB = TerrainBlocks;
		const FPlanetParams PL = Planet;
		const TSharedPtr<const FVoxelBiomeTable> BT = Biomes;   // copie partagée, lecture seule

		// Sur un client, Save n'est jamais ouvert : bFromDisk reste faux.
		const bool bFromDisk = Save.Has(Coord);
		const TSharedPtr<const TArray<uint16>> Table = Save.GetLoadTable();
		const FString SaveDir = Save.GetDir();

		AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask,
			[Out, Coord, SeedCopy, TB, PL, BT, bFromDisk, Table, SaveDir]()
			{
				TSharedPtr<FChunkData> NewChunk;
				if (bFromDisk)
				{
					NewChunk = FWorldSave::LoadChunkFile(SaveDir, Coord, *Table);
				}
				if (!NewChunk.IsValid())
				{
					NewChunk = MakeShared<FChunkData>(Coord);
					ChunkGenerator::Generate(*NewChunk, SeedCopy, TB, PL, *BT);
				}
				Out->Enqueue(NewChunk);
			});
	}
}

void AChunkManager::CollectGenerated()
{
	if (!Finished.IsValid()) return;

	const int32 UnloadR = LoadRadius + 1;

	TSharedPtr<FChunkData> Done;
	while (Finished->Dequeue(Done))
	{
		const FIntVector Coord = Done->Coord;
		PendingCoords.Remove(Coord);

		if (Chunks.Contains(Coord)) continue;               // créé entre-temps (SetBlock)
		if (!IsNearCenter(Coord, UnloadR)) continue;        // plus près d'aucun joueur : on jette

		RefreshChunk(*Done);   // chunk lu sur disque, ou climat changé pendant la génération
		Chunks.Add(Coord, Done);
		QueueSyncIfClient(Coord);   // un client demande au serveur si ce chunk a été modifié
		MarkDirtyWithNeighbors(Coord);
	}
}

void AChunkManager::MarkDirtyWithNeighbors(const FIntVector& Coord)
{
	DirtyMesh.Add(Coord);
	for (const FIntVector& Offset : NeighborOffsets)
	{
		const FIntVector N = Coord + Offset;
		if (Chunks.Contains(N)) DirtyMesh.Add(N);
	}
}

void AChunkManager::MeshDirtyChunks()
{
	for (int32 n = 0; n < MaxMeshPerFrame && DirtyMesh.Num() > 0; n++)
	{
		FIntVector Best(0, 0, 0);
		int32 BestDist = MAX_int32;
		for (const FIntVector& C : DirtyMesh)
		{
			const int32 D = MinDistSqToCenters(C);
			if (D < BestDist) { BestDist = D; Best = C; }
		}

		DirtyMesh.Remove(Best);
		RebuildChunk(Best);
	}
}

void AChunkManager::RebuildChunk(const FIntVector& Coord)
{
	const TSharedPtr<FChunkData>* Found = Chunks.Find(Coord);
	if (!Found) return;

	FChunkNeighbors Neighbors;
	for (int32 i = 0; i < 6; i++)
	{
		const TSharedPtr<FChunkData>* Nb = Chunks.Find(Coord + NeighborOffsets[i]);
		Neighbors.Data[i] = Nb ? Nb->Get() : nullptr;
	}

	FChunkMeshData Mesh;
	ChunkMesher::Build(**Found, Neighbors, Registry, Mesh);

	TObjectPtr<UProceduralMeshComponent>* Existing = ChunkMeshes.Find(Coord);
	UProceduralMeshComponent* Comp = Existing ? Existing->Get() : nullptr;

	if (Mesh.Vertices.Num() == 0)
	{
		if (Comp) Comp->ClearMeshSection(0);
		(*Found)->bNeedsRemesh = false;
		return;
	}

	if (!Comp)
	{
		Comp = NewObject<UProceduralMeshComponent>(this);
		Comp->AttachToComponent(GetRootComponent(), FAttachmentTransformRules::KeepRelativeTransform);
		Comp->RegisterComponent();
		Comp->SetRelativeLocation(
			FVector(Coord.X, Coord.Y, Coord.Z) * VoxelConstants::ChunkSize * VoxelConstants::BlockSize);
		ChunkMeshes.Add(Coord, Comp);
	}

	Comp->CreateMeshSection(0, Mesh.Vertices, Mesh.Triangles, Mesh.Normals,
		Mesh.UV0, Mesh.Colors, TArray<FProcMeshTangent>(), false);

	UMaterialInterface* Mat = ChunkMaterialInstance
		? static_cast<UMaterialInterface*>(ChunkMaterialInstance)
		: ChunkMaterial.Get();
	Comp->SetMaterial(0, Mat);

	(*Found)->bNeedsRemesh = false;
}

uint16 AChunkManager::GetBlock(int32 X, int32 Y, int32 Z) const
{
	using namespace VoxelConstants;

	const FIntVector ChunkCoord(X >> ChunkSizeBits, Y >> ChunkSizeBits, Z >> ChunkSizeBits);
	const TSharedPtr<FChunkData>* Found = Chunks.Find(ChunkCoord);
	if (!Found) return BlockIds::Air;

	return (*Found)->Get(X & ChunkSizeMask, Y & ChunkSizeMask, Z & ChunkSizeMask);
}

bool AChunkManager::IsBlockLoaded(int32 X, int32 Y, int32 Z) const
{
	using namespace VoxelConstants;

	const FIntVector ChunkCoord(X >> ChunkSizeBits, Y >> ChunkSizeBits, Z >> ChunkSizeBits);

	// Hors de la planète, il n'y a rien à attendre : c'est du vide.
	if (!ChunkTouchesPlanet(ChunkCoord)) return true;

	return Chunks.Contains(ChunkCoord);
}

bool AChunkManager::SetBlock(int32 X, int32 Y, int32 Z, uint16 Id)
{
	using namespace VoxelConstants;

	const FIntVector ChunkCoord(X >> ChunkSizeBits, Y >> ChunkSizeBits, Z >> ChunkSizeBits);

	TSharedPtr<FChunkData> Chunk;
	bool bCreated = false;

	if (const TSharedPtr<FChunkData>* Found = Chunks.Find(ChunkCoord))
	{
		Chunk = *Found;
	}
	else
	{
		if (Id == BlockIds::Air) return false;

		if (Save.Has(ChunkCoord))
		{
			Chunk = FWorldSave::LoadChunkFile(Save.GetDir(), ChunkCoord, *Save.GetLoadTable());
		}
		if (!Chunk.IsValid())
		{
			Chunk = MakeShared<FChunkData>(ChunkCoord);
			ChunkGenerator::Generate(*Chunk, Seed, TerrainBlocks, Planet, *Biomes);
		}
		RefreshChunk(*Chunk);
		Chunks.Add(ChunkCoord, Chunk);
		bCreated = true;
		QueueSyncIfClient(ChunkCoord);   // créé à partir de la seed : le serveur a peut-être d'autres modifications
	}

	const int32 LX = X & ChunkSizeMask;
	const int32 LY = Y & ChunkSizeMask;
	const int32 LZ = Z & ChunkSizeMask;

	if (!bCreated && Chunk->Get(LX, LY, LZ) == Id) return false;
	Chunk->Set(LX, LY, LZ, Id);

	RebuildChunk(ChunkCoord);

	if (bCreated)
	{
		for (const FIntVector& Offset : NeighborOffsets)
		{
			RebuildChunk(ChunkCoord + Offset);
		}
	}
	else
	{
		if (LX == 0)             RebuildChunk(ChunkCoord + FIntVector(-1, 0, 0));
		if (LX == ChunkSize - 1) RebuildChunk(ChunkCoord + FIntVector(1, 0, 0));
		if (LY == 0)             RebuildChunk(ChunkCoord + FIntVector(0, -1, 0));
		if (LY == ChunkSize - 1) RebuildChunk(ChunkCoord + FIntVector(0, 1, 0));
		if (LZ == 0)             RebuildChunk(ChunkCoord + FIntVector(0, 0, -1));
		if (LZ == ChunkSize - 1) RebuildChunk(ChunkCoord + FIntVector(0, 0, 1));
	}

	return true;
}

bool AChunkManager::CanApplyEdit(int32 X, int32 Y, int32 Z, FName BlockName) const
{
	const uint16 Id = Registry.FindId(BlockName);
	if (Id == FBlockRegistry::InvalidId) return false;

	const uint16 Current = GetBlock(X, Y, Z);
	if (Id == BlockIds::Air) return Current != BlockIds::Air;
	return Current == BlockIds::Air;
}

void AChunkManager::MulticastBlockEdit_Implementation(int32 X, int32 Y, int32 Z, FName BlockName)
{
	if (!bWorldStarted) return;

	const uint16 Id = Registry.FindId(BlockName);
	if (Id == FBlockRegistry::InvalidId)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("Bloc '%s' reçu par le réseau mais inconnu ici : mêmes fichiers de blocs chez l'hôte et le client ?"),
			*BlockName.ToString());
		return;
	}

	SetBlock(X, Y, Z, Id);
}

bool AChunkManager::RaycastBlock(const FVector& Origin, const FVector& Dir, double MaxDist,
	FIntVector& OutBlock, FIntVector& OutPlace) const
{
	const double O[3] = { Origin.X, Origin.Y, Origin.Z };
	const double D[3] = { Dir.X, Dir.Y, Dir.Z };

	int32 Cell[3], Prev[3], Step[3];
	double TMax[3], TDelta[3];

	for (int32 a = 0; a < 3; a++)
	{
		Cell[a] = FMath::FloorToInt(O[a]);
		Prev[a] = Cell[a];

		if (D[a] > 0.0)
		{
			Step[a] = 1;
			TDelta[a] = 1.0 / D[a];
			TMax[a] = (Cell[a] + 1 - O[a]) / D[a];
		}
		else if (D[a] < 0.0)
		{
			Step[a] = -1;
			TDelta[a] = -1.0 / D[a];
			TMax[a] = (Cell[a] - O[a]) / D[a];
		}
		else
		{
			Step[a] = 0;
			TDelta[a] = TMax[a] = TNumericLimits<double>::Max();
		}
	}

	double T = 0.0;
	while (T <= MaxDist)
	{
		if (IsSolid(Cell[0], Cell[1], Cell[2]))
		{
			OutBlock = FIntVector(Cell[0], Cell[1], Cell[2]);
			OutPlace = FIntVector(Prev[0], Prev[1], Prev[2]);
			return true;
		}

		Prev[0] = Cell[0]; Prev[1] = Cell[1]; Prev[2] = Cell[2];
		int32 a;
		if (TMax[0] < TMax[1]) a = (TMax[0] < TMax[2]) ? 0 : 2;
		else                   a = (TMax[1] < TMax[2]) ? 1 : 2;

		T = TMax[a];
		Cell[a] += Step[a];
		TMax[a] += TDelta[a];
	}
	return false;
}

void AChunkManager::SaveModifiedChunks()
{
	// Un client n'a pas de dossier de monde ouvert : il ne doit jamais écrire.
	if (GetNetMode() == NM_Client) return;
	SaveClimate();

	int32 Saved = 0;
	for (TPair<FIntVector, TSharedPtr<FChunkData>>& Pair : Chunks)
	{
		FChunkData& Chunk = *Pair.Value;
		if (!Chunk.bModified) continue;

		if (Save.SaveChunk(Chunk, Registry))
		{
			Chunk.bModified = false;
			Saved++;
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("Échec de la sauvegarde du chunk %s"), *Pair.Key.ToString());
		}
	}
	if (Saved > 0) UE_LOG(LogTemp, Log, TEXT("%d chunk(s) sauvegardé(s)."), Saved);
}

void AChunkManager::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	SaveModifiedChunks();
	Super::EndPlay(EndPlayReason);
}

void AChunkManager::QueueSyncIfClient(const FIntVector& Coord)
{
	if (GetNetMode() != NM_Client) return;

	bool bAlready = false;
	SyncQueued.Add(Coord, &bAlready);
	if (!bAlready) SyncQueue.Add(Coord);
}

void AChunkManager::TakeSyncRequests(int32 Max, TArray<FIntVector>& Out)
{
	while (Out.Num() < Max && SyncQueue.Num() > 0)
	{
		const FIntVector Coord = SyncQueue[0];
		SyncQueue.RemoveAt(0);
		SyncQueued.Remove(Coord);

		// Déchargé entre-temps : inutile de le demander.
		if (Chunks.Contains(Coord)) Out.Add(Coord);
	}
}

bool AChunkManager::BuildChunkSyncPayload(const FIntVector& Coord, TArray<uint8>& OutBytes) const
{
	TSharedPtr<FChunkData> Chunk;

	if (const TSharedPtr<FChunkData>* Found = Chunks.Find(Coord))
	{
		if ((*Found)->bModified || Save.Has(Coord)) Chunk = *Found;
	}
	else if (Save.Has(Coord))
	{
		Chunk = FWorldSave::LoadChunkFile(Save.GetDir(), Coord, *Save.GetLoadTable());
		if (Chunk.IsValid()) RefreshChunk(*Chunk);
	}

	if (!Chunk.IsValid()) return false;   // identique à la seed : rien à envoyer

	ChunkNetCodec::Encode(*Chunk, Registry, OutBytes);
	return true;
}

void AChunkManager::ApplyChunkSync(const FIntVector& Coord, const TArray<uint8>& Bytes)
{
	if (!Chunks.Contains(Coord)) return;

	TSharedPtr<FChunkData> NewChunk = ChunkNetCodec::Decode(Bytes, Coord, Registry);
	if (!NewChunk.IsValid()) return;

	RefreshChunk(*NewChunk);
	Chunks.Add(Coord, NewChunk);   // remplace l'ancien : le serveur fait foi
	MarkDirtyWithNeighbors(Coord);
}

void AChunkManager::UpdateSun()
{
	if (DayLengthSeconds <= 0.f) return;

	// Soleil : trouvé une seule fois si le champ est vide.
	if (!Sun)
	{
		Sun = UGameplayStatics::GetActorOfClass(this, ADirectionalLight::StaticClass());
		if (!Sun) return;
	}

	// Horloge commune : le temps serveur est synchronisé chez tous les clients.
	const AGameStateBase* GS = GetWorld() ? GetWorld()->GetGameState() : nullptr;
	if (!GS) return;

	const double T = GS->GetServerWorldTimeSeconds();
	const double Angle = FMath::DegreesToRadians(
		SunStartAngle + FMath::Fmod(T / DayLengthSeconds, 1.0) * 360.0);

	// Une lumière directionnelle éclaire le long de son axe X : la direction tourne
	// dans le plan X-Z, autour de l'axe Y. Les pôles Y restent donc au crépuscule en permanence.
	const FVector Dir(FMath::Cos(Angle), 0.0, FMath::Sin(Angle));
	Sun->SetActorRotation(FRotationMatrix::MakeFromX(Dir).ToQuat());
}

FString AChunkManager::GetBiomeNameAt(FVector WorldLocation) const
{
	if (!bWorldStarted || !Biomes.IsValid()) return TEXT("?");

	const FVector Rel = WorldToBlocks(WorldLocation) - Planet.Center;
	double Temp, Hum;
	VoxelClimate::Sample(Rel.GetSafeNormal(), Planet, Seed, Temp, Hum);
	return Biomes->Select(Temp, Hum).DisplayName;
}

void AChunkManager::GetClimateAt(FVector WorldLocation, float& Temperature, float& Humidity) const
{
	const FVector Rel = WorldToBlocks(WorldLocation) - Planet.Center;
	double Temp = 0.0, Hum = 0.0;
	VoxelClimate::Sample(Rel.GetSafeNormal(), Planet, Seed, Temp, Hum);
	Temperature = static_cast<float>(Temp);
	Humidity = static_cast<float>(Hum);
}
