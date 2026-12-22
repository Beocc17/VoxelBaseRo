#include "VoxelPlayer.h"
#include "ChunkManager.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Guid.h"
#include "Kismet/GameplayStatics.h"

namespace
{
	constexpr double Radius = 0.3;
	constexpr double Height = 1.8;
	constexpr double EyeHeight = 1.6;
	constexpr double Skin = 0.001;
	constexpr double MaxFallSpeed = 15.0;
	constexpr double NetSendInterval = 1.0 / 30.0;

	void BoxOffsets(const FIntVector& Up, FVector& MinOff, FVector& MaxOff)
	{
		MinOff = FVector(-Radius, -Radius, -Radius);
		MaxOff = FVector(Radius, Radius, Radius);
		for (int32 a = 0; a < 3; a++)
		{
			if (Up[a] > 0) { MinOff[a] = 0.0;     MaxOff[a] = Height; }
			else if (Up[a] < 0) { MinOff[a] = -Height; MaxOff[a] = 0.0; }
		}
	}

	FIntVector AxisFromVector(const FVector& V)
	{
		int32 Best = 0;
		for (int32 a = 1; a < 3; a++)
		{
			if (FMath::Abs(V[a]) > FMath::Abs(V[Best])) Best = a;
		}
		FIntVector R(0, 0, 0);
		R[Best] = V[Best] >= 0.0 ? 1 : -1;
		return R;
	}

	int32 AxisIndex(const FIntVector& Up)
	{
		return Up.X != 0 ? 0 : (Up.Y != 0 ? 1 : 2);
	}

	// Distance d'un point à la surface d'une planète, en cm.
	double SurfaceDistance(const AChunkManager* Planet, const FVector& Location)
	{
		return FVector::Dist(Location, Planet->GetActorLocation())
			- Planet->GetPlanet().OuterRadius() * VoxelConstants::BlockSize;
	}
}

AVoxelPlayer::AVoxelPlayer()
{
	PrimaryActorTick.bCanEverTick = true;
	AutoPossessPlayer = EAutoReceiveInput::Disabled;
	bReplicates = true;
	bAlwaysRelevant = true;   // les joueurs restent visibles d'une planète à l'autre
	SetReplicateMovement(false);

	bUseControllerRotationYaw = false;
	bUseControllerRotationPitch = false;
	bUseControllerRotationRoll = false;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(Root);
	Camera->SetRelativeLocation(FVector(0.0, 0.0, EyeHeight * VoxelConstants::BlockSize));

	Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(Root);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeMesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (CubeMesh.Succeeded()) Body->SetStaticMesh(CubeMesh.Object);
	Body->SetRelativeScale3D(FVector(Radius * 2.0, Radius * 2.0, Height));
	Body->SetRelativeLocation(FVector(0.0, 0.0, Height * 0.5 * VoxelConstants::BlockSize));
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Body->SetOwnerNoSee(true);

	SkyDome = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SkyDome"));
	SkyDome->SetupAttachment(Root);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (SphereMesh.Succeeded()) SkyDome->SetStaticMesh(SphereMesh.Object);
	SkyDome->SetRelativeScale3D(FVector(2000000.0));   // rayon de 25 km : au-delà des planètes
	SkyDome->SetUsingAbsoluteRotation(true);
	SkyDome->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SkyDome->SetCastShadow(false);
	SkyDome->bAffectDynamicIndirectLighting = false;
	SkyDome->bAffectDistanceFieldLighting = false;
	SkyDome->SetOnlyOwnerSee(true);
	SkyDome->SetVisibility(false);
}

void AVoxelPlayer::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(AVoxelPlayer, NetPos, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(AVoxelPlayer, NetRot, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(AVoxelPlayer, Inventory, COND_OwnerOnly);
}

void AVoxelPlayer::BeginPlay()
{
	Super::BeginPlay();
	Recipes = VoxelRecipes::Load();
}

void AVoxelPlayer::PawnClientRestart()
{
	Super::PawnClientRestart();
	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		PC->SetInputMode(FInputModeGameOnly());
		PC->bShowMouseCursor = false;
	}
}

AChunkManager* AVoxelPlayer::FindPlanet(int32 Index) const
{
	for (TActorIterator<AChunkManager> It(GetWorld()); It; ++It)
	{
		if (It->PlanetIndex == Index && It->IsWorldReady()) return *It;
	}
	return nullptr;
}

