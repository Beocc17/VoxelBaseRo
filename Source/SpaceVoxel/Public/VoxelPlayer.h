#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "InputCoreTypes.h"   // FKey et EKeys
#include "VoxelConstants.h"
#include "VoxelPlayer.generated.h"


class UCameraComponent;
class AChunkManager;

// Joueur en première personne, avec collisions sur la grille de blocs.
// Position de l'Actor = les PIEDS. Pas de Character Movement : tout est ici.
UCLASS()
class SPACEVOXEL_API AVoxelPlayer : public APawn
{
	GENERATED_BODY()

public:
	AVoxelPlayer();
	virtual void Tick(float DeltaSeconds) override;

	// Le monde à interroger. Trouvé automatiquement au démarrage s'il est vide.
	UPROPERTY(EditAnywhere, Category = "Voxel")
	TObjectPtr<AChunkManager> ChunkWorld;

	// --- Gameplay (en blocs) ---
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float WalkSpeed = 5.f;      // blocs/s
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float SprintSpeed = 9.f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float JumpHeight = 1.25f;   // monte sur 1 bloc
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float Gravity = 25.f;       // blocs/s²
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float MouseSensitivity = 0.1f;

	// --- Interaction avec les blocs ---
	UPROPERTY(EditAnywhere, Category = "Voxel|Interact") double ReachBlocks = 6.0;   // portée en blocs
	UPROPERTY(EditAnywhere, Category = "Voxel|Interact") FKey KeyBreak = EKeys::LeftMouseButton;
	UPROPERTY(EditAnywhere, Category = "Voxel|Interact") FKey KeyPlace = EKeys::RightMouseButton;
	UPROPERTY(EditAnywhere, Category = "Voxel|Interact") FKey KeyNextBlock = EKeys::E;

	// --- Touches (modifiables dans Details) : AZERTY par défaut ---
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyForward = EKeys::Z;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyBack = EKeys::S;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyLeft = EKeys::Q;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyRight = EKeys::D;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyJump = EKeys::SpaceBar;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeySprint = EKeys::LeftShift;

protected:
	virtual void BeginPlay() override;

private:
	// Déplace la boîte le long d'UN axe (0=X, 1=Y, 2=Z=vertical). Recale si collision.
	FVector MoveAxis(FVector Pos, int32 Axis, double Delta);

	// Casser / poser un bloc selon les clics.
	void HandleBlockInteraction(APlayerController* PC);

	// Vrai si la boîte du joueur (pieds en Feet, en blocs) chevauche la case Block.
	bool BoxOverlapsBlock(const FVector& Feet, const FIntVector& Block) const;

	uint16 SelectedBlock = 0;   // 0 = pas encore choisi (résolu au premier usage)

	// Vrai si la boîte du joueur (pieds en Feet, en blocs) touche un bloc solide.
	bool Overlaps(const FVector& Feet) const;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UCameraComponent> Camera;

	float Yaw = 0.f;
	float Pitch = 0.f;
	double VerticalSpeed = 0.0;  // blocs/s, positif = monte
	bool bGrounded = false;
	FVector SpawnPos = FVector::ZeroVector;
};