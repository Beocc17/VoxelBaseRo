#include "ChunkManager.h"
#include "ChunkGenerator.h"
#include "ChunkMesher.h"
#include "ProceduralMeshComponent.h"
#include "Async/Async.h"
#include "Kismet/GameplayStatics.h"
#include "GameFramework/Pawn.h"
#include "Misc/Paths.h"

namespace
{
	// Décalages vers les 6 voisins, dans le même ordre que FChunkNeighbors.
	const FIntVector NeighborOffsets[6] =
	{
		FIntVector(1, 0, 0), FIntVector(-1, 0, 0), FIntVector(0, 1, 0),
		FIntVector(0, -1, 0), FIntVector(0, 0, 1), FIntVector(0, 0, -1)
	};

	// Distance au carré entre deux coordonnées de chunk (pour trier du plus proche au plus loin).
	int32 DistSq(const FIntVector& A, const FIntVector& B)
	{
		const FIntVector D = A - B;
		return D.X * D.X + D.Y * D.Y + D.Z * D.Z;
	}
}

AChunkManager::AChunkManager()
{
	// On a maintenant besoin du Tick : c'est lui qui pilote le chargement.
	PrimaryActorTick.bCanEverTick = true;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
}

void AChunkManager::BeginPlay()
{
	Super::BeginPlay();

	Finished = MakeShared<TQueue<TSharedPtr<FChunkData>, EQueueMode::Mpsc>>();
	bHasCenter = false;

	// Charge les blocs depuis Content/Data/Blocks/*.json.
	const FString BlocksDir = FPaths::ProjectContentDir() / TEXT("Data/Blocks");
	if (Registry.LoadFromDirectory(BlocksDir) == 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("Aucun bloc trouvé dans %s : blocs par défaut utilisés."), *BlocksDir);
		Registry.RegisterDefaults();
	}

	// Ouvre le monde sauvegardé. La seed du disque prime : sinon le terrain généré
    // ne correspondrait plus aux chunks déjà sauvegardés.
	const FString SaveDir = FPaths::ProjectSavedDir() / TEXT("Worlds") / WorldName;
	const int32 WorldSeed = Save.Open(SaveDir, Registry, Seed);
	if (WorldSeed != Seed)
	{
		UE_LOG(LogTemp, Warning, TEXT("Seed du monde sauvegardé (%d) utilisée à la place de %d."), WorldSeed, Seed);
		Seed = WorldSeed;
	}

	// Résout les numéros utilisés par le terrain, une fois pour toutes.
	TerrainBlocks.Stone = Registry.FindId(FName(TEXT("base:stone")));
	TerrainBlocks.Dirt = Registry.FindId(FName(TEXT("base:dirt")));
	TerrainBlocks.Grass = Registry.FindId(FName(TEXT("base:grass")));
	if (TerrainBlocks.Stone == FBlockRegistry::InvalidId || TerrainBlocks.Dirt == FBlockRegistry::InvalidId
		|| TerrainBlocks.Grass == FBlockRegistry::InvalidId)
	{
		UE_LOG(LogTemp, Error, TEXT("base:stone, base:dirt ou base:grass manquant : le terrain sera incorrect."));
	}
}

void AChunkManager::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	UpdateFocus();
	LaunchGenerations();
	CollectGenerated();
	MeshDirtyChunks();

	if (AutosaveSeconds > 0.f)
	{
		AutosaveTimer += DeltaSeconds;
		if (AutosaveTimer >= AutosaveSeconds)
		{
			AutosaveTimer = 0.f;
			SaveModifiedChunks();
		}
	}
}

