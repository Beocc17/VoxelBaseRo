#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "VoxelCraftingWidget.generated.h"

class UButton;
class UTextBlock;
class UScrollBox;
class AVoxelPlayer;

// Une ligne du menu : un bouton et son texte. Les noms dans UMG doivent être identiques.
UCLASS(Abstract)
class SPACEVOXEL_API UVoxelRecipeRow : public UUserWidget
{
	GENERATED_BODY()

public:
	void Setup(FName InRecipeId, const FString& Text, bool bEnabled);

protected:
	virtual void NativeOnInitialized() override;

	UPROPERTY(meta = (BindWidget)) TObjectPtr<UButton> CraftButton;
	UPROPERTY(meta = (BindWidget)) TObjectPtr<UTextBlock> Label;

private:
	UFUNCTION() void HandleClicked();

	FName RecipeId;
};

// Le menu : une liste déroulante remplie avec les recettes.
UCLASS(Abstract)
class SPACEVOXEL_API UVoxelCraftingWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Craft") TSubclassOf<UVoxelRecipeRow> RowClass;

protected:
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(meta = (BindWidget)) TObjectPtr<UScrollBox> RecipeList;

private:
	UFUNCTION() void Refresh();
};
