#include "ChunkManager.h"
#include "ChunkMesher.h"
#include "ChunkNetCodec.h"
#include "ProceduralMeshComponent.h"
#include "Async/Async.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "VoxelTextureAtlas.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"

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

	// Acteur répliqué : le serveur le synchronise avec les clients (ici, la seed + les RPC).
	bReplicates = true;
	// Toujours "pertinent" : tous les clients doivent le voir, quelle que soit la distance.
	bAlwaysRelevant = true;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
}

void AChunkManager::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AChunkManager, WorldSeed);
}

void AChunkManager::BeginPlay()
{
	Super::BeginPlay();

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
		WorldSeed = Seed;   // répliquée vers les clients
	}

	// Atlas de textures : il doit être construit APRÈS le chargement du registre ET de la sauvegarde
	// (qui peut y ajouter des blocs "manquants"), car il renseigne les cases de chaque bloc.
	AtlasTexture = FVoxelTextureAtlas::Build(FPaths::ProjectDir() / TEXT("Data/Textures"), Registry);
	if (ChunkMaterial && AtlasTexture)
	{
		// Matériau dynamique : le même matériau, mais avec NOTRE atlas dans le paramètre "Atlas".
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

	bRegistryReady = true;
	TryStartWorld();
}

void AChunkManager::OnRep_WorldSeed()
{
	// Chez un client : la seed de l'hôte vient d'arriver.
	TryStartWorld();
}

void AChunkManager::TryStartWorld()
{
	// Deux conditions, dans un ordre quelconque : le registre est chargé (BeginPlay) ET la seed est connue.
	if (bWorldStarted || !bRegistryReady || WorldSeed == MIN_int32) return;

	Seed = WorldSeed;
	bWorldStarted = true;
	UE_LOG(LogTemp, Warning, TEXT("Monde démarré : seed %d, mode réseau %d."), Seed, static_cast<int32>(GetNetMode()));
}

void AChunkManager::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bWorldStarted) return;

	UpdateFocus();
	LaunchGenerations();
	CollectGenerated();
	MeshDirtyChunks();

	// Seul le serveur sauvegarde.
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
	for (const FIntVector& C : Centers)
	{
		if (FMath::Abs(Coord.X - C.X) <= Radius && FMath::Abs(Coord.Y - C.Y) <= Radius) return true;
	}
	return false;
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

			const FVector P = Pawn->GetActorLocation();
			NewCenters.Add(FIntVector(
				FMath::FloorToInt(P.X / ChunkWorld),
				FMath::FloorToInt(P.Y / ChunkWorld),
				FMath::FloorToInt(P.Z / ChunkWorld)));
		}
	}
	if (NewCenters.Num() == 0) NewCenters.Add(FIntVector(0, 0, 0));   // aucun joueur encore : on charge autour de l'origine

	// On ne recalcule que si un joueur a changé de chunk en X ou Y (ou si leur nombre a changé).
	bool bChanged = NewCenters.Num() != Centers.Num();
	if (!bChanged)
	{
		for (int32 i = 0; i < NewCenters.Num(); i++)
		{
			if (NewCenters[i].X != Centers[i].X || NewCenters[i].Y != Centers[i].Y) { bChanged = true; break; }
		}
	}
	Centers = NewCenters;   // toujours à jour (Z compris : sert aux priorités de meshing)
	if (!bChanged) return;

	// --- 1. Chunks voulus : un disque autour de CHAQUE joueur ---
	LoadQueue.Reset();
	TSet<FIntVector> Wanted;
	const int32 R = HorizontalRadius;
	for (const FIntVector& C : Centers)
		for (int32 Z = 0; Z < VerticalChunks; Z++)
			for (int32 DY = -R; DY <= R; DY++)
				for (int32 DX = -R; DX <= R; DX++)
				{
					if (DX * DX + DY * DY > R * R + R) continue;

					const FIntVector Coord(C.X + DX, C.Y + DY, Z);
					if (Chunks.Contains(Coord) || PendingCoords.Contains(Coord)) continue;

					bool bAlready = false;
					Wanted.Add(Coord, &bAlready);   // dédoublonne quand deux joueurs se chevauchent
					if (!bAlready) LoadQueue.Add(Coord);
				}

	// Tri décroissant : Pop() retire le dernier, donc le chunk le plus proche d'UN joueur.
	LoadQueue.Sort([this](const FIntVector& A, const FIntVector& B)
		{
			return MinDistSqToCenters(A) > MinDistSqToCenters(B);
		});

	// --- 2. Déchargement : seulement ce qui est loin de TOUS les joueurs ---
	const int32 UnloadR = HorizontalRadius + 1;
	TArray<FIntVector> ToRemove;
	for (TPair<FIntVector, TSharedPtr<FChunkData>>& Pair : Chunks)
	{
		if (IsNearCenter(Pair.Key, UnloadR)) continue;

		// Un client ne sauvegarde jamais : il peut jeter un chunk modifié, car le serveur
		// le lui renverra s'il revient. Le serveur, lui, l'écrit sur disque d'abord.
		if (Pair.Value->bModified && GetNetMode() != NM_Client)
		{
			if (!Save.SaveChunk(*Pair.Value, Registry)) continue;   // échec : on le garde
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

		TSharedPtr<TQueue<TSharedPtr<FChunkData>, EQueueMode::Mpsc>> Out = Finished;
		const int32 SeedCopy = Seed;
		const FTerrainBlocks TB = TerrainBlocks;

		// Sur un client, Save n'est jamais ouvert : bFromDisk reste faux.
		const bool bFromDisk = Save.Has(Coord);
		const TSharedPtr<const TArray<uint16>> Table = Save.GetLoadTable();
		const FString SaveDir = Save.GetDir();

		AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask,
			[Out, Coord, SeedCopy, TB, bFromDisk, Table, SaveDir]()
			{
				TSharedPtr<FChunkData> NewChunk;
				if (bFromDisk)
				{
					NewChunk = FWorldSave::LoadChunkFile(SaveDir, Coord, *Table);
				}
				if (!NewChunk.IsValid())
				{
					NewChunk = MakeShared<FChunkData>(Coord);
					ChunkGenerator::Generate(*NewChunk, SeedCopy, TB);
				}
				Out->Enqueue(NewChunk);
			});
	}
}

