#include "VoxelPlayer.h"
#include "ChunkManager.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/Engine.h"

namespace
{
	// Boîte de collision, en blocs.
	constexpr double Radius = 0.3;      // demi-largeur (0,6 de large)
	constexpr double Height = 1.8;
	constexpr double EyeHeight = 1.6;
	constexpr double Skin = 0.001;      // marge pour éviter les erreurs d'arrondi
	constexpr double MaxFallSpeed = 15.0;
}

AVoxelPlayer::AVoxelPlayer()
{
	PrimaryActorTick.bCanEverTick = true;

	// Se fait posséder par le joueur 0 dès le lancement : pas besoin de GameMode.
	AutoPossessPlayer = EAutoReceiveInput::Player0;

	// IMPORTANT : par défaut, un Pawn recopie la rotation du contrôleur sur lui-même
	// et écraserait notre yaw à chaque frame. On désactive cette recopie.
	bUseControllerRotationYaw = false;
	bUseControllerRotationPitch = false;
	bUseControllerRotationRoll = false;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(Root);
	// À hauteur des yeux : blocs → centimètres.
	Camera->SetRelativeLocation(FVector(0.0, 0.0, EyeHeight * VoxelConstants::BlockSize));
}

void AVoxelPlayer::BeginPlay()
{
	Super::BeginPlay();

	SpawnPos = GetActorLocation() / VoxelConstants::BlockSize;
	Yaw = GetActorRotation().Yaw;

	// Cherche le ChunkManager du niveau si on ne l'a pas renseigné.
	if (!ChunkWorld)
	{
		ChunkWorld = Cast<AChunkManager>(
			UGameplayStatics::GetActorOfClass(this, AChunkManager::StaticClass()));
	}
	if (!ChunkWorld)
	{
		UE_LOG(LogTemp, Error, TEXT("VoxelPlayer : aucun ChunkManager trouvé dans le niveau."));
	}

	// Souris capturée, curseur caché.
	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		PC->SetInputMode(FInputModeGameOnly());
		PC->bShowMouseCursor = false;
	}
}

void AVoxelPlayer::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC || !ChunkWorld) return;

	// Plafonne dt : un lag ne doit pas nous faire traverser un bloc.
	const double Dt = FMath::Min(DeltaSeconds, 0.05f);

	// --- Regard ---
	// Delta souris déjà "par frame" : pas de multiplication par dt.
	// Y positif = souris vers le haut = on regarde vers le haut. Si c'est inversé chez toi,
	// mets une sensibilité négative ou change le signe ci-dessous.
	float MouseX = 0.f, MouseY = 0.f;
	PC->GetInputMouseDelta(MouseX, MouseY);
	Yaw += MouseX * MouseSensitivity;
	Pitch = FMath::Clamp(Pitch + MouseY * MouseSensitivity, -89.f, 89.f);

	SetActorRotation(FRotator(0.f, Yaw, 0.f));                    // le corps tourne (yaw)
	Camera->SetRelativeRotation(FRotator(Pitch, 0.f, 0.f));       // la caméra penche (pitch)

	// Si le chunk sous nos pieds n'est pas encore chargé, on attend : sinon on le traverserait.
	{
		const FVector F = GetActorLocation() / VoxelConstants::BlockSize;
		if (!ChunkWorld->IsBlockLoaded(FMath::FloorToInt(F.X), FMath::FloorToInt(F.Y), FMath::FloorToInt(F.Z)))
		{
			VerticalSpeed = 0.0;
			return;   // on a déjà tourné la vue, on saute juste le déplacement
		}
	}

	// --- Déplacement horizontal ---
	const double H = (PC->IsInputKeyDown(KeyRight) ? 1.0 : 0.0) - (PC->IsInputKeyDown(KeyLeft) ? 1.0 : 0.0);
	const double V = (PC->IsInputKeyDown(KeyForward) ? 1.0 : 0.0) - (PC->IsInputKeyDown(KeyBack) ? 1.0 : 0.0);

	// Avant = axe X du repère tourné de Yaw, droite = axe Y (Unreal : +Y est à droite).
	const FRotationMatrix YawMatrix(FRotator(0.f, Yaw, 0.f));
	FVector Wish = YawMatrix.GetUnitAxis(EAxis::X) * V + YawMatrix.GetUnitAxis(EAxis::Y) * H;
	if (Wish.SizeSquared() > 1.0) Wish.Normalize();   // pas plus vite en diagonale

	const double Speed = PC->IsInputKeyDown(KeySprint) ? SprintSpeed : WalkSpeed;
	const FVector Horizontal = Wish * (Speed * Dt);

	// --- Saut et gravité ---
	if (bGrounded && PC->WasInputKeyJustPressed(KeyJump))
	{
		VerticalSpeed = FMath::Sqrt(2.0 * Gravity * JumpHeight);   // vitesse pour atteindre JumpHeight
	}
	VerticalSpeed = FMath::Max(VerticalSpeed - Gravity * Dt, -MaxFallSpeed);

	// --- Application avec collisions, un axe à la fois ---
	FVector Pos = GetActorLocation() / VoxelConstants::BlockSize;   // cm → blocs
	Pos = MoveAxis(Pos, 0, Horizontal.X);
	Pos = MoveAxis(Pos, 1, Horizontal.Y);

	bGrounded = false;   // remis à vrai par MoveAxis si on touche le sol
	Pos = MoveAxis(Pos, 2, VerticalSpeed * Dt);

	// Tombé hors du monde : retour au point de départ.
	if (Pos.Z < -30.0)
	{
		Pos = SpawnPos;
		VerticalSpeed = 0.0;
	}

	SetActorLocation(Pos * VoxelConstants::BlockSize);   // blocs → cm
	HandleBlockInteraction(PC);
}

