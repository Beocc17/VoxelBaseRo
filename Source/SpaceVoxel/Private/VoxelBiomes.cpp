#include "VoxelBiomes.h"
#include "BlockRegistry.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"

void FVoxelBiomeTable::Add(const FVoxelBiome& Biome)
{
	for (FVoxelBiome& Existing : Biomes)
	{
		if (Existing.Name == Biome.Name) { Existing = Biome; return; }
	}
	Biomes.Add(Biome);
}

int32 FVoxelBiomeTable::LoadFromDirectory(const FString& Dir)
{
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(Dir / TEXT("*.json")), true, false);
	Files.Sort();

	int32 Loaded = 0;
	for (const FString& File : Files)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *(Dir / File)))
		{
			UE_LOG(LogTemp, Warning, TEXT("Lecture impossible : %s"), *File);
			continue;
		}

		TSharedPtr<FJsonObject> Root;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			UE_LOG(LogTemp, Warning, TEXT("JSON invalide : %s"), *File);
			continue;
		}

		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (!Root->TryGetArrayField(TEXT("biomes"), List))
		{
			UE_LOG(LogTemp, Warning, TEXT("Pas de tableau \"biomes\" dans %s"), *File);
			continue;
		}

		for (const TSharedPtr<FJsonValue>& Value : *List)
		{
			const TSharedPtr<FJsonObject> Obj = Value->AsObject();
			if (!Obj.IsValid()) continue;

			FString Id;
			if (!Obj->TryGetStringField(TEXT("id"), Id) || Id.IsEmpty())
			{
				UE_LOG(LogTemp, Warning, TEXT("Biome sans \"id\" dans %s"), *File);
				continue;
			}

			FVoxelBiome B;
			B.Name = FName(*Id);
			B.DisplayName = Id;
			Obj->TryGetStringField(TEXT("name"), B.DisplayName);

			// Plage [min, max] entre 0 et 1.
			auto ReadRange = [&Obj](const TCHAR* Field, double& Min, double& Max)
				{
					const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
					if (Obj->TryGetArrayField(Field, Arr) && Arr->Num() >= 2)
					{
						Min = FMath::Clamp((*Arr)[0]->AsNumber(), 0.0, 1.0);
						Max = FMath::Clamp((*Arr)[1]->AsNumber(), 0.0, 1.0);
						if (Min > Max) Swap(Min, Max);
					}
				};
			ReadRange(TEXT("temperature"), B.TempMin, B.TempMax);
			ReadRange(TEXT("humidity"), B.HumMin, B.HumMax);

			double Number = 0.0;
			if (Obj->TryGetNumberField(TEXT("priority"), Number)) B.Priority = static_cast<int32>(Number);

			Number = 3.0;
			Obj->TryGetNumberField(TEXT("filler_depth"), Number);
			B.FillerDepth = FMath::Clamp(static_cast<int32>(Number), 0, 3);

			FString Top, Filler;
			Obj->TryGetStringField(TEXT("top"), Top);
			Obj->TryGetStringField(TEXT("filler"), Filler);
			B.TopName = Top.IsEmpty() ? FName(NAME_None) : FName(*Top);
			B.FillerName = Filler.IsEmpty() ? FName(NAME_None) : FName(*Filler);

			Add(B);
			Loaded++;
		}
	}

	UE_LOG(LogTemp, Warning, TEXT("%d biomes lus depuis %s"), Loaded, *Dir);
	return Loaded;
}

void FVoxelBiomeTable::RegisterDefaults()
{
	FVoxelBiome B;
	B.Name = FName(TEXT("base:plains"));
	B.DisplayName = TEXT("Plaines");
	B.TopName = FName(TEXT("base:grass"));
	B.FillerName = FName(TEXT("base:dirt"));
	Add(B);
}

void FVoxelBiomeTable::ResolveBlocks(const FBlockRegistry& Registry, uint16 FallbackTop, uint16 FallbackFiller)
{
	// Un nom absent du registre retombe sur un bloc par défaut, avec un avertissement.
	auto Resolve = [&Registry](FName Name, uint16 Fallback, FName BiomeName) -> uint16
		{
			if (Name.IsNone()) return Fallback;
			const uint16 Id = Registry.FindId(Name);
			if (Id == FBlockRegistry::InvalidId)
			{
				UE_LOG(LogTemp, Warning, TEXT("Biome '%s' : bloc '%s' inconnu, bloc par défaut utilisé."),
					*BiomeName.ToString(), *Name.ToString());
				return Fallback;
			}
			return Id;
		};

	for (FVoxelBiome& B : Biomes)
	{
		B.Top = Resolve(B.TopName, FallbackTop, B.Name);
		B.Filler = Resolve(B.FillerName, FallbackFiller, B.Name);
	}

	Fallback.Name = FName(TEXT("base:default"));
	Fallback.DisplayName = TEXT("Inconnu");
	Fallback.Top = FallbackTop;
	Fallback.Filler = FallbackFiller;
}

const FVoxelBiome& FVoxelBiomeTable::Select(double Temp, double Hum) const
{
	const FVoxelBiome* Best = nullptr;
	double BestDist = 0.0;

	for (const FVoxelBiome& B : Biomes)
	{
		// Distance à la plage du biome : 0 si on est dedans.
		const double Dt = FMath::Max(0.0, FMath::Max(B.TempMin - Temp, Temp - B.TempMax));
		const double Dh = FMath::Max(0.0, FMath::Max(B.HumMin - Hum, Hum - B.HumMax));
		const double D = Dt * Dt + Dh * Dh;

		if (!Best || D < BestDist - 1e-9 || (FMath::Abs(D - BestDist) <= 1e-9 && B.Priority > Best->Priority))
		{
			Best = &B;
			BestDist = D;
		}
	}
	return Best ? *Best : Fallback;
}