void AVoxelPlayer::UpdateCurrentPlanet()
{
	const FVector Location = GetActorLocation();
	AChunkManager* Best = ChunkWorld;
	// Marge de 50 m pour ne pas hésiter entre deux planètes.
	double BestDist = Best ? SurfaceDistance(Best, Location) - 5000.0 : TNumericLimits<double>::Max();

	for (TActorIterator<AChunkManager> It(GetWorld()); It; ++It)
	{
		if (!It->IsWorldReady()) continue;
		const double D = SurfaceDistance(*It, Location);
		if (D < BestDist) { Best = *It; BestDist = D; }
	}

	if (Best != ChunkWorld)
	{
		ChunkWorld = Best;
		bGravityFresh = true;
		VerticalSpeed = 0.0;
	}
}

void AVoxelPlayer::TeleportToPlanet(AChunkManager* Planet)
{
	ChunkWorld = Planet;

	// Arrivée à l'équateur, côté +X, quelques blocs au-dessus du plus haut relief.
	const FVector Blocks(Planet->GetPlanet().OuterRadius() + 3.0, 0.0, 0.0);
	SetActorLocation(Planet->BlocksToWorld(Blocks));
	VisualUp = FVector::XAxisVector;
	Heading = FVector::UpVector;
	bGravityFresh = true;
	VerticalSpeed = 0.0;
	bInitialized = true;
}

void AVoxelPlayer::Aller(int32 Numero)
{
	if (Numero < 1) return;

	if (AChunkManager* Planet = FindPlanet(Numero - 1))
	{
		TeleportToPlanet(Planet);
		return;
	}

	// Corps pas encore créé (astéroïde de ceinture) : l'hôte le crée, puis Tick fait le voyage.
	PendingTravel = Numero;
	PendingTravelTime = 0.f;
	ServerWakeBody(Numero - 1);
	if (GEngine) GEngine->AddOnScreenDebugMessage(-1, 3.f, FColor::Yellow, TEXT("Voyage en préparation..."));
}

void AVoxelPlayer::ServerWakeBody_Implementation(int32 Index)
{
	if (AStarSystemManager* System = Cast<AStarSystemManager>(
		UGameplayStatics::GetActorOfClass(this, AStarSystemManager::StaticClass())))
	{
		System->WakeBody(Index);
	}
}

void AVoxelPlayer::Climat(const FString& Temperature, const FString& Humidite)
{
	if (!HasAuthority() || !ChunkWorld)
	{
		if (GEngine) GEngine->AddOnScreenDebugMessage(-1, 3.f, FColor::Red, TEXT("Seul l'hôte peut changer le climat."));
		return;
	}
	ChunkWorld->SetClimateTarget(
		FCString::Atof(*Temperature.Replace(TEXT(","), TEXT("."))),
		FCString::Atof(*Humidite.Replace(TEXT(","), TEXT("."))));
}