void AChunkManager::UpdateFocus()
{
	using namespace VoxelConstants;

	// Chunk du joueur. Sans pawn (ex. test sans joueur), on charge autour de (0,0,0).
	FIntVector Center(0, 0, 0);
	if (const APawn* Pawn = UGameplayStatics::GetPlayerPawn(this, 0))
	{
		const FVector P = Pawn->GetActorLocation();
		const double ChunkWorld = ChunkSize * BlockSize;   // taille d'un chunk en cm
		Center = FIntVector(
			FMath::FloorToInt(P.X / ChunkWorld),
			FMath::FloorToInt(P.Y / ChunkWorld),
			FMath::FloorToInt(P.Z / ChunkWorld));
	}

	// On ne recalcule que si le joueur a changé de chunk en X ou Y (le reste est coûteux).
	const bool bMovedXY = !bHasCenter || Center.X != CurrentCenter.X || Center.Y != CurrentCenter.Y;
	CurrentCenter = Center;
	if (!bMovedXY) return;
	bHasCenter = true;

	// --- 1. Chunks voulus : un disque autour du joueur, sur toute la bande verticale ---
	LoadQueue.Reset();
	const int32 R = HorizontalRadius;
	for (int32 Z = 0; Z < VerticalChunks; Z++)
		for (int32 DY = -R; DY <= R; DY++)
			for (int32 DX = -R; DX <= R; DX++)
			{
				if (DX * DX + DY * DY > R * R + R) continue;   // coins exclus : zone ronde

				const FIntVector Coord(Center.X + DX, Center.Y + DY, Z);
				if (!Chunks.Contains(Coord) && !PendingCoords.Contains(Coord))
				{
					LoadQueue.Add(Coord);
				}
			}

	// Tri décroissant : Pop() retire le dernier élément, donc le plus PROCHE du joueur.
	const FIntVector C = CurrentCenter;
	LoadQueue.Sort([C](const FIntVector& A, const FIntVector& B)
		{
			return DistSq(A, C) > DistSq(B, C);
		});

	// --- 2. Déchargement des chunks trop loin (avec une marge d'un chunk) ---
	const int32 UnloadR = HorizontalRadius + 1;
	TArray<FIntVector> ToRemove;
	for (const TPair<FIntVector, TSharedPtr<FChunkData>>& Pair : Chunks)
	{
		const FIntVector& K = Pair.Key;
		if (FMath::Abs(K.X - Center.X) <= UnloadR && FMath::Abs(K.Y - Center.Y) <= UnloadR) continue;

		// Un chunk modifié est écrit sur disque avant d'être déchargé.
		if (Pair.Value->bModified)
		{
			if (!Save.SaveChunk(*Pair.Value, Registry)) continue;   // échec : on le garde en mémoire
			Pair.Value->bModified = false;
		}

		ToRemove.Add(K);
	}

	for (const FIntVector& K : ToRemove)
	{
		TObjectPtr<UProceduralMeshComponent>* Comp = ChunkMeshes.Find(K);
		if (Comp && *Comp) (*Comp)->DestroyComponent();
		ChunkMeshes.Remove(K);

		Chunks.Remove(K);
		DirtyMesh.Remove(K);

		// Les voisins restants voient maintenant du vide à cet endroit : leurs faces changent.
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
		const FIntVector Coord = LoadQueue.Pop();   // le plus proche d'abord

		// Entre-temps, SetBlock a pu créer ce chunk : on ne le régénère pas.
		if (Chunks.Contains(Coord) || PendingCoords.Contains(Coord)) continue;

		PendingCoords.Add(Coord);

		TSharedPtr<TQueue<TSharedPtr<FChunkData>, EQueueMode::Mpsc>> Out = Finished;
		const int32 SeedCopy = Seed;
		const FTerrainBlocks TB = TerrainBlocks;

		// Tout ce que la tâche emporte est une copie : elle n'accède jamais à "this".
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
					// Pas de sauvegarde (ou fichier illisible) : on génère le terrain d'origine.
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

		// Déjà créé entre-temps (SetBlock) : on garde celui-là, il contient des modifications.
		if (Chunks.Contains(Coord)) continue;

		// Le joueur s'est éloigné pendant la génération : on jette le résultat.
		if (FMath::Abs(Coord.X - CurrentCenter.X) > UnloadR || FMath::Abs(Coord.Y - CurrentCenter.Y) > UnloadR) continue;

		Chunks.Add(Coord, Done);
		MarkDirtyWithNeighbors(Coord);
	}
}

