#include "WorldSave.h"
#include "BlockRegistry.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"

namespace
{
	constexpr uint32 ChunkMagic = 0x48435856;   // "VXCH" en little-endian
	constexpr int32 ChunkVersion = 2;
}

FString FWorldSave::ChunkPath(const FString& InDir, const FIntVector& Coord)
{
	return InDir / FString::Printf(TEXT("c_%d_%d_%d.chunk"), Coord.X, Coord.Y, Coord.Z);
}

int32 FWorldSave::Open(const FString& InDir, FBlockRegistry& Registry, int32 DefaultSeed)
{
	Dir = InDir;
	IFileManager::Get().MakeDirectory(*Dir, true);

	// --- Seed : celle du disque a la priorité ---
	int32 Seed = DefaultSeed;
	const FString MetaPath = Dir / TEXT("meta.txt");
	FString MetaText;
	if (FFileHelper::LoadFileToString(MetaText, *MetaPath))
	{
		MetaText.TrimStartAndEndInline();
		if (MetaText.IsNumeric()) Seed = FCString::Atoi(*MetaText);
	}
	else
	{
		FFileHelper::SaveStringToFile(FString::FromInt(Seed), *MetaPath);
	}

	// --- Palette du monde : un nom par ligne, l'indice de la ligne = le numéro ---
	Palette.Reset();
	PaletteIndex.Reset();
	TArray<FString> Lines;
	FFileHelper::LoadFileToStringArray(Lines, *(Dir / TEXT("palette.txt")));
	for (const FString& Line : Lines)
	{
		const FString Trimmed = Line.TrimStartAndEnd();
		if (Trimmed.IsEmpty()) continue;
		const FName Name(*Trimmed);
		if (PaletteIndex.Contains(Name)) continue;
		PaletteIndex.Add(Name, static_cast<uint16>(Palette.Num()));
		Palette.Add(Name);
	}
	if (Palette.Num() == 0)
	{
		// Nouveau monde : l'air est toujours le numéro 0.
		WorldIndexOf(FName(TEXT("base:air")));
		WritePalette();
		bPaletteDirty = false;
	}

	// --- Blocs de la sauvegarde absents du registre : on garde les données avec un bloc magenta ---
	for (const FName& Name : Palette)
	{
		if (Registry.FindId(Name) != FBlockRegistry::InvalidId) continue;

		FBlockType Missing;
		Missing.Name = Name;
		Missing.DisplayName = Name.ToString() + TEXT(" (manquant)");
		Missing.Color = FColor(255, 0, 255);
		Registry.Register(Missing);
		UE_LOG(LogTemp, Warning, TEXT("Bloc '%s' présent dans la sauvegarde mais absent des données."), *Name.ToString());
	}
	RebuildLoadTable(Registry);

	// --- Quels chunks ont une sauvegarde ? Noms de la forme c_X_Y_Z.chunk ---
	SavedCoords.Reset();
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(Dir / TEXT("*.chunk")), true, false);
	for (const FString& File : Files)
	{
		TArray<FString> Parts;
		FPaths::GetBaseFilename(File).ParseIntoArray(Parts, TEXT("_"));
		if (Parts.Num() == 4 && Parts[0] == TEXT("c"))
		{
			SavedCoords.Add(FIntVector(
				FCString::Atoi(*Parts[1]), FCString::Atoi(*Parts[2]), FCString::Atoi(*Parts[3])));
		}
	}

	UE_LOG(LogTemp, Warning, TEXT("Monde '%s' : seed %d, %d blocs dans la palette, %d chunks sauvegardés."),
		*Dir, Seed, Palette.Num(), SavedCoords.Num());
	return Seed;
}

uint16 FWorldSave::WorldIndexOf(FName Name)
{
	if (const uint16* Found = PaletteIndex.Find(Name)) return *Found;

	const uint16 Index = static_cast<uint16>(Palette.Num());
	Palette.Add(Name);
	PaletteIndex.Add(Name, Index);
	bPaletteDirty = true;   // à écrire sur disque avant le prochain chunk
	return Index;
}

bool FWorldSave::WritePalette() const
{
	TArray<FString> Lines;
	for (const FName& Name : Palette) Lines.Add(Name.ToString());
	return FFileHelper::SaveStringArrayToFile(Lines, *(Dir / TEXT("palette.txt")));
}

void FWorldSave::RebuildLoadTable(const FBlockRegistry& Registry)
{
	TSharedPtr<TArray<uint16>> Table = MakeShared<TArray<uint16>>();
	for (const FName& Name : Palette)
	{
		const uint16 Id = Registry.FindId(Name);
		Table->Add(Id == FBlockRegistry::InvalidId ? 0 : Id);
	}
	LoadTable = Table;   // les tâches déjà lancées gardent l'ancienne table, valide pour leurs chunks
}