void AVoxelPlayer::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (HasAuthority())
	{
		ServeChunkRequests();

		SaveTimer += DeltaSeconds;
		if (SaveTimer >= 10.f)
		{
			SaveTimer = 0.f;
			SavePlayer();
		}
	}

	// --- Pion d'un AUTRE joueur ---
	if (!IsLocallyControlled())
	{
		if (!HasAuthority() && !NetPos.IsNearlyZero())
		{
			// Grand saut (téléportation) : pas de glissade à travers l'espace.
			if (FVector::Dist(GetActorLocation(), NetPos) > 5000.0) SetActorLocation(NetPos);

			const double Alpha = 1.0 - FMath::Exp(-15.0 * DeltaSeconds);
			SetActorLocation(FMath::VInterpTo(GetActorLocation(), NetPos, DeltaSeconds, 15.f));
			SetActorRotation(FQuat::Slerp(GetActorQuat(), NetRot.Quaternion(), Alpha));
		}
		return;
	}

	// --- NOTRE pion ---
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC) return;

	// Arrivée : on demande d'abord à l'hôte où nous étions.
	if (!bInitialized)
	{
		AChunkManager* Home = FindPlanet(0);
		if (!Home) return;
		if (!bHelloSent)
		{
			bHelloSent = true;
			ServerHello(LocalPlayerId());
		}
		if (!bRestoreReceived) return;

		AChunkManager* Saved = bHasSavedPlace ? FindPlanet(SavedPlanet) : nullptr;
		if (bHasSavedPlace && !Saved)
		{
			// Sauvegardé sur un astéroïde de ceinture : l'hôte doit d'abord le créer.
			if (!bWakeSent)
			{
				bWakeSent = true;
				ServerWakeBody(SavedPlanet);
			}
			RestoreWait += DeltaSeconds;
			if (RestoreWait < 5.f) return;   // la planète n'est pas encore arrivée du réseau
		}

		TeleportToPlanet(Saved ? Saved : Home);
		if (Saved)
		{
			SetActorLocation(Saved->BlocksToWorld(SavedBlocks));
			VisualUp = (SavedBlocks - Saved->GetPlanet().Center).GetSafeNormal();
		}
	}

	// Voyage vers un corps de ceinture : on attend que l'hôte l'ait créé.
	if (PendingTravel > 0)
	{
		if (AChunkManager* Target = FindPlanet(PendingTravel - 1))
		{
			PendingTravel = 0;
			TeleportToPlanet(Target);
		}
		else
		{
			PendingTravelTime += DeltaSeconds;
			if (PendingTravelTime > 8.f)
			{
				PendingTravel = 0;
				if (GEngine) GEngine->AddOnScreenDebugMessage(-1, 3.f, FColor::Red, TEXT("Planète inconnue (ou sans sol)."));
			}
		}
	}

	UpdateCurrentPlanet();

	if (!bSkyReady && ChunkWorld->SkyMaterial)
	{
		SkyDome->SetMaterial(0, ChunkWorld->SkyMaterial);
		SkyDome->SetVisibility(true);
		bSkyReady = true;
	}

	const double Dt = FMath::Min(DeltaSeconds, 0.05f);

	float MouseX = 0.f, MouseY = 0.f;
	if (PC->WasInputKeyJustPressed(KeyCraftMenu)) ToggleCraftMenu(PC);
	const bool bMenu = IsCraftMenuOpen();
	if (!bMenu) PC->GetInputMouseDelta(MouseX, MouseY);   // menu ouvert : la caméra ne bouge pas
	Pitch = FMath::Clamp(Pitch + MouseY * MouseSensitivity, -89.f, 89.f);

	// --- Gravité LOGIQUE : axe dominant ---
	FVector Pos = ChunkWorld->WorldToBlocks(GetActorLocation());
	if (UpdateGravity(Pos)) Pos = Depenetrate(Pos);

	// --- Haut VISUEL : direction centre -> joueur ---
	FVector RadialUp = Pos - ChunkWorld->GetPlanet().Center;
	if (!RadialUp.Normalize()) RadialUp = FVector::UpVector;

	const double Follow = 1.0 - FMath::Exp(-static_cast<double>(GravityTurnSpeed) * Dt);
	VisualUp += (RadialUp - VisualUp) * Follow;
	if (!VisualUp.Normalize()) VisualUp = RadialUp;

	Heading -= VisualUp * FVector::DotProduct(Heading, VisualUp);
	if (!Heading.Normalize())
	{
		const FVector Ref = FMath::Abs(VisualUp.Z) < 0.9 ? FVector::UpVector : FVector::XAxisVector;
		Heading = FVector::CrossProduct(VisualUp, Ref).GetSafeNormal();
	}
	Heading = FQuat(VisualUp, FMath::DegreesToRadians(MouseX * MouseSensitivity)).RotateVector(Heading);

	SetActorRotation(FRotationMatrix::MakeFromXZ(Heading, VisualUp).ToQuat());
	Camera->SetRelativeRotation(FRotator(Pitch, 0.f, 0.f));

	const FVector U(GravityUp.X, GravityUp.Y, GravityUp.Z);
	const int32 UpAxis = AxisIndex(GravityUp);

	const bool bGroundLoaded = ChunkWorld->IsBlockLoaded(
		FMath::FloorToInt(Pos.X), FMath::FloorToInt(Pos.Y), FMath::FloorToInt(Pos.Z));

	if (bGroundLoaded)
	{
		const double H = (PC->IsInputKeyDown(KeyRight) ? 1.0 : 0.0) - (PC->IsInputKeyDown(KeyLeft) ? 1.0 : 0.0);
		const double V = (PC->IsInputKeyDown(KeyForward) ? 1.0 : 0.0) - (PC->IsInputKeyDown(KeyBack) ? 1.0 : 0.0);

		const FVector Right = FVector::CrossProduct(VisualUp, Heading);
		FVector Wish = Heading * V + Right * H;
		const double WishLen = FMath::Min(1.0, Wish.Size());
		Wish -= U * FVector::DotProduct(Wish, U);
		Wish = Wish.GetSafeNormal() * WishLen;

		const double Speed = PC->IsInputKeyDown(KeySprint) ? SprintSpeed : WalkSpeed;
		const FVector Horizontal = Wish * (Speed * Dt);

		if (bGrounded && PC->WasInputKeyJustPressed(KeyJump))
		{
			VerticalSpeed = FMath::Sqrt(2.0 * Gravity * JumpHeight);
		}
		VerticalSpeed = FMath::Max(VerticalSpeed - Gravity * Dt, -MaxFallSpeed);

		for (int32 a = 0; a < 3; a++)
		{
			if (a != UpAxis) Pos = MoveAxis(Pos, a, Horizontal[a]);
		}
		bGrounded = false;
		Pos = MoveAxis(Pos, UpAxis, VerticalSpeed * Dt * GravityUp[UpAxis]);

		SetActorLocation(ChunkWorld->BlocksToWorld(Pos));
	}
	else
	{
		VerticalSpeed = 0.0;
	}

	if (!HasAuthority()) PumpSyncRequests();

	if (!bMenu) HandleBlockInteraction(PC);   // un clic dans le menu ne casse rien
	PublishState(Dt);
}