void AChunkManager::CollectGenerated()
{
	if (!Finished.IsValid()) return;

	const int32 UnloadR = HorizontalRadius + 1;

	TSharedPtr<FChunkData> Done;
	while (Finished->Dequeue(Done))
	{
		const FIntVector Coord = Done->Coord;
		PendingCoords.Remove(Coord);

		if (Chunks.Contains(Coord)) continue;               // créé entre-temps (SetBlock) : il contient des modifications
		if (!IsNearCenter(Coord, UnloadR)) continue;        // plus près d'aucun joueur : on jette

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
	if (ChunkCoord.Z < 0 || ChunkCoord.Z >= VerticalChunks) return true;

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
			ChunkGenerator::Generate(*Chunk, Seed, TerrainBlocks);
		}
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
	if (Id == FBlockRegistry::InvalidId) return false;   // bloc inconnu du serveur

	const uint16 Current = GetBlock(X, Y, Z);
	if (Id == BlockIds::Air) return Current != BlockIds::Air;   // casser : il faut un bloc à casser
	return Current == BlockIds::Air;                            // poser : la case doit être libre
}

void AChunkManager::MulticastBlockEdit_Implementation(int32 X, int32 Y, int32 Z, FName BlockName)
{
	if (!bWorldStarted) return;

	// Chaque machine traduit le NOM en SON numéro de bloc.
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
	// Un client n'a pas de dossier de monde ouvert : il ne doit surtout jamais écrire.
	if (GetNetMode() == NM_Client) return;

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

		// Déchargé entre-temps (le joueur s'est éloigné) : inutile de le demander.
		if (Chunks.Contains(Coord)) Out.Add(Coord);
	}
}

bool AChunkManager::BuildChunkSyncPayload(const FIntVector& Coord, TArray<uint8>& OutBytes) const
{
	TSharedPtr<FChunkData> Chunk;

	if (const TSharedPtr<FChunkData>* Found = Chunks.Find(Coord))
	{
		// En mémoire : différent de la seed s'il est modifié depuis la dernière sauvegarde,
		// ou s'il a déjà une sauvegarde (bModified repasse à faux après une sauvegarde).
		if ((*Found)->bModified || Save.Has(Coord)) Chunk = *Found;
	}
	else if (Save.Has(Coord))
	{
		// Pas chargé chez le serveur (le client est peut-être en avance sur lui) : on lit le disque.
		Chunk = FWorldSave::LoadChunkFile(Save.GetDir(), Coord, *Save.GetLoadTable());
	}

	if (!Chunk.IsValid()) return false;   // identique à la seed : rien à envoyer

	ChunkNetCodec::Encode(*Chunk, Registry, OutBytes);
	return true;
}

void AChunkManager::ApplyChunkSync(const FIntVector& Coord, const TArray<uint8>& Bytes)
{
	// Déchargé entre la demande et la réponse : on ignore.
	if (!Chunks.Contains(Coord)) return;

	TSharedPtr<FChunkData> NewChunk = ChunkNetCodec::Decode(Bytes, Coord, Registry);
	if (!NewChunk.IsValid()) return;

	Chunks.Add(Coord, NewChunk);   // remplace l'ancien : le serveur fait foi (bModified = false)
	MarkDirtyWithNeighbors(Coord);
}