#include "StarSystemManager.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Net/UnrealNetwork.h"
#include "DrawDebugHelpers.h"
#include "ChunkManager.h"
#include "VoxelConstants.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameStateBase.h"
#include "Engine/DirectionalLight.h"
#include "Kismet/GameplayStatics.h"

namespace
{
	struct FPlanetType
	{
		FName Id;
		FString DisplayName;
		EBodyKind Kind = EBodyKind::Rocky;
		FVector2D Radius = FVector2D(128, 128);      // X = min, Y = max
		FVector2D Amplitude = FVector2D(10, 10);
		FVector2D Temperature = FVector2D(0.8, 0.8);
		FVector2D Humidity = FVector2D(0.5, 0.5);
		FVector2D Distance = FVector2D(1500, 4000);  // lunes : écart à la planète, en blocs
		double NoiseScale = 0.02;
		int32 Octaves = 1;
		double ClimateScale = 0.015;
		int32 Bands = 8;
		FLinearColor Color = FLinearColor::Green;
		FLinearColor Color2 = FLinearColor::White;
	};

	// Un tirage dans une plage [X, Y].
	double PickRange(FRandomStream& Random, const FVector2D& R)
	{
		return Random.FRandRange(static_cast<float>(R.X), static_cast<float>(R.Y));
	}

	// Ordre alphabétique des fichiers : même liste sur toutes les machines.
	TArray<FPlanetType> LoadTypes()
	{
		TArray<FPlanetType> Types;
		const FString Dir = FPaths::ProjectContentDir() / TEXT("Data/PlanetTypes");

		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *(Dir / TEXT("*.json")), true, false);
		Files.Sort();

		for (const FString& File : Files)
		{
			FString Text;
			TSharedPtr<FJsonObject> Root;
			const TArray<TSharedPtr<FJsonValue>>* List = nullptr;

			if (!FFileHelper::LoadFileToString(Text, *(Dir / File))
				|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root)
				|| !Root.IsValid() || !Root->TryGetArrayField(TEXT("types"), List))
			{
				UE_LOG(LogTemp, Warning, TEXT("Types de planètes illisibles : %s"), *File);
				continue;
			}

			for (const TSharedPtr<FJsonValue>& Value : *List)
			{
				const TSharedPtr<FJsonObject> Obj = Value->AsObject();
				FString Id;
				if (!Obj.IsValid() || !Obj->TryGetStringField(TEXT("id"), Id)) continue;

				FPlanetType T;
				T.Id = FName(*Id);
				T.DisplayName = Id;
				Obj->TryGetStringField(TEXT("name"), T.DisplayName);

				// Genre du corps. Absent ou inconnu : rocheuse (comme avant).
				FString KindName;
				if (Obj->TryGetStringField(TEXT("kind"), KindName))
				{
					if (KindName == TEXT("moon")) T.Kind = EBodyKind::Moon;
					else if (KindName == TEXT("gas_giant")) T.Kind = EBodyKind::GasGiant;
					else if (KindName == TEXT("asteroid")) T.Kind = EBodyKind::Asteroid;
					else if (KindName != TEXT("rocky"))
					{
						UE_LOG(LogTemp, Warning, TEXT("Genre '%s' inconnu pour %s : rocheuse utilisée."), *KindName, *Id);
					}
				}

				auto Range = [&Obj](const TCHAR* Field, FVector2D& Out)
					{
						const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
						if (Obj->TryGetArrayField(Field, A) && A->Num() >= 2)
						{
							Out = FVector2D((*A)[0]->AsNumber(), (*A)[1]->AsNumber());
						}
					};
				Range(TEXT("radius"), T.Radius);
				Range(TEXT("amplitude"), T.Amplitude);
				Range(TEXT("temperature"), T.Temperature);
				Range(TEXT("humidity"), T.Humidity);
				Range(TEXT("distance"), T.Distance);

				double Number = 0.0;
				if (Obj->TryGetNumberField(TEXT("noise_scale"), Number)) T.NoiseScale = Number;
				if (Obj->TryGetNumberField(TEXT("octaves"), Number)) T.Octaves = FMath::Clamp(static_cast<int32>(Number), 1, 8);
				if (Obj->TryGetNumberField(TEXT("climate_scale"), Number)) T.ClimateScale = Number;
				if (Obj->TryGetNumberField(TEXT("bands"), Number)) T.Bands = FMath::Clamp(static_cast<int32>(Number), 1, 64);

				auto ReadColor = [&Obj](const TCHAR* Field, FLinearColor& Out)
					{
						const TArray<TSharedPtr<FJsonValue>>* Col = nullptr;
						if (Obj->TryGetArrayField(Field, Col) && Col->Num() >= 3)
						{
							Out = FLinearColor(FColor(
								static_cast<uint8>((*Col)[0]->AsNumber()),
								static_cast<uint8>((*Col)[1]->AsNumber()),
								static_cast<uint8>((*Col)[2]->AsNumber())));
						}
					};
				ReadColor(TEXT("color"), T.Color);
				ReadColor(TEXT("color2"), T.Color2);

				Types.Add(T);
			}
		}

		// Il faut au moins un type rocheux : la planète n°1 en est toujours une.
		const bool bHasRocky = Types.ContainsByPredicate(
			[](const FPlanetType& T) { return T.Kind == EBodyKind::Rocky; });
		if (!bHasRocky)
		{
			UE_LOG(LogTemp, Warning, TEXT("Aucun type de planète rocheuse : type par défaut ajouté."));
			FPlanetType T;
			T.Id = TEXT("base:temperate");
			T.DisplayName = TEXT("Tempérée");
			Types.Add(T);
		}
		return Types;
	}
}

