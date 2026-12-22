#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "InputCoreTypes.h"
#include "VoxelConstants.h"
#include "ChunkManager.h"
#include "VoxelRecipes.h"
#include "VoxelPlayer.generated.h"

class UCameraComponent;
class UStaticMeshComponent;
class UVoxelCraftingWidget;

// Une ligne d'inventaire : un type de bloc (par son NOM) et la quantité possédée.
USTRUCT()
struct FInventorySlot
{
	GENERATED_BODY()

	UPROPERTY() FName Block;
	UPROPERTY() int32 Count = 0;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnInventoryChanged);

// Joueur en première personne. Position de l'Actor = les PIEDS.
// Chaque joueur simule SON déplacement et le signale au serveur.
UCLASS()
class SPACEVOXEL_API AVoxelPlayer : public APawn
{
	GENERATED_BODY()

public:
	AVoxelPlayer();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void PawnClientRestart() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// La planète la plus proche : gravité, blocs et HUD s'y rapportent.
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Voxel")
	TObjectPtr<AChunkManager> ChunkWorld;

	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float WalkSpeed = 5.f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float SprintSpeed = 9.f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float JumpHeight = 1.25f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float Gravity = 25.f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float MouseSensitivity = 0.1f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float GravityTurnSpeed = 14.f;

	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyForward = EKeys::Z;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyBack = EKeys::S;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyLeft = EKeys::Q;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyRight = EKeys::D;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyJump = EKeys::SpaceBar;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeySprint = EKeys::LeftShift;

	UPROPERTY(EditAnywhere, Category = "Voxel|Interact") double ReachBlocks = 6.0;
	UPROPERTY(EditAnywhere, Category = "Voxel|Interact") FKey KeyBreak = EKeys::LeftMouseButton;
	UPROPERTY(EditAnywhere, Category = "Voxel|Interact") FKey KeyPlace = EKeys::RightMouseButton;
	UPROPERTY(EditAnywhere, Category = "Voxel|Interact") FKey KeyNextBlock = EKeys::E;

	uint16 GetSelectedBlock() const { return SelectedBlock; }
	UFUNCTION(BlueprintPure, Category = "Voxel|Inventory")
	int32 CountOf(FName Block) const;

	// --- Crafting ---
	UPROPERTY(EditAnywhere, Category = "Voxel|Craft") TSubclassOf<UVoxelCraftingWidget> CraftingWidgetClass;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyCraftMenu = EKeys::C;
	UFUNCTION(BlueprintPure, Category = "Voxel|Craft")
	const TArray<FVoxelRecipe>& GetRecipes() const { return Recipes; }

	UFUNCTION(BlueprintPure, Category = "Voxel|Craft")
	bool CanCraft(FName RecipeId) const;

	UFUNCTION(BlueprintCallable, Category = "Voxel|Craft")
	void Craft(FName RecipeId);

	// Pour l'interface : se déclenche quand l'inventaire change.
	UPROPERTY(BlueprintAssignable, Category = "Voxel|Inventory")
	FOnInventoryChanged OnInventoryChanged;

	// Console : Fabriquer base:stone_bricks
	UFUNCTION(Exec) void Fabriquer(const FString& RecipeName);

	UFUNCTION(Server, Reliable)
	void ServerCraft(FName RecipeId);

	// Console : Climat -0.5 0 (hôte)   |   Aller 2 (voyage de test)
	UFUNCTION(Exec) void Climat(const FString& Temperature, const FString& Humidite);
	UFUNCTION(Exec) void Aller(int32 Numero);

	// --- Sauvegarde du joueur (fichiers chez l'hôte) ---
	UFUNCTION(Server, Reliable)
	void ServerHello(const FString& Id);

	UFUNCTION(Client, Reliable)
	void ClientRestore(bool bFound, int32 Planet, FVector Blocks);

	// --- RPC : la planète visée est toujours précisée ---
	UFUNCTION(Server, Unreliable)
	void ServerUpdateState(FVector Pos, FRotator Rot);

