#include "VoxelRecipes.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

namespace
{
	bool ReadRecipeItem(const TSharedPtr<FJsonObject>& Obj, FRecipeItem& Out)
	{
		FString Block;
		double Count = 1.0;
		if (!Obj.IsValid() || !Obj->TryGetStringField(TEXT("block"), Block) || Block.IsEmpty()) return false;
		Obj->TryGetNumberField(TEXT("count"), Count);
		Out.Block = FName(*Block);
		Out.Count = static_cast<int32>(Count);
		return Out.Count > 0 && Out.Count <= 999;
	}
}

TArray<FVoxelRecipe> VoxelRecipes::Load()
{
	TArray<FVoxelRecipe> Recipes;
	const FString Dir = FPaths::ProjectContentDir() / TEXT("Data/Recipes");

	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(Dir / TEXT("*.json")), true, false);
	Files.Sort();

	for (const FString& File : Files)
	{
		FString Text;
		TSharedPtr<FJsonObject> Root;
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;

		if (!FFileHelper::LoadFileToString(Text, *(Dir / File))
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root)
			|| !Root.IsValid() || !Root->TryGetArrayField(TEXT("recipes"), List))
		{
			UE_LOG(LogTemp, Warning, TEXT("Recettes illisibles : %s"), *File);
			continue;
		}

		for (const TSharedPtr<FJsonValue>& Value : *List)
		{
			const TSharedPtr<FJsonObject> Obj = Value->AsObject();
			FString Id;
			const TSharedPtr<FJsonObject>* Result = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Ingredients = nullptr;

			FVoxelRecipe R;
			bool bValid = Obj.IsValid() && Obj->TryGetStringField(TEXT("id"), Id)
				&& Obj->TryGetObjectField(TEXT("result"), Result) && ReadRecipeItem(*Result, R.Result)
				&& Obj->TryGetArrayField(TEXT("ingredients"), Ingredients) && Ingredients->Num() > 0;

			if (bValid)
			{
				for (const TSharedPtr<FJsonValue>& I : *Ingredients)
				{
					FRecipeItem Item;
					bValid = bValid && ReadRecipeItem(I->AsObject(), Item);
					R.Ingredients.Add(Item);
				}
			}
			if (!bValid)
			{
				UE_LOG(LogTemp, Warning, TEXT("Recette invalide dans %s"), *File);
				continue;
			}

			R.Id = FName(*Id);
			R.DisplayName = Id;
			Obj->TryGetStringField(TEXT("name"), R.DisplayName);
			Recipes.RemoveAll([&R](const FVoxelRecipe& O) { return O.Id == R.Id; });
			Recipes.Add(R);
		}
	}

	UE_LOG(LogTemp, Warning, TEXT("%d recettes lues."), Recipes.Num());
	return Recipes;
}
