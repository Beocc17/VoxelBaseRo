#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "InputCoreTypes.h"
#include "VoxelConstants.h"
#include "VoxelPlayer.generated.h"

class UCameraComponent;
class UStaticMeshComponent;
class AChunkManager;

// Joueur en première personne. Position de l'Actor = les PIEDS.
// Chaque joueur simule SON déplacement et le signale au serveur (modèle "le client fait foi" :
// simple et fluide pour du coop entre amis, pas pour de la compétition).
UCLASS()
class SPACEVOXEL_API AVoxelPlayer : public APawn
{
	GENERATED_BODY()

public:
	AVoxelPlayer();
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void PawnClientRestart() override;   // appelée quand CE joueur prend le contrôle de son pion
	
	// Lu par le HUD pour surligner le bloc sélectionné.
	uint16 GetSelectedBlock() const { return SelectedBlock; }

	UPROPERTY(EditAnywhere, Category = "Voxel")
	TObjectPtr<AChunkManager> ChunkWorld;

	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float WalkSpeed = 5.f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float SprintSpeed = 9.f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float JumpHeight = 1.25f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float Gravity = 25.f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float MouseSensitivity = 0.1f;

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

	// --- RPC (appels réseau) ---

	// Client -> serveur : "voici ma position". Non fiable : un paquet perdu est remplacé par le suivant.
	UFUNCTION(Server, Unreliable)
	void ServerUpdateState(FVector Pos, float InYaw, float InPitch);

	// Client -> serveur : "je voudrais mettre ce bloc ici" (BlockName = base:air pour casser).
	// Fiable : une action du joueur ne doit pas se perdre.
	UFUNCTION(Server, Reliable)
	void ServerRequestEdit(int32 X, int32 Y, int32 Z, FName BlockName);

	// Client -> serveur : "ce chunk a-t-il été modifié ?" Fiable, mais envoyé à débit limité.
	UFUNCTION(Server, Reliable)
	void ServerRequestChunk(FIntVector Coord);

	// Serveur -> ce client : un morceau de l'état d'un chunk. bLast = dernier morceau du chunk.
	// L'ordre des appels fiables sur un même acteur est garanti : on recolle simplement les morceaux.
	UFUNCTION(Client, Reliable)
	void ClientReceiveChunkPart(FIntVector Coord, bool bLast, const TArray<uint8>& Data);

private:
	FVector MoveAxis(FVector Pos, int32 Axis, double Delta);
	bool Overlaps(const FVector& Feet) const;
	bool BoxOverlapsBlock(const FVector& Feet, const FIntVector& Block) const;

	void HandleBlockInteraction(APlayerController* PC);
	void PublishState(double Dt);   // envoie notre état aux autres joueur
	void ServeChunkRequests();   // serveur : répond aux demandes de ce joueur
	void PumpSyncRequests();     // client : envoie les demandes en attente

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UCameraComponent> Camera;

	// Silhouette visible par les AUTRES joueurs (cachée pour nous : on la verrait de l'intérieur).
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UStaticMeshComponent> Body;

	// État publié, reçu par les autres joueurs. COND_SkipOwner : on ne se renvoie pas sa propre position.
	UPROPERTY(Replicated) FVector NetPos = FVector::ZeroVector;
	UPROPERTY(Replicated) float NetYaw = 0.f;
	UPROPERTY(Replicated) float NetPitch = 0.f;

	float Yaw = 0.f;
	float Pitch = 0.f;
	double VerticalSpeed = 0.0;
	bool bGrounded = false;
	FVector SpawnPos = FVector::ZeroVector;
	double NetSendTimer = 0.0;
	uint16 SelectedBlock = 0;
	TArray<FIntVector> ServerSyncQueue;               // serveur : chunks demandés par ce joueur
	TMap<FIntVector, TArray<uint8>> IncomingChunks;   // client : morceaux en cours de réception
};