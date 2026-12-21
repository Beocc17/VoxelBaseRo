#include "VoxelDataSubsystem.h"
#include "VoxelTextureAtlas.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Engine/Texture2D.h"
#include "Misc/Paths.h"

UVoxelDataSubsystem* UVoxelDataSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UVoxelDataSubsystem>() : nullptr;
}

void UVoxelDataSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	const FString DataDir = FPaths::ProjectContentDir() / TEXT("Data");

	// 1. Blocs depuis Content/Data/Blocks/*.json (hôte ET clients : mêmes fichiers requis).
	const FString BlocksDir = DataDir / TEXT("Blocks");
	if (Registry.LoadFromDirectory(BlocksDir) == 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("Aucun bloc trouvé dans %s : blocs par défaut utilisés."), *BlocksDir);
		Registry.RegisterDefaults();
	}

	// 2. Blocs du terrain.
	TerrainBlocks.Stone = Registry.FindId(FName(TEXT("base:stone")));
	TerrainBlocks.Dirt = Registry.FindId(FName(TEXT("base:dirt")));
	TerrainBlocks.Grass = Registry.FindId(FName(TEXT("base:grass")));
	if (TerrainBlocks.Stone == FBlockRegistry::InvalidId || TerrainBlocks.Dirt == FBlockRegistry::InvalidId
		|| TerrainBlocks.Grass == FBlockRegistry::InvalidId)
	{
		UE_LOG(LogTemp, Error, TEXT("base:stone, base:dirt ou base:grass manquant : le terrain sera incorrect."));
	}

	// 3. Biomes depuis Content/Data/Biomes/*.json, puis figés (la table ne change plus).
	TSharedRef<FVoxelBiomeTable> Table = MakeShared<FVoxelBiomeTable>();
	if (Table->LoadFromDirectory(DataDir / TEXT("Biomes")) == 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("Aucun biome trouvé : biome par défaut utilisé."));
		Table->RegisterDefaults();
	}
	Table->ResolveBlocks(Registry, TerrainBlocks.Grass, TerrainBlocks.Dirt);
	Biomes = Table;

	// 4. Atlas de textures : renseigne aussi les numéros de cases dans le registre.
	AtlasTexture = FVoxelTextureAtlas::Build(DataDir / TEXT("Textures"), Registry);
}