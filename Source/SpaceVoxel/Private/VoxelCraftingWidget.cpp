#include "VoxelCraftingWidget.h"
#include "VoxelPlayer.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Components/ScrollBox.h"

void UVoxelRecipeRow::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	CraftButton->OnClicked.AddUniqueDynamic(this, &UVoxelRecipeRow::HandleClicked);
}

void UVoxelRecipeRow::Setup(FName InRecipeId, const FString& Text, bool bEnabled)
{
	RecipeId = InRecipeId;
	Label->SetText(FText::FromString(Text));
	CraftButton->SetIsEnabled(bEnabled);
}

void UVoxelRecipeRow::HandleClicked()
{
	if (AVoxelPlayer* Player = Cast<AVoxelPlayer>(GetOwningPlayerPawn())) Player->Craft(RecipeId);
}

void UVoxelCraftingWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (AVoxelPlayer* Player = Cast<AVoxelPlayer>(GetOwningPlayerPawn()))
	{
		Player->OnInventoryChanged.AddUniqueDynamic(this, &UVoxelCraftingWidget::Refresh);
	}
	Refresh();
}

void UVoxelCraftingWidget::NativeDestruct()
{
	if (AVoxelPlayer* Player = Cast<AVoxelPlayer>(GetOwningPlayerPawn()))
	{
		Player->OnInventoryChanged.RemoveDynamic(this, &UVoxelCraftingWidget::Refresh);
	}
	Super::NativeDestruct();
}

void UVoxelCraftingWidget::Refresh()
{
	const AVoxelPlayer* Player = Cast<AVoxelPlayer>(GetOwningPlayerPawn());
	if (!Player || !Player->ChunkWorld || !RowClass) return;

	const FBlockRegistry& Registry = Player->ChunkWorld->GetRegistry();
	RecipeList->ClearChildren();

	for (const FVoxelRecipe& Recipe : Player->GetRecipes())
	{
		// Exemple : "Briques de pierre x4   (Pierre 2/4)"
		FString Text = FString::Printf(TEXT("%s x%d   ("), *Recipe.DisplayName, Recipe.Result.Count);
		for (int32 i = 0; i < Recipe.Ingredients.Num(); i++)
		{
			const FRecipeItem& Item = Recipe.Ingredients[i];
			Text += FString::Printf(TEXT("%s%s %d/%d"), i > 0 ? TEXT(", ") : TEXT(""),
				*Registry.Get(Registry.FindId(Item.Block)).DisplayName,
				Player->CountOf(Item.Block), Item.Count);
		}
		Text += TEXT(")");

		UVoxelRecipeRow* Row = CreateWidget<UVoxelRecipeRow>(GetOwningPlayer(), RowClass);
		RecipeList->AddChild(Row);
		Row->Setup(Recipe.Id, Text, Player->CanCraft(Recipe.Id));
	}
}
