#pragma once

#include "CoreMinimal.h"
#include "VoxelRecipes.generated.h"

USTRUCT(BlueprintType)
struct FRecipeItem
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Craft") FName Block;
	UPROPERTY(BlueprintReadOnly, Category = "Craft") int32 Count = 1;
};

USTRUCT(BlueprintType)
struct FVoxelRecipe
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Craft") FName Id;
	UPROPERTY(BlueprintReadOnly, Category = "Craft") FString DisplayName;
	UPROPERTY(BlueprintReadOnly, Category = "Craft") TArray<FRecipeItem> Ingredients;
	UPROPERTY(BlueprintReadOnly, Category = "Craft") FRecipeItem Result;
};

namespace VoxelRecipes
{
	// Lit Content/Data/Recipes/*.json. Une recette de même identifiant remplace la précédente (mods).
	TArray<FVoxelRecipe> Load();
}
