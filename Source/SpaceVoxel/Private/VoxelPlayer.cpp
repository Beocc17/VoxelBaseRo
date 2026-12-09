#include "VoxelPlayer.h"
#include "ChunkManager.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Engine.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	constexpr double Radius = 0.3;
	constexpr double Height = 1.8;
	constexpr double EyeHeight = 1.6;
	constexpr double Skin = 0.001;
	constexpr double MaxFallSpeed = 15.0;
	constexpr double NetSendInterval = 1.0 / 30.0;   // 30 envois par seconde
}

AVoxelPlayer::AVoxelPlayer()
{
	PrimaryActorTick.bCanEverTick = true;

	// Le GameMode crée un pion par joueur : plus d'auto-possession du joueur 0.
	AutoPossessPlayer = EAutoReceiveInput::Disabled;

	bReplicates = true;
	// On réplique la position NOUS-MÊMES (NetPos). La réplication de mouvement intégrée renverrait
	// aussi la position au joueur qui contrôle ce pion, ce qui le tirerait en arrière en permanence.
	SetReplicateMovement(false);

	bUseControllerRotationYaw = false;
	bUseControllerRotationPitch = false;
	bUseControllerRotationRoll = false;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(Root);
	Camera->SetRelativeLocation(FVector(0.0, 0.0, EyeHeight * VoxelConstants::BlockSize));

	// Silhouette : le cube de base d'Unreal (100 cm), étiré aux dimensions du joueur.
	Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(Root);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeMesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (CubeMesh.Succeeded()) Body->SetStaticMesh(CubeMesh.Object);
	Body->SetRelativeScale3D(FVector(Radius * 2.0, Radius * 2.0, Height));
	Body->SetRelativeLocation(FVector(0.0, 0.0, Height * 0.5 * VoxelConstants::BlockSize));   // le cube est centré
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Body->SetOwnerNoSee(true);   // invisible pour le joueur qui l'incarne
}

void AVoxelPlayer::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(AVoxelPlayer, NetPos, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(AVoxelPlayer, NetYaw, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(AVoxelPlayer, NetPitch, COND_SkipOwner);
}

void AVoxelPlayer::PawnClientRestart()
{
	Super::PawnClientRestart();

	// Appelée chez le joueur qui contrôle ce pion : on prend la souris et on mémorise le point de départ.
	SpawnPos = GetActorLocation() / VoxelConstants::BlockSize;
	Yaw = GetActorRotation().Yaw;

	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		PC->SetInputMode(FInputModeGameOnly());
		PC->bShowMouseCursor = false;
	}
}

