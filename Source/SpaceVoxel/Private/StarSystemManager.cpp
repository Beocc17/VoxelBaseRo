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
		FVector2D Radius = FVector2D(128, 128);      // X = min, Y = max
		FVector2D Amplitude = FVector2D(10, 10);
		FVector2D Temperature = FVector2D(0.8, 0.8);
		FVector2D Humidity = FVector2D(0.5, 0.5);
		double NoiseScale = 0.02;
		int32 Octaves = 1;
		double ClimateScale = 0.015;
		FLinearColor Color = FLinearColor::Green;
	};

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
				double Number = 0.0;
				if (Obj->TryGetNumberField(TEXT("noise_scale"), Number)) T.NoiseScale = Number;
				if (Obj->TryGetNumberField(TEXT("octaves"), Number)) T.Octaves = FMath::Clamp(static_cast<int32>(Number), 1, 8);
				if (Obj->TryGetNumberField(TEXT("climate_scale"), Number)) T.ClimateScale = Number;

				const TArray<TSharedPtr<FJsonValue>>* Col = nullptr;
				if (Obj->TryGetArrayField(TEXT("color"), Col) && Col->Num() >= 3)
				{
					T.Color = FLinearColor(FColor(
						static_cast<uint8>((*Col)[0]->AsNumber()),
						static_cast<uint8>((*Col)[1]->AsNumber()),
						static_cast<uint8>((*Col)[2]->AsNumber())));
				}
				Types.Add(T);
			}
		}

		if (Types.Num() == 0)
		{
			UE_LOG(LogTemp, Warning, TEXT("Aucun type de planète : type par défaut utilisé."));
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
	FRandomStream Random(ActiveSeed);   // même seed = même suite de tirages

	Planets.Reset();
	const int32 Count = Random.RandRange(MinPlanets, FMath::Max(MinPlanets, MaxPlanets));

	// Un tirage par ligne : l'ordre des tirages reste le même sur tous les compilateurs.
	auto Pick = [&Random](const FVector2D& R) { return Random.FRandRange(R.X, R.Y); };

	for (int32 i = 0; i < Count; i++)
	{
		const FPlanetType& T = Types[Random.RandRange(0, Types.Num() - 1)];
		const double Angle = Random.FRandRange(0.0f, 2.0f * PI);
		const double Height = Random.FRandRange(-20000.0f, 20000.0f);
		const double Orbit = FirstOrbit + i * OrbitSpacing;

		FPlanetDesc P;
		P.Name = FString::Printf(TEXT("%s %d"), *T.DisplayName, i + 1);
		P.Type = T.Id;
		P.Location = GetActorLocation()
			+ FVector(FMath::Cos(Angle) * Orbit, FMath::Sin(Angle) * Orbit, Height);
		P.Seed = Random.RandRange(1, 1000000);
		P.Radius = FMath::RoundToInt(Pick(T.Radius));
		P.Amplitude = FMath::RoundToInt(Pick(T.Amplitude));
		P.Temperature = Pick(T.Temperature);
		P.Humidity = Pick(T.Humidity);
		P.NoiseScale = T.NoiseScale;
		P.Octaves = T.Octaves;
		P.ClimateScale = T.ClimateScale;
		P.Color = T.Color;
		Planets.Add(P);
		CreateFarSphere(P);

		UE_LOG(LogTemp, Warning, TEXT("SYSTEME %d : %s, rayon %d, temp %.2f, hum %.2f, a %.1f km"),
			ActiveSeed, *P.Name, P.Radius, P.Temperature, P.Humidity, Orbit / 100000.0);

		if (bDrawDebug)
		{
			DrawDebugSphere(GetWorld(), P.Location, P.Radius * 100.f, 24, FColor::Cyan,
				true, -1.f, 1 /* par-dessus le ciel */, 200.f);
		}
	}
}

void AStarSystemManager::CreateFarSphere(const FPlanetDesc& Planet)
{
	UStaticMeshComponent* Sphere = NewObject<UStaticMeshComponent>(this);
	Sphere->SetStaticMesh(SphereMesh);
	Sphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Sphere->SetCastShadow(false);
	Sphere->SetupAttachment(GetRootComponent());
	Sphere->RegisterComponent();
	Sphere->SetWorldLocation(Planet.Location);
	// Juste sous le relief le plus bas. La sphère du moteur mesure 100 cm de diamètre.
	Sphere->SetWorldScale3D(FVector(2.0 * (Planet.Radius - Planet.Amplitude - 1)));

	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(FarMaterial, this);
	Material->SetVectorParameterValue(TEXT("Color"), Planet.Color);
	Sphere->SetMaterial(0, Material);
	FarSpheres.Add(Sphere);
}

void AStarSystemManager::SpawnPlanets()
{
	for (int32 i = 0; i < Planets.Num(); i++)
	{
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

	for (int32 i = 0; i < FarSpheres.Num(); i++)
	{
		const double Near = (Planets[i].Radius + Planets[i].Amplitude + 64) * 100.0;
		FarSpheres[i]->SetVisibility(FVector::Dist(View, Planets[i].Location) > Near);
	}
}

void AStarSystemManager::UpdateSun(const FVector& View)
{
	if (Planets.Num() == 0) return;

	// La planète la plus proche de la caméra.
	int32 Near = 0;
	for (int32 i = 1; i < Planets.Num(); i++)
	{
		if (FVector::DistSquared(View, Planets[i].Location) < FVector::DistSquared(View, Planets[Near].Location)) Near = i;
	}

	// La lumière va de l'étoile vers la planète, puis tourne pour imiter la rotation de celle-ci.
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
