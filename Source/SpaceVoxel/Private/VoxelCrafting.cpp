// Partie "crafting" de AVoxelPlayer (même classe, fichier séparé).
#include "VoxelPlayer.h"
#include "Engine/Engine.h"
#include "VoxelCraftingWidget.h"
#include "GameFramework/PlayerController.h"

const FVoxelRecipe* AVoxelPlayer::FindRecipe(FName Id) const
{
	return Recipes.FindByPredicate([Id](const FVoxelRecipe& R) { return R.Id == Id; });
}

bool AVoxelPlayer::CanCraft(FName RecipeId) const
{
	const FVoxelRecipe* Recipe = FindRecipe(RecipeId);
	if (!Recipe) return false;

	// On additionne : un même bloc peut apparaître sur plusieurs lignes.
	TMap<FName, int32> Needed;
	for (const FRecipeItem& I : Recipe->Ingredients) Needed.FindOrAdd(I.Block) += I.Count;

	for (const TPair<FName, int32>& N : Needed)
	{
		if (CountOf(N.Key) < N.Value) return false;
	}
	return true;
}

void AVoxelPlayer::Craft(FName RecipeId)
{
	ServerCraft(RecipeId);   // le client demande, l'hôte décide
}

void AVoxelPlayer::ServerCraft_Implementation(FName RecipeId)
{
	const FVoxelRecipe* Recipe = FindRecipe(RecipeId);
	const AChunkManager* Planet = FindNearestPlanet();
	if (!Recipe || !Planet || !CanCraft(RecipeId)) return;

	// Le résultat doit être un bloc connu, sinon on détruirait les ingrédients pour rien.
	const uint16 ResultId = Planet->GetRegistry().FindId(Recipe->Result.Block);
	if (ResultId == FBlockRegistry::InvalidId || ResultId == BlockIds::Air) return;

	for (const FRecipeItem& I : Recipe->Ingredients)
	{
		for (int32 n = 0; n < I.Count; n++) RemoveFromInventory(I.Block);
	}
	for (int32 n = 0; n < Recipe->Result.Count; n++) AddToInventory(Recipe->Result.Block);

	OnInventoryChanged.Broadcast();   // hôte ; les clients passent par OnRep_Inventory
}

void AVoxelPlayer::OnRep_Inventory()
{
	OnInventoryChanged.Broadcast();
}

void AVoxelPlayer::Fabriquer(const FString& RecipeName)
{
	const FName Id(*RecipeName);
	if (!CanCraft(Id) && GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 3.f, FColor::Red, TEXT("Recette inconnue ou ingrédients manquants."));
		return;
	}
	Craft(Id);
}

bool AVoxelPlayer::IsCraftMenuOpen() const
{
	return CraftingWidget && CraftingWidget->IsInViewport();
}

void AVoxelPlayer::ToggleCraftMenu(APlayerController* PC)
{
	if (IsCraftMenuOpen())
	{
		CraftingWidget->RemoveFromParent();
		PC->SetInputMode(FInputModeGameOnly());
		PC->bShowMouseCursor = false;
		return;
	}

	if (!CraftingWidgetClass)
	{
		UE_LOG(LogTemp, Warning, TEXT("Crafting Widget Class non renseigné dans BP_Player."));
		return;
	}
	if (!CraftingWidget) CraftingWidget = CreateWidget<UVoxelCraftingWidget>(PC, CraftingWidgetClass);
	CraftingWidget->AddToViewport();

	FInputModeGameAndUI Mode;
	Mode.SetHideCursorDuringCapture(false);
	PC->SetInputMode(Mode);
	PC->bShowMouseCursor = true;
}