void AVoxelPlayer::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	// Cherche le monde (paresseusement : l'ordre de création des acteurs n'est pas garanti en réseau).
	if (!ChunkWorld)
	{
		ChunkWorld = Cast<AChunkManager>(
			UGameplayStatics::GetActorOfClass(this, AChunkManager::StaticClass()));
		if (!ChunkWorld) return;
	}

	// Le serveur répond aux demandes de chunks de ce joueur (y compris des pions distants).
	if (HasAuthority()) ServeChunkRequests();

	// --- Pion d'un AUTRE joueur ---
	if (!IsLocallyControlled())
	{
		// Sur le serveur, la position de ce pion est posée directement par ServerUpdateState.
		// Sur un client, on glisse en douceur vers le dernier état reçu.
		if (!HasAuthority() && !NetPos.IsNearlyZero())
		{
			SetActorLocation(FMath::VInterpTo(GetActorLocation(), NetPos, DeltaSeconds, 15.f));
			SetActorRotation(FRotator(0.f, NetYaw, 0.f));
		}
		return;
	}

	// --- NOTRE pion : entrées et simulation locale ---
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC) return;

	const double Dt = FMath::Min(DeltaSeconds, 0.05f);

	// Regard
	float MouseX = 0.f, MouseY = 0.f;
	PC->GetInputMouseDelta(MouseX, MouseY);
	Yaw += MouseX * MouseSensitivity;
	Pitch = FMath::Clamp(Pitch + MouseY * MouseSensitivity, -89.f, 89.f);
	SetActorRotation(FRotator(0.f, Yaw, 0.f));
	Camera->SetRelativeRotation(FRotator(Pitch, 0.f, 0.f));

	// Si le chunk sous nos pieds n'est pas chargé, on attend : sinon on le traverserait.
	const FVector F = GetActorLocation() / VoxelConstants::BlockSize;
	const bool bGroundLoaded = ChunkWorld->IsBlockLoaded(
		FMath::FloorToInt(F.X), FMath::FloorToInt(F.Y), FMath::FloorToInt(F.Z));

	if (bGroundLoaded)
	{
		const double H = (PC->IsInputKeyDown(KeyRight) ? 1.0 : 0.0) - (PC->IsInputKeyDown(KeyLeft) ? 1.0 : 0.0);
		const double V = (PC->IsInputKeyDown(KeyForward) ? 1.0 : 0.0) - (PC->IsInputKeyDown(KeyBack) ? 1.0 : 0.0);

		const FRotationMatrix YawMatrix(FRotator(0.f, Yaw, 0.f));
		FVector Wish = YawMatrix.GetUnitAxis(EAxis::X) * V + YawMatrix.GetUnitAxis(EAxis::Y) * H;
		if (Wish.SizeSquared() > 1.0) Wish.Normalize();

		const double Speed = PC->IsInputKeyDown(KeySprint) ? SprintSpeed : WalkSpeed;
		const FVector Horizontal = Wish * (Speed * Dt);

		if (bGrounded && PC->WasInputKeyJustPressed(KeyJump))
		{
			VerticalSpeed = FMath::Sqrt(2.0 * Gravity * JumpHeight);
		}
		VerticalSpeed = FMath::Max(VerticalSpeed - Gravity * Dt, -MaxFallSpeed);

		FVector Pos = GetActorLocation() / VoxelConstants::BlockSize;
		Pos = MoveAxis(Pos, 0, Horizontal.X);
		Pos = MoveAxis(Pos, 1, Horizontal.Y);

		bGrounded = false;
		Pos = MoveAxis(Pos, 2, VerticalSpeed * Dt);

		if (ChunkWorld->IsOutOfBounds(Pos))
		{
			Pos = SpawnPos;
			VerticalSpeed = 0.0;
		}

		SetActorLocation(Pos * VoxelConstants::BlockSize);
	}
	else
	{
		VerticalSpeed = 0.0;
	}

	// Un client demande au serveur l'état des chunks qu'il vient de charger.
	if (!HasAuthority()) PumpSyncRequests();
	HandleBlockInteraction(PC);
	PublishState(Dt);
}

void AVoxelPlayer::PublishState(double Dt)
{
	if (HasAuthority())
	{
		// Hôte ou jeu solo : on publie directement, la réplication fait le reste.
		NetPos = GetActorLocation();
		NetYaw = Yaw;
		NetPitch = Pitch;
		return;
	}

	NetSendTimer += Dt;
	if (NetSendTimer >= NetSendInterval)
	{
		NetSendTimer = 0.0;
		ServerUpdateState(GetActorLocation(), Yaw, Pitch);
	}
}

void AVoxelPlayer::ServerUpdateState_Implementation(FVector Pos, float InYaw, float InPitch)
{
	// Exécutée sur le SERVEUR, pour le pion de ce client.
	if (Pos.ContainsNaN()) return;   // paquet invalide : on l'ignore

	SetActorLocation(Pos);
	SetActorRotation(FRotator(0.f, InYaw, 0.f));

	// Les autres clients reçoivent ces valeurs par la réplication.
	NetPos = Pos;
	NetYaw = InYaw;
	NetPitch = InPitch;
}