bool AVoxelPlayer::UpdateGravity(const FVector& FeetBlocks)
{
	const FVector Rel = FeetBlocks - ChunkWorld->GetPlanet().Center;

	int32 Best = 0;
	for (int32 a = 1; a < 3; a++)
	{
		if (FMath::Abs(Rel[a]) > FMath::Abs(Rel[Best])) Best = a;
	}

	const int32 Cur = AxisIndex(GravityUp);
	int32 Axis = Cur;
	if (bGravityFresh || (Best != Cur && FMath::Abs(Rel[Best]) > FMath::Abs(Rel[Cur]) * 1.1))
	{
		Axis = Best;
	}
	bGravityFresh = false;

	FIntVector NewUp(0, 0, 0);
	NewUp[Axis] = Rel[Axis] >= 0.0 ? 1 : -1;
	if (NewUp == GravityUp) return false;

	GravityUp = NewUp;
	VerticalSpeed = 0.0;
	return true;
}

FVector AVoxelPlayer::Depenetrate(FVector Pos) const
{
	const FVector U(GravityUp.X, GravityUp.Y, GravityUp.Z);
	for (int32 i = 0; i < 12 && Overlaps(Pos, GravityUp); i++)
	{
		Pos += U * 0.1;
	}
	return Pos;
}

void AVoxelPlayer::PublishState(double Dt)
{
	if (HasAuthority())
	{
		NetPos = GetActorLocation();
		NetRot = GetActorRotation();
		bHasPosition = true;
		return;
	}

	NetSendTimer += Dt;
	if (NetSendTimer >= NetSendInterval)
	{
		NetSendTimer = 0.0;
		ServerUpdateState(GetActorLocation(), GetActorRotation());
	}
}

void AVoxelPlayer::ServerUpdateState_Implementation(FVector Pos, FRotator Rot)
{
	if (Pos.ContainsNaN() || Rot.ContainsNaN()) return;
	SetActorLocation(Pos);
	SetActorRotation(Rot);
	NetPos = Pos;
	NetRot = Rot;
	bHasPosition = true;
}

