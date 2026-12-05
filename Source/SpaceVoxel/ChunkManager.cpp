#include "ChunkManager.h"
#include "Voxel/ChunkGenerator.h"
#include "Async/ParallelFor.h"

AChunkManager::AChunkManager()
{
	PrimaryActorTick.bCanEverTick = false;
}

void AChunkManager::BeginPlay()
{
	Super::BeginPlay();

	// PASSE 1a : créer les chunks (vides) sur le thread principal.
	TArray<TSharedPtr<FChunkData>> ToGenerate;
	for (int32 Z = 0; Z < VerticalChunks; Z++)
		for (int32 Y = -HorizontalRadius; Y <= HorizontalRadius; Y++)
			for (int32 X = -HorizontalRadius; X <= HorizontalRadius; X++)
			{
				const FIntVector Coord(X, Y, Z);
				TSharedPtr<FChunkData> Chunk = MakeShared<FChunkData>(Coord);
				Chunks.Add(Coord, Chunk);
				ToGenerate.Add(Chunk);
			}

	// PASSE 1b : générer en parallèle. Équivalent des jobs Burst d'Unity.
	// Chaque itération n'écrit que dans SON chunk : aucun verrou nécessaire.
	const int32 Seed_ = Seed; // copie locale pour la lambda
	ParallelFor(ToGenerate.Num(), [&ToGenerate, Seed_](int32 i)
		{
			ChunkGenerator::Generate(*ToGenerate[i], Seed_);
		});

	// Vérification : même test que sur Unity.
	const TSharedPtr<FChunkData>* Test = Chunks.Find(FIntVector(0, 0, 1));
	if (Test)
	{
		int32 Solid = 0;
		for (uint16 B : (*Test)->Blocks) { if (B != BlockIds::Air) Solid++; }
		UE_LOG(LogTemp, Warning, TEXT("%d chunks générés. Chunk (0,0,1) : %d / %d blocs solides"),
			Chunks.Num(), Solid, VoxelConstants::ChunkVolume);
	}
}