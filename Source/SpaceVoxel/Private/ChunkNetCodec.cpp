#include "ChunkNetCodec.h"
#include "BlockRegistry.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"

namespace
{
	constexpr uint32 NetMagic = 0x4E435856;   // "VXCN"
	constexpr int32 NetVersion = 2;
}

void ChunkNetCodec::Encode(const FChunkData& Chunk, const FBlockRegistry& Registry, TArray<uint8>& Out)
{
	// 1. Séries (RLE) sur des numéros LOCAUX au message (0, 1, 2...) : le message se suffit à lui-même.
	TArray<FName> Names;
	TMap<uint16, uint16> RuntimeToLocal;
	TArray<uint16> RunIds;
	TArray<uint32> RunCounts;

	for (int32 I = 0; I < VoxelConstants::ChunkVolume; I++)
	{
		const uint16 Runtime = Chunk.GetAtIndex(I);
		uint16 Local;
		if (const uint16* Found = RuntimeToLocal.Find(Runtime))
		{
			Local = *Found;
		}
		else
		{
			Local = static_cast<uint16>(Names.Num());
			Names.Add(Registry.Get(Runtime).Name);
			RuntimeToLocal.Add(Runtime, Local);
		}

		if (RunIds.Num() > 0 && RunIds.Last() == Local) RunCounts.Last()++;
		else { RunIds.Add(Local); RunCounts.Add(1); }
	}

	// 2. Sérialisation.
	Out.Reset();
	FMemoryWriter Writer(Out);
	uint32 Magic = NetMagic;
	int32 Version = NetVersion;
	int32 Size = VoxelConstants::ChunkSize;
	int32 NameCount = Names.Num();
	Writer << Magic << Version << Size << NameCount;

	for (const FName& Name : Names)
	{
		FString S = Name.ToString();
		Writer << S;
	}

	int32 Runs = RunIds.Num();
	Writer << Runs;
	for (int32 i = 0; i < Runs; i++)
	{
		Writer << RunIds[i];
		Writer << RunCounts[i];
	}

	TArray<uint16> Edited = Chunk.EditedBlocks.Array();
	int32 EditedCount = Edited.Num();
	Writer << EditedCount;
	for (uint16& E : Edited) Writer << E;
}

TSharedPtr<FChunkData> ChunkNetCodec::Decode(
	const TArray<uint8>& Bytes, const FIntVector& Coord, const FBlockRegistry& Registry)
{
	FMemoryReader Reader(Bytes);
	uint32 Magic = 0;
	int32 Version = 0, Size = 0, NameCount = 0;
	Reader << Magic << Version << Size << NameCount;

	if (Reader.IsError() || Magic != NetMagic || Version != NetVersion
		|| Size != VoxelConstants::ChunkSize || NameCount < 0 || NameCount > 4096)
	{
		UE_LOG(LogTemp, Warning, TEXT("Chunk réseau %s : en-tête invalide."), *Coord.ToString());
		return nullptr;
	}

	// Table "numéro local au message -> numéro de bloc chez moi".
	TArray<uint16> LocalToRuntime;
	for (int32 i = 0; i < NameCount; i++)
	{
		FString S;
		Reader << S;
		if (Reader.IsError()) return nullptr;

		uint16 Id = Registry.FindId(FName(*S));
		if (Id == FBlockRegistry::InvalidId)
		{
			UE_LOG(LogTemp, Warning, TEXT("Bloc '%s' inconnu ici (mêmes fichiers de blocs que l'hôte ?) : remplacé par de l'air."), *S);
			Id = BlockIds::Air;
		}
		LocalToRuntime.Add(Id);
	}

	int32 Runs = 0;
	Reader << Runs;
	if (Reader.IsError() || Runs < 0 || Runs > VoxelConstants::ChunkVolume) return nullptr;

	TSharedPtr<FChunkData> Chunk = MakeShared<FChunkData>(Coord);
	Chunk->Materialize();
	int64 Pos = 0;
	for (int32 r = 0; r < Runs; r++)
	{
		uint16 Local = 0;
		uint32 Count = 0;
		Reader << Local;
		Reader << Count;

		// Message tronqué ou corrompu : on refuse tout.
		if (Reader.IsError() || Pos + static_cast<int64>(Count) > VoxelConstants::ChunkVolume) return nullptr;

		const uint16 Runtime = LocalToRuntime.IsValidIndex(Local) ? LocalToRuntime[Local] : BlockIds::Air;
		for (uint32 i = 0; i < Count; i++) Chunk->Blocks[Pos++] = Runtime;
	}

	if (Pos != VoxelConstants::ChunkVolume) return nullptr;

	int32 EditedCount = 0;
	Reader << EditedCount;
	if (Reader.IsError() || EditedCount < 0 || EditedCount > VoxelConstants::ChunkVolume) return nullptr;
	for (int32 i = 0; i < EditedCount; i++)
	{
		uint16 E = 0;
		Reader << E;
		Chunk->EditedBlocks.Add(E);
	}
	return Reader.IsError() ? nullptr : Chunk;
}