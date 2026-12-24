#include "BlockRegistry.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"

FBlockRegistry::FBlockRegistry()
{
	// L'air est TOUJOURS l'ID 0 : un chunk fraîchement alloué (rempli de zéros) est vide.
	FBlockType Air;
	Air.Name = FName(TEXT("base:air"));
	Air.DisplayName = TEXT("Air");
	Air.bSolid = false;
	Air.bOpaque = false;
	Types.Add(Air);
	NameToId.Add(Air.Name, 0);

	Unknown.Name = FName(TEXT("base:unknown"));
	Unknown.DisplayName = TEXT("Inconnu");
	Unknown.Color = FColor(255, 0, 255);   // magenta = bloc inconnu
}

uint16 FBlockRegistry::Register(const FBlockType& Type)
{
	if (const uint16* Existing = NameToId.Find(Type.Name))
	{
		if (*Existing == 0) return 0;   // l'air ne se redéfinit pas
		Types[*Existing] = Type;
		return *Existing;
	}

	if (Types.Num() >= InvalidId)
	{
		UE_LOG(LogTemp, Error, TEXT("Registre de blocs plein, '%s' ignoré."), *Type.Name.ToString());
		return InvalidId;
	}

	const uint16 Id = static_cast<uint16>(Types.Num());
	Types.Add(Type);
	NameToId.Add(Type.Name, Id);
	return Id;
}

uint16 FBlockRegistry::FindId(FName Name) const
{
	const uint16* Found = NameToId.Find(Name);
	return Found ? *Found : InvalidId;
}

const FBlockType& FBlockRegistry::Get(uint16 Id) const
{
	return Types.IsValidIndex(Id) ? Types[Id] : Unknown;
}

int32 FBlockRegistry::LoadFromDirectory(const FString& Dir)
{
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(Dir / TEXT("*.json")), true, false);
	Files.Sort();   // ordre alphabétique : mêmes numéros sur toutes les machines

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

		const TArray<TSharedPtr<FJsonValue>>* Blocks = nullptr;
		if (!Root->TryGetArrayField(TEXT("blocks"), Blocks))
		{
			UE_LOG(LogTemp, Warning, TEXT("Pas de tableau \"blocks\" dans %s"), *File);
			continue;
		}

		for (const TSharedPtr<FJsonValue>& Value : *Blocks)
		{
			const TSharedPtr<FJsonObject> Obj = Value->AsObject();
			if (!Obj.IsValid()) continue;

			FString Id;
			if (!Obj->TryGetStringField(TEXT("id"), Id) || Id.IsEmpty())
			{
				UE_LOG(LogTemp, Warning, TEXT("Bloc sans \"id\" dans %s"), *File);
				continue;
			}

			FBlockType Type;
			Type.Name = FName(*Id);
			Type.DisplayName = Id;                              // par défaut : l'identifiant
			Obj->TryGetStringField(TEXT("name"), Type.DisplayName);
			Obj->TryGetBoolField(TEXT("solid"), Type.bSolid);
			Obj->TryGetBoolField(TEXT("opaque"), Type.bOpaque);

			double Variation = Type.TintVariation;
			if (Obj->TryGetNumberField(TEXT("variation"), Variation))
			{
				Type.TintVariation = FMath::Clamp(static_cast<float>(Variation), 0.f, 0.3f);
			}

			// Textures : "texture" = même image partout, "textures" = une image par face.
			FString All, Top, Side, Bottom;
			Obj->TryGetStringField(TEXT("texture"), All);
			const TSharedPtr<FJsonObject>* Tex = nullptr;
			if (Obj->TryGetObjectField(TEXT("textures"), Tex) && Tex)
			{
				(*Tex)->TryGetStringField(TEXT("all"), All);
				(*Tex)->TryGetStringField(TEXT("top"), Top);
				(*Tex)->TryGetStringField(TEXT("side"), Side);
				(*Tex)->TryGetStringField(TEXT("bottom"), Bottom);
			}
			// Une face sans texture précise retombe sur "all". Aucun nom = pas de texture.
			auto Pick = [&All](const FString& Specific)
			{
				const FString& S = Specific.IsEmpty() ? All : Specific;
				return S.IsEmpty() ? FName(NAME_None) : FName(*S);
			};
			Type.TexTop = Pick(Top);
			Type.TexSide = Pick(Side);
			Type.TexBottom = Pick(Bottom);

			const TArray<TSharedPtr<FJsonValue>>* Col = nullptr;
			if (Obj->TryGetArrayField(TEXT("color"), Col) && Col->Num() >= 3)
			{
				Type.Color = FColor(
					static_cast<uint8>(FMath::Clamp(static_cast<int32>((*Col)[0]->AsNumber()), 0, 255)),
					static_cast<uint8>(FMath::Clamp(static_cast<int32>((*Col)[1]->AsNumber()), 0, 255)),
					static_cast<uint8>(FMath::Clamp(static_cast<int32>((*Col)[2]->AsNumber()), 0, 255)));
			}

			Register(Type);
			Loaded++;
		}
	}

	UE_LOG(LogTemp, Warning, TEXT("%d blocs lus depuis %s (%d au total avec l'air)"), Loaded, *Dir, Types.Num());
	return Loaded;
}

void FBlockRegistry::RegisterDefaults()
{
	auto Add = [this](const TCHAR* Id, const TCHAR* Display, FColor Color)
		{
			FBlockType T;
			T.Name = FName(Id);
			T.DisplayName = Display;
			T.Color = Color;
			Register(T);
		};
	Add(TEXT("base:stone"), TEXT("Pierre"), FColor(128, 128, 128));
	Add(TEXT("base:dirt"), TEXT("Terre"), FColor(121, 85, 58));
	Add(TEXT("base:grass"), TEXT("Herbe"), FColor(86, 160, 60));
}