bool FWorldSave::SaveChunk(const FChunkData& Chunk, const FBlockRegistry& Registry)
{
	// 1. Compression par séries (RLE) : (numéro dans le monde, nombre de répétitions).
	TArray<uint16> RunIds;
	TArray<uint32> RunCounts;
	TMap<uint16, uint16> Cache;   // numéro du registre -> numéro du monde (évite 32 768 recherches)

	for (int32 I = 0; I < VoxelConstants::ChunkVolume; I++)
	{
		const uint16 Runtime = Chunk.GetAtIndex(I);
		uint16 World;
		if (const uint16* Cached = Cache.Find(Runtime))
		{
			World = *Cached;
		}
		else
		{
			World = WorldIndexOf(Registry.Get(Runtime).Name);
			Cache.Add(Runtime, World);
		}

		if (RunIds.Num() > 0 && RunIds.Last() == World) RunCounts.Last()++;
		else { RunIds.Add(World); RunCounts.Add(1); }
	}

	// 2. La palette doit être sur disque AVANT le chunk qui s'en sert.
	if (bPaletteDirty)
	{
		if (!WritePalette()) return false;
		bPaletteDirty = false;
		RebuildLoadTable(Registry);
	}

	// 3. Sérialisation.
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	uint32 Magic = ChunkMagic;
	int32 Version = ChunkVersion;
	int32 Size = VoxelConstants::ChunkSize;
	int32 Runs = RunIds.Num();
	Writer << Magic << Version << Size << Runs;
	for (int32 i = 0; i < Runs; i++)
	{
		Writer << RunIds[i];
		Writer << RunCounts[i];
	}
	
	TArray<uint16> Edited = Chunk.EditedBlocks.Array();
	int32 EditedCount = Edited.Num();
	Writer << EditedCount;
	for (uint16& E : Edited) Writer << E;

	// 4. Écriture dans un fichier temporaire puis renommage : un crash en pleine écriture
	//    ne détruit pas l'ancienne sauvegarde.
	const FString Path = ChunkPath(Dir, Chunk.Coord);
	const FString Tmp = Path + TEXT(".tmp");
	if (!FFileHelper::SaveArrayToFile(Bytes, *Tmp)) return false;
	if (!IFileManager::Get().Move(*Path, *Tmp, true)) return false;

	SavedCoords.Add(Chunk.Coord);
	return true;
}

TSharedPtr<FChunkData> FWorldSave::LoadChunkFile(
	const FString& InDir, const FIntVector& Coord, const TArray<uint16>& WorldToRuntime)
{
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *ChunkPath(InDir, Coord))) return nullptr;

	FMemoryReader Reader(Bytes);
	uint32 Magic = 0;
	int32 Version = 0, Size = 0, Runs = 0;
	Reader << Magic << Version << Size << Runs;

	if (Reader.IsError() || Magic != ChunkMagic || (Version != 1 && Version != ChunkVersion) || Size != VoxelConstants::ChunkSize)
	{
		UE_LOG(LogTemp, Warning, TEXT("Sauvegarde illisible (en-tête) pour le chunk %s"), *Coord.ToString());
		return nullptr;
	}

	TSharedPtr<FChunkData> Chunk = MakeShared<FChunkData>(Coord);
	Chunk->Materialize();
	int64 Pos = 0;
	for (int32 r = 0; r < Runs; r++)
	{
		uint16 World = 0;
		uint32 Count = 0;
		Reader << World;
		Reader << Count;

		// Fichier tronqué ou corrompu : on refuse tout plutôt que de charger un chunk à moitié.
		if (Reader.IsError() || Pos + static_cast<int64>(Count) > VoxelConstants::ChunkVolume)
		{
			UE_LOG(LogTemp, Warning, TEXT("Sauvegarde corrompue pour le chunk %s"), *Coord.ToString());
			return nullptr;
		}

		const uint16 Runtime = WorldToRuntime.IsValidIndex(World) ? WorldToRuntime[World] : 0;
		for (uint32 i = 0; i < Count; i++) Chunk->Blocks[Pos++] = Runtime;
	}

	if (Pos != VoxelConstants::ChunkVolume)
	{
		UE_LOG(LogTemp, Warning, TEXT("Sauvegarde incomplète pour le chunk %s"), *Coord.ToString());
		return nullptr;
	}

	if (Version == 1)
	{
		Chunk->bNeedsEditRebuild = true;
	}
	else
	{
		int32 EditedCount = 0;
		Reader << EditedCount;
		if (Reader.IsError() || EditedCount < 0 || EditedCount > VoxelConstants::ChunkVolume) return nullptr;
		for (int32 i = 0; i < EditedCount; i++)
		{
			uint16 E = 0;
			Reader << E;
			Chunk->EditedBlocks.Add(E);
		}
		if (Reader.IsError()) return nullptr;
	}
	return Chunk;
}