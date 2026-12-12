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
#include "Materials/MaterialInterface.h"

namespace
{
	constexpr double Radius = 0.3;
	constexpr double Height = 1.8;
	constexpr double EyeHeight = 1.6;
	constexpr double Skin = 0.001;
	constexpr double MaxFallSpeed = 15.0;
	constexpr double NetSendInterval = 1.0 / 30.0;   // 30 envois par seconde

	// Décalages min et max de la boîte par rapport aux PIEDS, sur chaque axe monde.
	// Sur les deux axes perpendiculaires au haut : +-Radius. Sur l'axe du haut : la boîte
	// s'étend de 0 à Height dans le sens du haut (donc de -Height à 0 si le haut est négatif).
	void BoxOffsets(const FIntVector& Up, FVector& MinOff, FVector& MaxOff)
	{
		MinOff = FVector(-Radius, -Radius, -Radius);
		MaxOff = FVector(Radius, Radius, Radius);
		for (int32 a = 0; a < 3; a++)
		{
			if (Up[a] > 0)      { MinOff[a] = 0.0;     MaxOff[a] = Height; }
			else if (Up[a] < 0) { MinOff[a] = -Height; MaxOff[a] = 0.0; }
		}
	}

	// L'axe du monde (avec son signe) le plus proche d'un vecteur.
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

	// Indice (0=X, 1=Y, 2=Z) de l'axe non nul d'un haut.
	int32 AxisIndex(const FIntVector& Up)
	{
		return Up.X != 0 ? 0 : (Up.Y != 0 ? 1 : 2);
	}
}

AVoxelPlayer::AVoxelPlayer()
{
	PrimaryActorTick.bCanEverTick = true;

	// Le GameMode crée un pion par joueur : pas d'auto-possession.
	AutoPossessPlayer = EAutoReceiveInput::Disabled;

	bReplicates = true;
	// On réplique la position NOUS-MÊMES (NetPos), pour ne pas tirer en arrière le joueur qui contrôle ce pion.
	SetReplicateMovement(false);

	bUseControllerRotationYaw = false;
	bUseControllerRotationPitch = false;
	bUseControllerRotationRoll = false;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(Root);
	// À hauteur des yeux, dans le repère du joueur : suit donc le "haut" quand il change.
	Camera->SetRelativeLocation(FVector(0.0, 0.0, EyeHeight * VoxelConstants::BlockSize));

	// Silhouette : le cube de base d'Unreal (100 cm), étiré aux dimensions du joueur.
	Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(Root);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeMesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (CubeMesh.Succeeded()) Body->SetStaticMesh(CubeMesh.Object);
	Body->SetRelativeScale3D(FVector(Radius * 2.0, Radius * 2.0, Height));
	Body->SetRelativeLocation(FVector(0.0, 0.0, Height * 0.5 * VoxelConstants::BlockSize));
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Body->SetOwnerNoSee(true);

	// Dôme de ciel : sa rotation reste celle du MONDE (les étoiles ne bougent pas quand la gravité bascule).
	SkyDome = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SkyDome"));
	SkyDome->SetupAttachment(Root);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (SphereMesh.Succeeded()) SkyDome->SetStaticMesh(SphereMesh.Object);
	SkyDome->SetRelativeScale3D(FVector(5000.0));   // sphère de 100 cm de diamètre : rayon de 2,5 km
	SkyDome->SetUsingAbsoluteRotation(true);
	SkyDome->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SkyDome->SetCastShadow(false);
	SkyDome->bAffectDynamicIndirectLighting = false;   // ne doit pas éclairer le monde
	SkyDome->bAffectDistanceFieldLighting = false;
	SkyDome->SetOnlyOwnerSee(true);
	SkyDome->SetVisibility(false);   // affiché une fois le matériau appliqué (évite une sphère grise)
}