AStarSystemManager::AStarSystemManager()
{
	bReplicates = true;
	bAlwaysRelevant = true;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
	PrimaryActorTick.bCanEverTick = true;
	PlanetClass = AChunkManager::StaticClass();

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Basic(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	SphereMesh = Sphere.Object;
	FarMaterial = Basic.Object;
}

void AStarSystemManager::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AStarSystemManager, ActiveSeed);
}

void AStarSystemManager::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority())
	{
		ActiveSeed = SystemSeed;
		Generate();
		SpawnPlanets();
	}
}

void AStarSystemManager::OnRep_ActiveSeed()
{
	Generate();
}

void AStarSystemManager::Generate()
{
	const TArray<FPlanetType> Types = LoadTypes();

	// Une liste de types par usage. Les pointeurs restent valides : Types vit jusqu'à la fin de la fonction.
	TArray<const FPlanetType*> Rocky;      // choix de la planète n°1
	TArray<const FPlanetType*> Primary;    // choix des autres planètes : rocheuses ET géantes
	TArray<const FPlanetType*> MoonTypes;
	TArray<const FPlanetType*> AsteroidTypes;
	for (const FPlanetType& T : Types)
	{
		switch (T.Kind)
		{
		case EBodyKind::Rocky:    Rocky.Add(&T); Primary.Add(&T); break;
		case EBodyKind::GasGiant: Primary.Add(&T); break;
		case EBodyKind::Moon:     MoonTypes.Add(&T); break;
		case EBodyKind::Asteroid: AsteroidTypes.Add(&T); break;
		}
	}

	// On repart de zéro (Generate peut être rappelée si la seed change).
	for (TObjectPtr<UStaticMeshComponent>& S : FarSpheres)
	{
		if (S) S->DestroyComponent();
	}
	FarSpheres.Reset();
	Planets.Reset();

	// Remplit un corps à partir de son type. L'ORDRE des tirages est fixe (un par ligne) : déterminisme.
	auto MakeDesc = [](FRandomStream& Random, const FPlanetType& T) -> FPlanetDesc
		{
			FPlanetDesc P;
			P.Name = T.DisplayName;
			P.Type = T.Id;
			P.Kind = T.Kind;
			P.Seed = Random.RandRange(1, 1000000);
			P.Radius = FMath::RoundToInt(PickRange(Random, T.Radius));
			P.Amplitude = FMath::RoundToInt(PickRange(Random, T.Amplitude));
			P.Temperature = PickRange(Random, T.Temperature);
			P.Humidity = PickRange(Random, T.Humidity);
			P.NoiseScale = T.NoiseScale;
			P.Octaves = T.Octaves;
			P.ClimateScale = T.ClimateScale;
			P.Color = T.Color;
			P.Color2 = T.Color2;
			P.Bands = T.Bands;
			return P;
		};

	// Ajoute un corps au système : sphère lointaine, journal, repère de debug.
	auto AddBody = [this](const FPlanetDesc& P)
		{
			Planets.Add(P);
			CreateFarSphere(P);

			UE_LOG(LogTemp, Warning,
				TEXT("SYSTEME %d : n°%d %s (genre %d : 0 rocheuse, 1 lune, 2 géante, 3 astéroïde), rayon %d, temp %.2f, hum %.2f, a %.1f km de l'étoile"),
				ActiveSeed, Planets.Num(), *P.Name, static_cast<int32>(P.Kind), P.Radius, P.Temperature, P.Humidity,
				FVector::Dist(P.Location, GetActorLocation()) / 100000.0);

			if (bDrawDebug)
			{
				DrawDebugSphere(GetWorld(), P.Location, P.Radius * 100.f, 24, FColor::Cyan,
					true, -1.f, 1 /* par-dessus le ciel */, 200.f);
			}
		};

	// --- 1. Planètes principales ---
	FRandomStream Random(ActiveSeed);   // même seed = même suite de tirages
	const int32 Count = Random.RandRange(MinPlanets, FMath::Max(MinPlanets, MaxPlanets));

	for (int32 i = 0; i < Count; i++)
	{
		// La planète n°1 est toujours rocheuse : c'est la "maison" des joueurs.
		const TArray<const FPlanetType*>& From = (i == 0) ? Rocky : Primary;
		const FPlanetType& T = *From[Random.RandRange(0, From.Num() - 1)];
		const double Angle = Random.FRandRange(0.0f, 2.0f * PI);
		const double Height = Random.FRandRange(-20000.0f, 20000.0f);
		const double Orbit = FirstOrbit + i * OrbitSpacing;

		FPlanetDesc P = MakeDesc(Random, T);
		P.Name = FString::Printf(TEXT("%s %d"), *T.DisplayName, i + 1);
		P.Location = GetActorLocation()
			+ FVector(FMath::Cos(Angle) * Orbit, FMath::Sin(Angle) * Orbit, Height);
		AddBody(P);
	}

	// --- 2. Lunes : générateur à part, les planètes ci-dessus n'en sont pas affectées ---
	if (MoonTypes.Num() > 0)
	{
		FRandomStream MoonRandom(ActiveSeed + 101);
		for (int32 i = 0; i < Count; i++)
		{
			const FPlanetDesc Parent = Planets[i];   // COPIE : Planets grandit dans la boucle
			const int32 MoonCount = MoonRandom.RandRange(0, FMath::Max(0, MaxMoonsPerPlanet));

			for (int32 j = 0; j < MoonCount; j++)
			{
				const FPlanetType& T = *MoonTypes[MoonRandom.RandRange(0, MoonTypes.Num() - 1)];
				const FVector Dir = MoonRandom.VRand();
				const double Gap = PickRange(MoonRandom, T.Distance);

				FPlanetDesc M = MakeDesc(MoonRandom, T);
				M.Name = FString::Printf(TEXT("%s - %s %d"), *Parent.Name, *T.DisplayName, j + 1);
				M.Parent = i;

				// Distance centre à centre, en blocs : surface de la planète + surface de la lune + écart.
				const double Dist = Parent.Radius + Parent.Amplitude + M.Radius + M.Amplitude
					+ Gap + j * MoonSpacing;
				M.Location = Parent.Location + Dir * (Dist * VoxelConstants::BlockSize);
				AddBody(M);
			}
		}
	}

	// --- 3. Astéroïdes isolés : entre deux orbites, loin des planètes. Les ceintures viendront à l'étape 4. ---
	if (AsteroidTypes.Num() > 0)
	{
		FRandomStream AsteroidRandom(ActiveSeed + 202);
		const int32 AsteroidCount = AsteroidRandom.RandRange(0, FMath::Max(0, MaxAsteroids));

		for (int32 k = 0; k < AsteroidCount; k++)
		{
			const FPlanetType& T = *AsteroidTypes[AsteroidRandom.RandRange(0, AsteroidTypes.Num() - 1)];
			const int32 Ring = AsteroidRandom.RandRange(0, FMath::Max(0, Count - 1));
			const double Angle = AsteroidRandom.FRandRange(0.0f, 2.0f * PI);
			const double Height = AsteroidRandom.FRandRange(-20000.0f, 20000.0f);
			const double Orbit = FirstOrbit + (Ring + 0.5) * OrbitSpacing;   // à mi-chemin entre deux orbites

			FPlanetDesc A = MakeDesc(AsteroidRandom, T);
			A.Name = FString::Printf(TEXT("%s %d"), *T.DisplayName, k + 1);
			A.Location = GetActorLocation()
				+ FVector(FMath::Cos(Angle) * Orbit, FMath::Sin(Angle) * Orbit, Height);
			AddBody(A);
		}
	}
}

