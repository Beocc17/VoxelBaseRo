#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "InputCoreTypes.h"
#include "VoxelConstants.h"
#include "VoxelPlayer.generated.h"

class UCameraComponent;
class UStaticMeshComponent;
class AChunkManager;

// Une ligne d'inventaire : un type de bloc (par son NOM) et la quantité possédée.
USTRUCT()
struct FInventorySlot
{
	GENERATED_BODY()

	UPROPERTY() FName Block;
	UPROPERTY() int32 Count = 0;
};
// Joueur en première personne sur une planète. Position de l'Actor = les PIEDS.
// Le "haut" est l'axe du monde le plus proche de la direction centre -> joueur (gravité par axe dominant).
// Chaque joueur simule SON déplacement et le signale au serveur (le client fait foi : simple et
// fluide pour du coop entre amis, pas pour de la compétition).
UCLASS()
class SPACEVOXEL_API AVoxelPlayer : public APawn
{
	GENERATED_BODY()

public:
	AVoxelPlayer();
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void PawnClientRestart() override;

	UPROPERTY(EditAnywhere, Category = "Voxel")
	TObjectPtr<AChunkManager> ChunkWorld;

	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float WalkSpeed = 5.f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float SprintSpeed = 9.f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float JumpHeight = 1.25f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float Gravity = 25.f;
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float MouseSensitivity = 0.1f;

	// Vitesse du rattrapage visuel lors d'un changement de gravité (plus grand = plus brusque).
	UPROPERTY(EditAnywhere, Category = "Voxel|Move") float GravityTurnSpeed = 14.f;

	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyForward = EKeys::Z;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyBack    = EKeys::S;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyLeft    = EKeys::Q;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyRight   = EKeys::D;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeyJump    = EKeys::SpaceBar;
	UPROPERTY(EditAnywhere, Category = "Voxel|Input") FKey KeySprint  = EKeys::LeftShift;

	UPROPERTY(EditAnywhere, Category = "Voxel|Interact") double ReachBlocks = 6.0;
	UPROPERTY(EditAnywhere, Category = "Voxel|Interact") FKey KeyBreak     = EKeys::LeftMouseButton;
	UPROPERTY(EditAnywhere, Category = "Voxel|Interact") FKey KeyPlace     = EKeys::RightMouseButton;
	UPROPERTY(EditAnywhere, Category = "Voxel|Interact") FKey KeyNextBlock = EKeys::E;

	// Lu par le HUD pour surligner le bloc sélectionné.
	uint16 GetSelectedBlock() const { return SelectedBlock; }

	// Quantité possédée d'un bloc (lu par le HUD).
	int32 CountOf(FName Block) const;

	// --- RPC (appels réseau) ---

	// Client -> serveur : "voici ma position et mon orientation". Non fiable : un paquet perdu est remplacé par le suivant.
	UFUNCTION(Server, Unreliable)
	void ServerUpdateState(FVector Pos, FRotator Rot);

	// Client -> serveur : "je voudrais mettre ce bloc ici" (BlockName = base:air pour casser).
	UFUNCTION(Server, Reliable)
	void ServerRequestEdit(int32 X, int32 Y, int32 Z, FName BlockName);

	// Client -> serveur : "ce chunk a-t-il été modifié ?"
	UFUNCTION(Server, Reliable)
	void ServerRequestChunk(FIntVector Coord);

	// Serveur -> ce client : un morceau de l'état d'un chunk. bLast = dernier morceau.
	UFUNCTION(Client, Reliable)
	void ClientReceiveChunkPart(FIntVector Coord, bool bLast, const TArray<uint8>& Data);

	// Console : Climat -0.5 0
	UFUNCTION(Exec)
	void Climat(float Temperature, float Humidite);

private:
	// Déplace la boîte le long d'UN axe monde (0=X, 1=Y, 2=Z). Recale si collision.
	FVector MoveAxis(FVector Pos, int32 Axis, double Delta);

	// Vrai si la boîte du joueur (pieds en Feet, haut = Up) touche un bloc solide.
	bool Overlaps(const FVector& Feet, const FIntVector& Up) const;

	// Vrai si la boîte du joueur chevauche la case Block (sert à interdire de se poser un bloc dessus).
	bool BoxOverlapsBlock(const FVector& Feet, const FIntVector& Up, const FIntVector& Block) const;

	// Recalcule l'axe de gravité. Renvoie vrai s'il vient de changer.
	bool UpdateGravity(const FVector& FeetBlocks);

	// Après un basculement : repousse la boîte vers le haut tant qu'elle est dans un bloc.
	FVector Depenetrate(FVector Pos) const;

	void HandleBlockInteraction(APlayerController* PC);
	void PublishState(double Dt);   // envoie notre état aux autres joueurs
	void ServeChunkRequests();      // serveur : répond aux demandes de ce joueur
	void PumpSyncRequests();        // client : envoie les demandes en attente

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UCameraComponent> Camera;

	// Silhouette visible par les AUTRES joueurs (cachée pour nous).
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UStaticMeshComponent> Body;

	// Dôme de ciel : énorme sphère étoilée centrée sur nous, visible de nous seuls.
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UStaticMeshComponent> SkyDome;

	bool bSkyReady = false;   // le matériau du ciel a été appliqué

	// État publié, reçu par les autres joueurs. COND_SkipOwner : on ne se renvoie pas sa propre position.
	UPROPERTY(Replicated) FVector NetPos = FVector::ZeroVector;
	UPROPERTY(Replicated) FRotator NetRot = FRotator::ZeroRotator;

	// Inventaire géré par le SERVEUR, répliqué au seul propriétaire du pion.
	UPROPERTY(Replicated)
	TArray<FInventorySlot> Inventory;

	void AddToInventory(FName Block);
	bool RemoveFromInventory(FName Block);   // faux si on n'en possède pas

	float Pitch = 0.f;

	FVector VisualUp = FVector::UpVector;        // haut visuel : direction centre -> joueur (continu)
	FVector Heading = FVector::ForwardVector;    // cap du regard, toujours tangent au sol visuel

	// Le haut, toujours un axe exact : (±1,0,0), (0,±1,0) ou (0,0,±1).
	FIntVector GravityUp = FIntVector(0, 0, 1);

	bool bInitialized = false;     // première frame locale faite
	bool bGravityFresh = true;     // prochaine mise à jour : choisir l'axe sans seuil (spawn, respawn)

	double VerticalSpeed = 0.0;    // blocs/s, positif = vers le haut (le long de GravityUp)
	bool bGrounded = false;
	FVector SpawnPos = FVector::ZeroVector;
	double NetSendTimer = 0.0;
	uint16 SelectedBlock = 0;

	TArray<FIntVector> ServerSyncQueue;               // serveur : chunks demandés par ce joueur
	TMap<FIntVector, TArray<uint8>> IncomingChunks;   // client : morceaux en cours de réception
};