void AVoxelPlayer::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(AVoxelPlayer, NetPos, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(AVoxelPlayer, NetRot, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(AVoxelPlayer, Inventory, COND_OwnerOnly);
}

void AVoxelPlayer::PawnClientRestart()
{
	Super::PawnClientRestart();

	// Appelée chez le joueur qui contrôle ce pion : on prend la souris.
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
			const double Alpha = 1.0 - FMath::Exp(-15.0 * DeltaSeconds);
			SetActorLocation(FMath::VInterpTo(GetActorLocation(), NetPos, DeltaSeconds, 15.f));
			SetActorRotation(FQuat::Slerp(GetActorQuat(), NetRot.Quaternion(), Alpha));
		}
		return;
	}

	// --- NOTRE pion : entrées et simulation locale ---
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC) return;

	// Ciel étoilé : appliqué une seule fois, dès que le matériau est connu du monde.
	if (!bSkyReady && ChunkWorld->SkyMaterial)
	{
		SkyDome->SetMaterial(0, ChunkWorld->SkyMaterial);
		SkyDome->SetVisibility(true);
		bSkyReady = true;
	}

	// Première frame : on part de l'orientation donnée par le Player Start.
	if (!bInitialized)
	{
		SpawnPos = GetActorLocation() / VoxelConstants::BlockSize;
		VisualUp = SpawnPos - ChunkWorld->GetPlanet().Center;
		if (!VisualUp.Normalize()) VisualUp = FVector::UpVector;
		Heading = GetActorForwardVector();
		bInitialized = true;
	}

	const double Dt = FMath::Min(DeltaSeconds, 0.05f);

	// --- Regard : inclinaison verticale (pitch) ---
	float MouseX = 0.f, MouseY = 0.f;
	PC->GetInputMouseDelta(MouseX, MouseY);
	Pitch = FMath::Clamp(Pitch + MouseY * MouseSensitivity, -89.f, 89.f);

	// --- Gravité LOGIQUE : axe dominant (sert aux collisions et au saut) ---
	FVector Pos = GetActorLocation() / VoxelConstants::BlockSize;
	if (UpdateGravity(Pos))
	{
		Pos = Depenetrate(Pos);
	}

	// --- Haut VISUEL : direction centre -> joueur, continue sur toute la planète ---
	FVector RadialUp = Pos - ChunkWorld->GetPlanet().Center;
	if (!RadialUp.Normalize()) RadialUp = FVector::UpVector;

	// Lissage léger : absorbe les à-coups près du centre de la planète, imperceptible ailleurs.
	const double Follow = 1.0 - FMath::Exp(-static_cast<double>(GravityTurnSpeed) * Dt);
	VisualUp += (RadialUp - VisualUp) * Follow;
	if (!VisualUp.Normalize()) VisualUp = RadialUp;

	// Le cap reste tangent au sol : on le re-projette quand le haut bouge, puis la souris le tourne autour du haut.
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

	// Si le chunk sous nos pieds n'est pas chargé, on attend : sinon on le traverserait.
	const bool bGroundLoaded = ChunkWorld->IsBlockLoaded(
		FMath::FloorToInt(Pos.X), FMath::FloorToInt(Pos.Y), FMath::FloorToInt(Pos.Z));

	if (bGroundLoaded)
	{
		// --- Déplacement horizontal : dans le plan perpendiculaire au haut ---
		const double H = (PC->IsInputKeyDown(KeyRight) ? 1.0 : 0.0) - (PC->IsInputKeyDown(KeyLeft) ? 1.0 : 0.0);
		const double V = (PC->IsInputKeyDown(KeyForward) ? 1.0 : 0.0) - (PC->IsInputKeyDown(KeyBack) ? 1.0 : 0.0);

		// Avant = notre cap, droite = perpendiculaire, dans le plan du sol VISUEL.
		const FVector Right = FVector::CrossProduct(VisualUp, Heading);
		FVector Wish = Heading * V + Right * H;
		const double WishLen = FMath::Min(1.0, Wish.Size());   // intensité voulue (pas plus vite en diagonale)

		// On se déplace dans le plan du sol LOGIQUE (perpendiculaire à l'axe de gravité) :
		// on y projette, puis on rétablit l'intensité perdue par la projection.
		Wish -= U * FVector::DotProduct(Wish, U);
		Wish = Wish.GetSafeNormal() * WishLen;

		const double Speed = PC->IsInputKeyDown(KeySprint) ? SprintSpeed : WalkSpeed;
		const FVector Horizontal = Wish * (Speed * Dt);

		// --- Saut et gravité (le long du haut) ---
		if (bGrounded && PC->WasInputKeyJustPressed(KeyJump))
		{
			VerticalSpeed = FMath::Sqrt(2.0 * Gravity * JumpHeight);
		}
		VerticalSpeed = FMath::Max(VerticalSpeed - Gravity * Dt, -MaxFallSpeed);

		// --- Application avec collisions : d'abord les deux axes horizontaux, puis l'axe du haut ---
		for (int32 a = 0; a < 3; a++)
		{
			if (a != UpAxis) Pos = MoveAxis(Pos, a, Horizontal[a]);
		}

		bGrounded = false;   // remis à vrai par MoveAxis si on touche le sol
		Pos = MoveAxis(Pos, UpAxis, VerticalSpeed * Dt * GravityUp[UpAxis]);

		// Très loin de la planète : retour au point de départ.
		if (ChunkWorld->IsOutOfBounds(Pos))
		{
			Pos = SpawnPos;
			VerticalSpeed = 0.0;
			bGravityFresh = true;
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

bool AVoxelPlayer::UpdateGravity(const FVector& FeetBlocks)
{
	// Direction centre -> pieds.
	const FVector Rel = FeetBlocks - ChunkWorld->GetPlanet().Center;

	// Axe dominant : celui dont la composante est la plus grande.
	int32 Best = 0;
	for (int32 a = 1; a < 3; a++)
	{
		if (FMath::Abs(Rel[a]) > FMath::Abs(Rel[Best])) Best = a;
	}

	// On ne change d'axe que si le nouveau dépasse l'actuel de 10 % : sans cette marge,
	// la gravité clignoterait en permanence sur les frontières à 45 degrés.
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
	VerticalSpeed = 0.0;   // la vitesse était exprimée par rapport à l'ancien haut
	return true;
}

FVector AVoxelPlayer::Depenetrate(FVector Pos) const
{
	// La boîte change de forme au basculement : si elle est dans un bloc, on la pousse vers le haut
	// par petits pas (jusqu'à 1,2 bloc). La gravité la ramènera ensuite sur le sol.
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
		// Hôte ou jeu solo : on publie directement, la réplication fait le reste.
		NetPos = GetActorLocation();
		NetRot = GetActorRotation();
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
	// Exécutée sur le SERVEUR, pour le pion de ce client.
	if (Pos.ContainsNaN() || Rot.ContainsNaN()) return;   // paquet invalide : on l'ignore

	SetActorLocation(Pos);
	SetActorRotation(Rot);

	// Les autres clients reçoivent ces valeurs par la réplication.
	NetPos = Pos;
	NetRot = Rot;
}

void AVoxelPlayer::ServerRequestEdit_Implementation(int32 X, int32 Y, int32 Z, FName BlockName)
{
	// Exécutée sur le SERVEUR. Un client ne décide jamais : il demande, le serveur vérifie.
	if (!ChunkWorld) return;

	// 1. Portée : l'oeil du joueur est au-dessus de ses pieds, dans la direction de SON haut.
	const FVector Up = GetActorUpVector();
	const FVector Feet = GetActorLocation() / VoxelConstants::BlockSize;
	const FVector Eye = Feet + Up * EyeHeight;
	const FVector Center(X + 0.5, Y + 0.5, Z + 0.5);
	if (FVector::Dist(Eye, Center) > ReachBlocks + 2.0) return;   // petite marge pour la latence

	// 2. Cohérence avec le monde du serveur (bloc connu, cible valide).
	if (!ChunkWorld->CanApplyEdit(X, Y, Z, BlockName)) return;

	// 3. On n'enferme pas un joueur dans un bloc qu'il pose lui-même.
	const bool bPlacing = ChunkWorld->GetRegistry().FindId(BlockName) != BlockIds::Air;
	if (bPlacing && BoxOverlapsBlock(Feet, AxisFromVector(Up), FIntVector(X, Y, Z))) return;

	// 4. Inventaire (hors mode créatif) : poser consomme un bloc, casser en ajoute un.
	if (!ChunkWorld->bCreativeMode)
	{
		if (bPlacing)
		{
			if (!RemoveFromInventory(BlockName)) return;   // aucun bloc de ce type : refusé
		}
		else
		{
			AddToInventory(ChunkWorld->GetRegistry().Get(ChunkWorld->GetBlock(X, Y, Z)).Name);
		}
	}

	// 5. Accepté : exécuté chez le serveur ET chez tous les clients.
	ChunkWorld->MulticastBlockEdit(X, Y, Z, BlockName);
}

FVector AVoxelPlayer::MoveAxis(FVector Pos, int32 Axis, double Delta)
{
	if (Delta == 0.0) return Pos;

	FVector MinOff, MaxOff;
	BoxOffsets(GravityUp, MinOff, MaxOff);

	Pos[Axis] += Delta;
	if (!Overlaps(Pos, GravityUp)) return Pos;   // aucune collision : mouvement accepté

	// Collision : on recale le bord de la boîte contre la face du bloc rencontré.
	// Vers le + : le bord max se colle contre la face basse du bloc. Vers le - : le bord min contre la face haute.
	if (Delta > 0.0)
	{
		Pos[Axis] = FMath::FloorToDouble(Pos[Axis] + MaxOff[Axis]) - MaxOff[Axis] - Skin;
	}
	else
	{
		Pos[Axis] = FMath::CeilToDouble(Pos[Axis] + MinOff[Axis]) - MinOff[Axis] + Skin;
	}

	// Sur l'axe du haut : descendre = aller dans le sens opposé au haut. On touche alors le sol.
	if (GravityUp[Axis] != 0)
	{
		if (Delta * GravityUp[Axis] < 0.0) bGrounded = true;
		VerticalSpeed = 0.0;   // on a touché quelque chose (sol ou plafond)
	}
	return Pos;
}

bool AVoxelPlayer::Overlaps(const FVector& Feet, const FIntVector& Up) const
{
	FVector MinOff, MaxOff;
	BoxOffsets(Up, MinOff, MaxOff);

	// Bornes de la boîte converties en indices de blocs. Le -0.0001 évite de compter
	// le bloc suivant quand un bord tombe pile sur un entier.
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

	// Deux boîtes se chevauchent si elles se chevauchent sur CHAQUE axe.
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

	// E ou molette vers le bas : bloc suivant. Molette vers le haut : bloc précédent.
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

	const FVector Origin = Camera->GetComponentLocation() / VoxelConstants::BlockSize;
	const FVector Dir = Camera->GetForwardVector();

	FIntVector Hit, Place;
	if (!ChunkWorld->RaycastBlock(Origin, Dir, ReachBlocks, Hit, Place)) return;

	// On DEMANDE au serveur, qui décide puis diffuse à tout le monde.
	if (bBreak)
	{
		ServerRequestEdit(Hit.X, Hit.Y, Hit.Z, Reg.Get(BlockIds::Air).Name);
	}
	else
	{
		const FVector Feet = GetActorLocation() / VoxelConstants::BlockSize;
		if (!BoxOverlapsBlock(Feet, GravityUp, Place)
			&& (ChunkWorld->bCreativeMode || CountOf(Reg.Get(SelectedBlock).Name) > 0))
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

void AVoxelPlayer::Climat(float Temperature, float Humidite)
{
	if (!HasAuthority() || !ChunkWorld)
	{
		if (GEngine) GEngine->AddOnScreenDebugMessage(-1, 3.f, FColor::Red, TEXT("Seul l'hôte peut changer le climat."));
		return;
	}
	ChunkWorld->SetClimateTarget(Temperature, Humidite);
}