void AStarSystemManager::CreateFarSphere(const FPlanetDesc& Planet)
{
	const bool bGas = Planet.Kind == EBodyKind::GasGiant;

	UStaticMeshComponent* Sphere = NewObject<UStaticMeshComponent>(this);
	Sphere->SetStaticMesh(SphereMesh);
	Sphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Sphere->SetCastShadow(false);
	Sphere->SetupAttachment(GetRootComponent());
	Sphere->RegisterComponent();
	Sphere->SetWorldLocation(Planet.Location);

	// Rocheuse : juste sous le relief le plus bas (la sphère du moteur mesure 100 cm de diamètre).
	// Géante : le vrai rayon, puisqu'elle n'a pas de blocs.
	const double SphereRadius = bGas ? Planet.Radius : Planet.Radius - Planet.Amplitude - 1;
	Sphere->SetWorldScale3D(FVector(FMath::Max(2.0 * SphereRadius, 1.0)));

	UMaterialInterface* Base = (bGas && GasGiantMaterial) ? GasGiantMaterial.Get() : FarMaterial.Get();
	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Base, this);
	Material->SetVectorParameterValue(TEXT("Color"), Planet.Color);
	if (bGas)
	{
		Material->SetVectorParameterValue(TEXT("ColorA"), Planet.Color);
		Material->SetVectorParameterValue(TEXT("ColorB"), Planet.Color2);
		Material->SetScalarParameterValue(TEXT("Bands"), Planet.Bands);
	}
	Sphere->SetMaterial(0, Material);
	FarSpheres.Add(Sphere);
}