	UFUNCTION(Server, Reliable)
	void ServerRequestEdit(AChunkManager* Planet, int32 X, int32 Y, int32 Z, FName BlockName);

	UFUNCTION(Server, Reliable)
	void ServerRequestChunk(AChunkManager* Planet, FIntVector Coord);

	UFUNCTION(Client, Reliable)
	void ClientReceiveChunkPart(AChunkManager* Planet, FIntVector Coord, bool bLast, const TArray<uint8>& Data);

	// Demande à l'hôte de créer un corps de ceinture (voyage, ou retour d'un joueur sauvegardé sur un astéroïde).
	UFUNCTION(Server, Reliable)
	void ServerWakeBody(int32 Index);

private:
	struct FChunkRequest
	{
		TWeakObjectPtr<AChunkManager> Planet;
		FIntVector Coord;
		bool operator==(const FChunkRequest& O) const { return Planet == O.Planet && Coord == O.Coord; }
	};

	AChunkManager* FindPlanet(int32 Index) const;
	AChunkManager* FindNearestPlanet() const;
	FString LocalPlayerId() const;
	void SavePlayer() const;

	FString SaveFile;              // hôte : fichier de ce joueur
	bool bHasPosition = false;     // hôte : ne pas sauvegarder avant d'avoir une vraie position
	float SaveTimer = 0.f;

	bool bHelloSent = false;       // client : identité envoyée
	int32 PendingTravel = 0;       // numéro de planète demandé par Aller, en attente de création
	float PendingTravelTime = 0.f;
	bool bWakeSent = false;        // restauration : demande de création déjà envoyée
	bool bRestoreReceived = false;
	bool bHasSavedPlace = false;
	int32 SavedPlanet = 0;
	FVector SavedBlocks = FVector::ZeroVector;
	float RestoreWait = 0.f;
	void UpdateCurrentPlanet();
	void TeleportToPlanet(AChunkManager* Planet);

	FVector MoveAxis(FVector Pos, int32 Axis, double Delta);
	bool Overlaps(const FVector& Feet, const FIntVector& Up) const;
	bool BoxOverlapsBlock(const FVector& Feet, const FIntVector& Up, const FIntVector& Block) const;
	bool UpdateGravity(const FVector& FeetBlocks);
	FVector Depenetrate(FVector Pos) const;

	void HandleBlockInteraction(APlayerController* PC);
	void PublishState(double Dt);
	void ServeChunkRequests();
	void PumpSyncRequests();

	UPROPERTY(VisibleAnywhere) TObjectPtr<UCameraComponent> Camera;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Body;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> SkyDome;

	bool bSkyReady = false;

	UPROPERTY(Replicated) FVector NetPos = FVector::ZeroVector;
	UPROPERTY(Replicated) FRotator NetRot = FRotator::ZeroRotator;
	UPROPERTY(ReplicatedUsing = OnRep_Inventory) TArray<FInventorySlot> Inventory;
	UFUNCTION() void OnRep_Inventory();

	const FVoxelRecipe* FindRecipe(FName Id) const;
	void ToggleCraftMenu(APlayerController* PC);
	bool IsCraftMenuOpen() const;
	UPROPERTY() TObjectPtr<UVoxelCraftingWidget> CraftingWidget;
	TArray<FVoxelRecipe> Recipes;   // mêmes fichiers chez l'hôte et les clients

	void AddToInventory(FName Block);
	bool RemoveFromInventory(FName Block);

	float Pitch = 0.f;
	FVector VisualUp = FVector::UpVector;
	FVector Heading = FVector::ForwardVector;
	FIntVector GravityUp = FIntVector(0, 0, 1);

	bool bInitialized = false;
	bool bGravityFresh = true;
	double VerticalSpeed = 0.0;
	bool bGrounded = false;
	double NetSendTimer = 0.0;
	uint16 SelectedBlock = 0;

	TArray<FChunkRequest> ServerSyncQueue;
	TMap<FIntVector, TArray<uint8>> IncomingChunks;   // les morceaux d'un chunk arrivent à la suite
};