void AVoxelPlayer::ServerRequestEdit_Implementation(AChunkManager* Planet, int32 X, int32 Y, int32 Z, FName BlockName)
{
	if (!Planet) return;

	const FVector Up = GetActorUpVector();
	const FVector Feet = Planet->WorldToBlocks(GetActorLocation());
	const FVector Eye = Feet + Up * EyeHeight;
	const FVector Center(X + 0.5, Y + 0.5, Z + 0.5);
	if (FVector::Dist(Eye, Center) > ReachBlocks + 2.0) return;

	if (!Planet->CanApplyEdit(X, Y, Z, BlockName)) return;

	const bool bPlacing = Planet->GetRegistry().FindId(BlockName) != BlockIds::Air;
	if (bPlacing && BoxOverlapsBlock(Feet, AxisFromVector(Up), FIntVector(X, Y, Z))) return;

	if (!Planet->bCreativeMode)
	{
		if (bPlacing)
		{
			if (!RemoveFromInventory(BlockName)) return;
			OnInventoryChanged.Broadcast();
		}
		else
		{
			AddToInventory(Planet->GetRegistry().Get(Planet->GetBlock(X, Y, Z)).Name);
			OnInventoryChanged.Broadcast();
		}
	}

	Planet->MulticastBlockEdit(X, Y, Z, BlockName);
}

FVector AVoxelPlayer::MoveAxis(FVector Pos, int32 Axis, double Delta)
{
	if (Delta == 0.0) return Pos;

	FVector MinOff, MaxOff;
	BoxOffsets(GravityUp, MinOff, MaxOff);

	Pos[Axis] += Delta;
	if (!Overlaps(Pos, GravityUp)) return Pos;

	if (Delta > 0.0)
	{
		Pos[Axis] = FMath::FloorToDouble(Pos[Axis] + MaxOff[Axis]) - MaxOff[Axis] - Skin;
	}
	else
	{
		Pos[Axis] = FMath::CeilToDouble(Pos[Axis] + MinOff[Axis]) - MinOff[Axis] + Skin;
	}

	if (GravityUp[Axis] != 0)
	{
		if (Delta * GravityUp[Axis] < 0.0) bGrounded = true;
		VerticalSpeed = 0.0;
	}
	return Pos;
}

bool AVoxelPlayer::Overlaps(const FVector& Feet, const FIntVector& Up) const
{
	FVector MinOff, MaxOff;
	BoxOffsets(Up, MinOff, MaxOff);

	const int32 X0 = FMath::FloorToInt(Feet.X + MinOff.X);
	const int32 X1 = FMath::FloorToInt(Feet.X + MaxOff.X - 0.0001);
	const int32 Y0 = FMath::FloorToInt(Feet.Y + MinOff.Y);
	const int32 Y1 = FMath::FloorToInt(Feet.Y + MaxOff.Y - 0.0001);
	const int32 Z0 = FMath::FloorToInt(Feet.Z + MinOff.Z);
	const int32 Z1 = FMath::FloorToInt(Feet.Z + MaxOff.Z - 0.0001);

	for (int32 Z = Z0; Z <= Z1; Z++)
		for (int32 Y = Y0; Y <= Y1; Y++)
			for (int32 X = X0; X <= X1; X++)
			{
				if (ChunkWorld->IsSolid(X, Y, Z)) return true;
			}
	return false;
}

bool AVoxelPlayer::BoxOverlapsBlock(const FVector& Feet, const FIntVector& Up, const FIntVector& Block) const
{
	FVector MinOff, MaxOff;
	BoxOffsets(Up, MinOff, MaxOff);

	return Feet.X + MinOff.X < Block.X + 1 && Feet.X + MaxOff.X > Block.X
		&& Feet.Y + MinOff.Y < Block.Y + 1 && Feet.Y + MaxOff.Y > Block.Y
		&& Feet.Z + MinOff.Z < Block.Z + 1 && Feet.Z + MaxOff.Z > Block.Z;
}