void AVoxelPlayer::ServerRequestEdit_Implementation(int32 X, int32 Y, int32 Z, FName BlockName)
{
	// Exécutée sur le SERVEUR. Un client ne décide jamais : il demande, le serveur vérifie.
	if (!ChunkWorld) return;

	// 1. Portée : le client prétend viser ce bloc, mais est-il assez près ?
	const FVector Eye = GetActorLocation() / VoxelConstants::BlockSize + FVector(0.0, 0.0, EyeHeight);
	const FVector Center(X + 0.5, Y + 0.5, Z + 0.5);
	if (FVector::Dist(Eye, Center) > ReachBlocks + 2.0) return;   // petite marge pour la latence

	// 2. Cohérence avec le monde du serveur (bloc connu, cible valide).
	if (!ChunkWorld->CanApplyEdit(X, Y, Z, BlockName)) return;

	// 3. On n'enferme pas un joueur dans un bloc qu'il pose lui-même.
	const bool bPlacing = ChunkWorld->GetRegistry().FindId(BlockName) != BlockIds::Air;
	if (bPlacing && BoxOverlapsBlock(GetActorLocation() / VoxelConstants::BlockSize, FIntVector(X, Y, Z))) return;

	// 4. Accepté : exécuté chez le serveur ET chez tous les clients.
	ChunkWorld->MulticastBlockEdit(X, Y, Z, BlockName);
}

FVector AVoxelPlayer::MoveAxis(FVector Pos, int32 Axis, double Delta)
{
	if (Delta == 0.0) return Pos;

	Pos[Axis] += Delta;
	if (!Overlaps(Pos)) return Pos;

	switch (Axis)
	{
	case 0:
		Pos.X = Delta > 0.0
			? FMath::FloorToDouble(Pos.X + Radius) - Radius - Skin
			: FMath::CeilToDouble(Pos.X - Radius) + Radius + Skin;
		break;

	case 1:
		Pos.Y = Delta > 0.0
			? FMath::FloorToDouble(Pos.Y + Radius) - Radius - Skin
			: FMath::CeilToDouble(Pos.Y - Radius) + Radius + Skin;
		break;

	case 2:
		if (Delta > 0.0)
		{
			Pos.Z = FMath::FloorToDouble(Pos.Z + Height) - Height - Skin;
		}
		else
		{
			Pos.Z = FMath::FloorToDouble(Pos.Z) + 1.0 + Skin;
			bGrounded = true;
		}
		VerticalSpeed = 0.0;
		break;
	}
	return Pos;
}

bool AVoxelPlayer::Overlaps(const FVector& Feet) const
{
	const int32 X0 = FMath::FloorToInt(Feet.X - Radius);
	const int32 X1 = FMath::FloorToInt(Feet.X + Radius - 0.0001);
	const int32 Y0 = FMath::FloorToInt(Feet.Y - Radius);
	const int32 Y1 = FMath::FloorToInt(Feet.Y + Radius - 0.0001);
	const int32 Z0 = FMath::FloorToInt(Feet.Z);
	const int32 Z1 = FMath::FloorToInt(Feet.Z + Height - 0.0001);

	for (int32 Z = Z0; Z <= Z1; Z++)
		for (int32 Y = Y0; Y <= Y1; Y++)
			for (int32 X = X0; X <= X1; X++)
			{
				if (ChunkWorld->IsSolid(X, Y, Z)) return true;
			}
	return false;
}

bool AVoxelPlayer::BoxOverlapsBlock(const FVector& Feet, const FIntVector& Block) const
{
	return Feet.X - Radius < Block.X + 1 && Feet.X + Radius > Block.X
		&& Feet.Y - Radius < Block.Y + 1 && Feet.Y + Radius > Block.Y
		&& Feet.Z < Block.Z + 1 && Feet.Z + Height > Block.Z;
}