FVector AVoxelPlayer::MoveAxis(FVector Pos, int32 Axis, double Delta)
{
	if (Delta == 0.0) return Pos;

	Pos[Axis] += Delta;
	if (!Overlaps(Pos)) return Pos;   // aucune collision : mouvement accepté

	// Collision : on recale contre la face du bloc rencontré.
	switch (Axis)
	{
	case 0: // X
		Pos.X = Delta > 0.0
			? FMath::FloorToDouble(Pos.X + Radius) - Radius - Skin   // bord "avant" contre le bloc
			: FMath::CeilToDouble(Pos.X - Radius) + Radius + Skin;   // bord "arrière" contre le bloc
		break;

	case 1: // Y
		Pos.Y = Delta > 0.0
			? FMath::FloorToDouble(Pos.Y + Radius) - Radius - Skin
			: FMath::CeilToDouble(Pos.Y - Radius) + Radius + Skin;
		break;

	case 2: // Z (vertical)
		if (Delta > 0.0)
		{
			// On monte : tête contre le plafond.
			Pos.Z = FMath::FloorToDouble(Pos.Z + Height) - Height - Skin;
		}
		else
		{
			// On descend : pieds posés sur la face du dessus du bloc.
			Pos.Z = FMath::FloorToDouble(Pos.Z) + 1.0 + Skin;
			bGrounded = true;
		}
		VerticalSpeed = 0.0;   // on a touché quelque chose
		break;
	}
	return Pos;
}

bool AVoxelPlayer::Overlaps(const FVector& Feet) const
{
	// Bornes de la boîte, converties en indices de blocs.
	// Le -0.0001 évite de compter le bloc suivant quand un bord tombe pile sur un entier.
	const int32 X0 = FMath::FloorToInt(Feet.X - Radius);
	const int32 X1 = FMath::FloorToInt(Feet.X + Radius - 0.0001);
	const int32 Y0 = FMath::FloorToInt(Feet.Y - Radius);
	const int32 Y1 = FMath::FloorToInt(Feet.Y + Radius - 0.0001);
	const int32 Z0 = FMath::FloorToInt(Feet.Z);
	const int32 Z1 = FMath::FloorToInt(Feet.Z + Height - 0.0001);

	// Au plus 2 × 2 × 3 = 12 blocs à tester.
	for (int32 Z = Z0; Z <= Z1; Z++)
		for (int32 Y = Y0; Y <= Y1; Y++)
			for (int32 X = X0; X <= X1; X++)
			{
				if (ChunkWorld->IsSolid(X, Y, Z)) return true;
			}
	return false;
}

void AVoxelPlayer::HandleBlockInteraction(APlayerController* PC)
{
	const FBlockRegistry& Reg = ChunkWorld->GetRegistry();

	// Bloc par défaut : la pierre (résolu ici et non dans BeginPlay, car l'ordre des
	// BeginPlay entre acteurs n'est pas garanti : le registre n'est peut-être pas encore chargé).
	if (SelectedBlock == BlockIds::Air || SelectedBlock >= Reg.Num())
	{
		const uint16 Stone = Reg.FindId(FName(TEXT("base:stone")));
		SelectedBlock = (Stone != FBlockRegistry::InvalidId) ? Stone : 1;
	}

	// E : bloc suivant du registre (on saute l'air, numéro 0).
	if (PC->WasInputKeyJustPressed(KeyNextBlock) && Reg.Num() > 1)
	{
		SelectedBlock = (SelectedBlock + 1 >= Reg.Num()) ? 1 : SelectedBlock + 1;
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(1, 2.f, FColor::Yellow,
				FString::Printf(TEXT("Bloc : %s"), *Reg.Get(SelectedBlock).DisplayName));
		}
	}

	const bool bBreak = PC->WasInputKeyJustPressed(KeyBreak);
	const bool bPlace = PC->WasInputKeyJustPressed(KeyPlace);
	if (!bBreak && !bPlace) return;

	// Le rayon part de la caméra, dans la direction du regard. Centimètres → blocs.
	const FVector Origin = Camera->GetComponentLocation() / VoxelConstants::BlockSize;
	const FVector Dir = Camera->GetForwardVector();

	FIntVector Hit, Place;
	if (!ChunkWorld->RaycastBlock(Origin, Dir, ReachBlocks, Hit, Place)) return;

	if (bBreak)
	{
		ChunkWorld->SetBlock(Hit.X, Hit.Y, Hit.Z, BlockIds::Air);
	}
	else
	{
		// Interdit de poser un bloc là où se trouve le joueur : il se retrouverait coincé.
		const FVector Feet = GetActorLocation() / VoxelConstants::BlockSize;
		if (!BoxOverlapsBlock(Feet, Place))
		{
			ChunkWorld->SetBlock(Place.X, Place.Y, Place.Z, SelectedBlock);
		}
	}
}

bool AVoxelPlayer::BoxOverlapsBlock(const FVector& Feet, const FIntVector& Block) const
{
	// Deux boîtes se chevauchent si elles se chevauchent sur CHAQUE axe.
	// Joueur : [Feet - Radius, Feet + Radius] en X et Y, [Feet.Z, Feet.Z + Height] en Z.
	// Case de bloc : [Block, Block + 1].
	return Feet.X - Radius < Block.X + 1 && Feet.X + Radius > Block.X
		&& Feet.Y - Radius < Block.Y + 1 && Feet.Y + Radius > Block.Y
		&& Feet.Z < Block.Z + 1 && Feet.Z + Height > Block.Z;
}