void AVoxelPlayer::HandleBlockInteraction(APlayerController* PC)
{
	const FBlockRegistry& Reg = ChunkWorld->GetRegistry();

	if (SelectedBlock == BlockIds::Air || SelectedBlock >= Reg.Num())
	{
		const uint16 Stone = Reg.FindId(FName(TEXT("base:stone")));
		SelectedBlock = (Stone != FBlockRegistry::InvalidId) ? Stone : 1;
	}

	int32 Delta = 0;
	if (PC->WasInputKeyJustPressed(KeyNextBlock) || PC->WasInputKeyJustPressed(EKeys::MouseScrollDown)) Delta = 1;
	if (PC->WasInputKeyJustPressed(EKeys::MouseScrollUp)) Delta = -1;

	if (Delta != 0 && Reg.Num() > 1)
	{
		const int32 Count = Reg.Num() - 1;
		const int32 Index = static_cast<int32>(SelectedBlock) - 1 + Delta;
		SelectedBlock = static_cast<uint16>(1 + ((Index % Count) + Count) % Count);
	}

	const bool bBreak = PC->WasInputKeyJustPressed(KeyBreak);
	const bool bPlace = PC->WasInputKeyJustPressed(KeyPlace);
	if (!bBreak && !bPlace) return;

	const FVector Origin = ChunkWorld->WorldToBlocks(Camera->GetComponentLocation());
	const FVector Dir = Camera->GetForwardVector();

	FIntVector Hit, Place;
	if (!ChunkWorld->RaycastBlock(Origin, Dir, ReachBlocks, Hit, Place)) return;

	if (bBreak)
	{
		ServerRequestEdit(ChunkWorld, Hit.X, Hit.Y, Hit.Z, Reg.Get(BlockIds::Air).Name);
	}
	else
	{
		const FVector Feet = ChunkWorld->WorldToBlocks(GetActorLocation());
		if (!BoxOverlapsBlock(Feet, GravityUp, Place)
			&& (ChunkWorld->bCreativeMode || CountOf(Reg.Get(SelectedBlock).Name) > 0))
		{
			ServerRequestEdit(ChunkWorld, Place.X, Place.Y, Place.Z, Reg.Get(SelectedBlock).Name);
		}
	}
}

void AVoxelPlayer::ServerRequestChunk_Implementation(AChunkManager* Planet, FIntVector Coord)
{
	if (!Planet || !Planet->IsValidSyncCoord(Coord)) return;
	if (ServerSyncQueue.Num() >= 1024) return;
	ServerSyncQueue.AddUnique({ Planet, Coord });
}

void AVoxelPlayer::ServeChunkRequests()
{
	constexpr int32 MaxChunksPerFrame = 2;
	constexpr int32 PartSize = 30000;

	for (int32 n = 0; n < MaxChunksPerFrame && ServerSyncQueue.Num() > 0; n++)
	{
		const FChunkRequest Request = ServerSyncQueue[0];
		ServerSyncQueue.RemoveAt(0);

		AChunkManager* Planet = Request.Planet.Get();
		TArray<uint8> Bytes;
		if (!Planet || !Planet->BuildChunkSyncPayload(Request.Coord, Bytes)) continue;

		for (int32 Offset = 0; Offset < Bytes.Num(); Offset += PartSize)
		{
			const int32 Len = FMath::Min(PartSize, Bytes.Num() - Offset);
			TArray<uint8> Part;
			Part.Append(Bytes.GetData() + Offset, Len);
			ClientReceiveChunkPart(Planet, Request.Coord, Offset + Len >= Bytes.Num(), Part);
		}
	}
}

void AVoxelPlayer::ClientReceiveChunkPart_Implementation(AChunkManager* Planet, FIntVector Coord, bool bLast, const TArray<uint8>& Data)
{
	TArray<uint8>& Buffer = IncomingChunks.FindOrAdd(Coord);
	Buffer.Append(Data);
	if (!bLast) return;

	if (Planet) Planet->ApplyChunkSync(Coord, Buffer);
	IncomingChunks.Remove(Coord);
}

void AVoxelPlayer::PumpSyncRequests()
{
	for (TActorIterator<AChunkManager> It(GetWorld()); It; ++It)
	{
		TArray<FIntVector> Requests;
		It->TakeSyncRequests(4, Requests);
		for (const FIntVector& Coord : Requests) ServerRequestChunk(*It, Coord);
	}
}

int32 AVoxelPlayer::CountOf(FName Block) const
{
	for (const FInventorySlot& Slot : Inventory)
	{
		if (Slot.Block == Block) return Slot.Count;
	}
	return 0;
}

void AVoxelPlayer::AddToInventory(FName Block)
{
	for (FInventorySlot& Slot : Inventory)
	{
		if (Slot.Block == Block) { Slot.Count++; return; }
	}
	FInventorySlot NewSlot;
	NewSlot.Block = Block;
	NewSlot.Count = 1;
	Inventory.Add(NewSlot);
}

bool AVoxelPlayer::RemoveFromInventory(FName Block)
{
	for (int32 i = 0; i < Inventory.Num(); i++)
	{
		if (Inventory[i].Block != Block) continue;
		if (--Inventory[i].Count <= 0) Inventory.RemoveAt(i);
		return true;
	}
	return false;
}