void AVoxelPlayer::HandleBlockInteraction(APlayerController* PC)
{
	const FBlockRegistry& Reg = ChunkWorld->GetRegistry();

	if (SelectedBlock == BlockIds::Air || SelectedBlock >= Reg.Num())
	{
		const uint16 Stone = Reg.FindId(FName(TEXT("base:stone")));
		SelectedBlock = (Stone != FBlockRegistry::InvalidId) ? Stone : 1;
	}

	// E ou molette vers le bas : bloc suivant. Molette vers le haut : bloc précédent.
	// On tourne en boucle sur les blocs 1..Num-1 (le 0, l'air, est exclu).
	int32 Delta = 0;
	if (PC->WasInputKeyJustPressed(KeyNextBlock) || PC->WasInputKeyJustPressed(EKeys::MouseScrollDown)) Delta = 1;
	if (PC->WasInputKeyJustPressed(EKeys::MouseScrollUp)) Delta = -1;

	if (Delta != 0 && Reg.Num() > 1)
	{
		const int32 Count = Reg.Num() - 1;
		const int32 Index = static_cast<int32>(SelectedBlock) - 1 + Delta;
		SelectedBlock = static_cast<uint16>(1 + ((Index % Count) + Count) % Count);   // modulo sûr pour les négatifs
	}

	const bool bBreak = PC->WasInputKeyJustPressed(KeyBreak);
	const bool bPlace = PC->WasInputKeyJustPressed(KeyPlace);
	if (!bBreak && !bPlace) return;

	const FVector Origin = Camera->GetComponentLocation() / VoxelConstants::BlockSize;
	const FVector Dir = Camera->GetForwardVector();

	FIntVector Hit, Place;
	if (!ChunkWorld->RaycastBlock(Origin, Dir, ReachBlocks, Hit, Place)) return;

	// On ne modifie plus rien ici : on DEMANDE au serveur, qui décide puis diffuse à tout le monde.
	// (Si on EST le serveur, cet appel s'exécute directement.)
	if (bBreak)
	{
		ServerRequestEdit(Hit.X, Hit.Y, Hit.Z, Reg.Get(BlockIds::Air).Name);
	}
	else
	{
		const FVector Feet = GetActorLocation() / VoxelConstants::BlockSize;
		if (!BoxOverlapsBlock(Feet, Place))
		{
			ServerRequestEdit(Place.X, Place.Y, Place.Z, Reg.Get(SelectedBlock).Name);
		}
	}
}

void AVoxelPlayer::ServerRequestChunk_Implementation(FIntVector Coord)
{
	// Exécutée sur le SERVEUR. On ne fait confiance à rien : coordonnée plausible, file bornée.
	if (!ChunkWorld || !ChunkWorld->IsValidSyncCoord(Coord)) return;
	if (ServerSyncQueue.Num() >= 1024) return;

	ServerSyncQueue.AddUnique(Coord);
}

void AVoxelPlayer::ServeChunkRequests()
{
	constexpr int32 MaxChunksPerFrame = 2;   // débit : trop de messages fiables non acquittés coupent la connexion
	constexpr int32 PartSize = 30000;        // octets par morceau

	for (int32 n = 0; n < MaxChunksPerFrame && ServerSyncQueue.Num() > 0; n++)
	{
		const FIntVector Coord = ServerSyncQueue[0];
		ServerSyncQueue.RemoveAt(0);

		TArray<uint8> Bytes;
		if (!ChunkWorld->BuildChunkSyncPayload(Coord, Bytes)) continue;   // identique à la seed

		for (int32 Offset = 0; Offset < Bytes.Num(); Offset += PartSize)
		{
			const int32 Len = FMath::Min(PartSize, Bytes.Num() - Offset);
			TArray<uint8> Part;
			Part.Append(Bytes.GetData() + Offset, Len);
			ClientReceiveChunkPart(Coord, Offset + Len >= Bytes.Num(), Part);
		}
	}
}

void AVoxelPlayer::ClientReceiveChunkPart_Implementation(FIntVector Coord, bool bLast, const TArray<uint8>& Data)
{
	// Exécutée chez le CLIENT : on recolle les morceaux dans l'ordre d'arrivée.
	TArray<uint8>& Buffer = IncomingChunks.FindOrAdd(Coord);
	Buffer.Append(Data);
	if (!bLast) return;

	if (ChunkWorld) ChunkWorld->ApplyChunkSync(Coord, Buffer);
	IncomingChunks.Remove(Coord);
}

void AVoxelPlayer::PumpSyncRequests()
{
	TArray<FIntVector> Requests;
	ChunkWorld->TakeSyncRequests(4, Requests);   // 4 par frame au maximum
	for (const FIntVector& Coord : Requests)
	{
		ServerRequestChunk(Coord);
	}
}