void AChunkManager::MarkDirtyWithNeighbors(const FIntVector& Coord)
{
	// Le nouveau chunk doit être meshé, et ses voisins aussi : leurs faces de bord changent.
	DirtyMesh.Add(Coord);
	for (const FIntVector& Offset : NeighborOffsets)
	{
		const FIntVector N = Coord + Offset;
		if (Chunks.Contains(N)) DirtyMesh.Add(N);
	}
}

void AChunkManager::MeshDirtyChunks()
{
	// Budget par frame : on mesh les chunks les plus proches du joueur en premier.
	for (int32 n = 0; n < MaxMeshPerFrame && DirtyMesh.Num() > 0; n++)
	{
		FIntVector Best(0, 0, 0);
		int32 BestDist = MAX_int32;
		for (const FIntVector& C : DirtyMesh)
		{
			const int32 D = DistSq(C, CurrentCenter);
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

	// Pointeurs vers les voisins (nullptr = pas chargé = air).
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

	// Plus rien à afficher : on vide la section si elle existe.
	if (Mesh.Vertices.Num() == 0)
	{
		if (Comp) Comp->ClearMeshSection(0);
		(*Found)->bNeedsRemesh = false;
		return;
	}

	// Pas encore de composant visuel : on le crée.
	if (!Comp)
	{
		Comp = NewObject<UProceduralMeshComponent>(this);
		Comp->AttachToComponent(GetRootComponent(), FAttachmentTransformRules::KeepRelativeTransform);
		Comp->RegisterComponent();
		Comp->SetRelativeLocation(
			FVector(Coord.X, Coord.Y, Coord.Z) * VoxelConstants::ChunkSize * VoxelConstants::BlockSize);
		ChunkMeshes.Add(Coord, Comp);
	}

	// CreateMeshSection sur un index déjà utilisé REMPLACE la section : c'est notre remesh.
	Comp->CreateMeshSection(0, Mesh.Vertices, Mesh.Triangles, Mesh.Normals,
		TArray<FVector2D>(), Mesh.Colors, TArray<FProcMeshTangent>(), false);
	Comp->SetMaterial(0, ChunkMaterial);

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

	// Hors de la bande verticale, il n'y a pas de terrain à attendre : c'est du vide.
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
		// Chunk absent : on ne le crée que pour POSER un bloc.
		if (Id == BlockIds::Air) return false;

		// Même seed que le reste du monde : c'est le vrai terrain de cet endroit.
		// S'il existe une sauvegarde de ce chunk (déchargé plus tôt), on la relit au lieu de régénérer.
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
	}

	const int32 LX = X & ChunkSizeMask;
	const int32 LY = Y & ChunkSizeMask;
	const int32 LZ = Z & ChunkSizeMask;

	if (!bCreated && Chunk->Get(LX, LY, LZ) == Id) return false;
	Chunk->Set(LX, LY, LZ, Id);

	RebuildChunk(ChunkCoord);

	if (bCreated)
	{
		// Un nouveau chunk change les faces de tous ses voisins existants.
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

bool AChunkManager::RaycastBlock(const FVector& Origin, const FVector& Dir, double MaxDist,
	FIntVector& OutBlock, FIntVector& OutPlace) const
{
	// Parcours de grille (DDA), même logique pour les 3 axes via des tableaux [0]=X [1]=Y [2]=Z.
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
	int32 Saved = 0;
	for (TPair<FIntVector, TSharedPtr<FChunkData>>& Pair : Chunks)
	{
		FChunkData& Chunk = *Pair.Value;
		if (!Chunk.bModified) continue;

		if (Save.SaveChunk(Chunk, Registry))
		{
			Chunk.bModified = false;   // désormais "modifié depuis la dernière sauvegarde"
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
	SaveModifiedChunks();   // dernière sauvegarde à l'arrêt du jeu
	Super::EndPlay(EndPlayReason);
}