AChunkManager* AVoxelPlayer::FindNearestPlanet() const
{
	AChunkManager* Best = nullptr;
	double BestDist = TNumericLimits<double>::Max();
	for (TActorIterator<AChunkManager> It(GetWorld()); It; ++It)
	{
		if (!It->IsWorldReady()) continue;
		const double D = SurfaceDistance(*It, GetActorLocation());
		if (D < BestDist) { Best = *It; BestDist = D; }
	}
	return Best;
}

FString AVoxelPlayer::LocalPlayerId() const
{
	// Dans l'éditeur, les fenêtres partagent le même dossier : on les distingue par leur numéro.
	const int32 Window = GetWorld()->GetOutermost()->GetPIEInstanceID();
	if (Window != INDEX_NONE) return FString::Printf(TEXT("editor%d"), Window);

	const FString Path = FPaths::ProjectSavedDir() / TEXT("PlayerId.txt");
	FString Id;
	if (!FFileHelper::LoadFileToString(Id, *Path))
	{
		Id = FGuid::NewGuid().ToString();
		FFileHelper::SaveStringToFile(Id, *Path);
	}
	return Id.TrimStartAndEnd();
}

void AVoxelPlayer::ServerHello_Implementation(const FString& Id)
{
	// L'identifiant devient un nom de fichier : lettres et chiffres uniquement.
	bool bValid = SaveFile.IsEmpty() && Id.Len() > 0 && Id.Len() <= 40;
	for (const TCHAR Ch : Id) bValid = bValid && FChar::IsAlnum(Ch);

	AChunkManager* Home = FindPlanet(0);
	if (!bValid || !Home)
	{
		ClientRestore(false, 0, FVector::ZeroVector);
		return;
	}

	SaveFile = FPaths::ProjectSavedDir() / TEXT("Worlds") / FPaths::GetPath(Home->WorldName)
		/ TEXT("Players") / (Id + TEXT(".txt"));

	// Ligne 1 : planète X Y Z. Lignes suivantes : bloc quantité.
	TArray<FString> Lines, Parts;
	bool bFound = false;
	int32 Planet = 0;
	FVector Blocks = FVector::ZeroVector;

	if (FFileHelper::LoadFileToStringArray(Lines, *SaveFile) && Lines.Num() > 0)
	{
		Lines[0].ParseIntoArrayWS(Parts);
		if (Parts.Num() == 4)
		{
			bFound = true;
			Planet = FCString::Atoi(*Parts[0]);
			Blocks = FVector(FCString::Atod(*Parts[1]), FCString::Atod(*Parts[2]), FCString::Atod(*Parts[3]));
		}

		Inventory.Reset();
		for (int32 i = 1; i < Lines.Num(); i++)
		{
			Lines[i].ParseIntoArrayWS(Parts);
			if (Parts.Num() != 2) continue;
			FInventorySlot Slot;
			Slot.Block = FName(*Parts[0]);
			Slot.Count = FCString::Atoi(*Parts[1]);
			Inventory.Add(Slot);
		}
		OnInventoryChanged.Broadcast();
	}
	ClientRestore(bFound, Planet, Blocks);
}

void AVoxelPlayer::ClientRestore_Implementation(bool bFound, int32 Planet, FVector Blocks)
{
	bHasSavedPlace = bFound;
	SavedPlanet = Planet;
	SavedBlocks = Blocks;
	bRestoreReceived = true;
}

void AVoxelPlayer::SavePlayer() const
{
	if (!HasAuthority() || SaveFile.IsEmpty() || !bHasPosition) return;

	const AChunkManager* Planet = FindNearestPlanet();
	if (!Planet) return;
	const FVector B = Planet->WorldToBlocks(GetActorLocation());

	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("%d %f %f %f"), Planet->PlanetIndex, B.X, B.Y, B.Z));
	for (const FInventorySlot& Slot : Inventory)
	{
		Lines.Add(FString::Printf(TEXT("%s %d"), *Slot.Block.ToString(), Slot.Count));
	}
	FFileHelper::SaveStringArrayToFile(Lines, *SaveFile);
}

void AVoxelPlayer::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	SavePlayer();   // fin de partie ou départ d'un joueur
	Super::EndPlay(EndPlayReason);
}