void AStarSystemManager::SpawnPlanets()
{
	for (int32 i = 0; i < Planets.Num(); i++)
	{
		// Une géante gazeuse n'a pas de blocs : pas de AChunkManager, seulement sa sphère.
		if (Planets[i].Kind == EBodyKind::GasGiant) continue;

		const FTransform Transform(Planets[i].Location);
		AChunkManager* Planet = GetWorld()->SpawnActorDeferred<AChunkManager>(PlanetClass, Transform);
		if (!Planet) continue;
		Planet->Desc = Planets[i];
		Planet->PlanetIndex = i;
		Planet->WorldName = FString::Printf(TEXT("System%d/Planet%d"), ActiveSeed, i);
		Planet->FinishSpawning(Transform);
	}
}

void AStarSystemManager::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	// De près, les vrais blocs remplacent la sphère (sinon on la verrait en creusant).
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC || !PC->IsLocalController()) return;

	FVector View;
	FRotator Unused;
	PC->GetPlayerViewPoint(View, Unused);
	UpdateSun(View);

	for (int32 i = 0; i < FarSpheres.Num() && i < Planets.Num(); i++)
	{
		// Pas de blocs pour une géante : sa sphère reste toujours visible.
		if (Planets[i].Kind == EBodyKind::GasGiant) continue;

		const double Near = (Planets[i].Radius + Planets[i].Amplitude + 64) * 100.0;
		FarSpheres[i]->SetVisibility(FVector::Dist(View, Planets[i].Location) > Near);
	}
}

void AStarSystemManager::UpdateSun(const FVector& View)
{
	if (Planets.Num() == 0) return;

	// Le corps le plus proche de la caméra.
	int32 Near = 0;
	for (int32 i = 1; i < Planets.Num(); i++)
	{
		if (FVector::DistSquared(View, Planets[i].Location) < FVector::DistSquared(View, Planets[Near].Location)) Near = i;
	}

	// La lumière va de l'étoile vers le corps, puis tourne pour imiter la rotation de celui-ci.
	FVector LightDir = (Planets[Near].Location - GetActorLocation()).GetSafeNormal2D();
	const AGameStateBase* State = GetWorld()->GetGameState();
	if (DayLengthSeconds > 0.f && State)
	{
		const double Day = FMath::Fmod(State->GetServerWorldTimeSeconds() / DayLengthSeconds, 1.0);
		LightDir = LightDir.RotateAngleAxis(Day * 360.0, FVector::UpVector);
	}

	if (!Sun) Sun = UGameplayStatics::GetActorOfClass(this, ADirectionalLight::StaticClass());
	if (Sun) Sun->SetActorRotation(LightDir.Rotation());

	if (!StarMaterial) return;
	if (!StarSphere)
	{
		StarSphere = NewObject<UStaticMeshComponent>(this);
		StarSphere->SetStaticMesh(SphereMesh);
		StarSphere->SetMaterial(0, StarMaterial);
		StarSphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		StarSphere->SetCastShadow(false);
		StarSphere->SetupAttachment(GetRootComponent());
		StarSphere->RegisterComponent();
		StarSphere->SetWorldScale3D(FVector(1200.0));   // 1,2 km de diamètre
	}
	// Toujours à 20 km de la caméra (devant le dôme étoilé), du côté d'où vient la lumière.
	StarSphere->SetWorldLocation(View - LightDir * 2000000.0);
}