#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "StarSystemManager.generated.h"

class AChunkManager;
class UStaticMesh;
class UStaticMeshComponent;
class UMaterialInterface;

// Description d'une planète : des données seulement, rien n'est encore construit.
USTRUCT(BlueprintType)
struct FPlanetDesc
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "System") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "System") FName Type;
	UPROPERTY(BlueprintReadOnly, Category = "System") FVector Location = FVector::ZeroVector;   // monde, en cm
	UPROPERTY(BlueprintReadOnly, Category = "System") int32 Seed = 0;
	UPROPERTY(BlueprintReadOnly, Category = "System") int32 Radius = 128;      // en blocs
	UPROPERTY(BlueprintReadOnly, Category = "System") int32 Amplitude = 10;    // en blocs
	UPROPERTY(BlueprintReadOnly, Category = "System") float Temperature = 0.8f;
	UPROPERTY(BlueprintReadOnly, Category = "System") float Humidity = 0.5f;
	UPROPERTY(BlueprintReadOnly, Category = "System") float NoiseScale = 0.02f;
	UPROPERTY(BlueprintReadOnly, Category = "System") int32 Octaves = 1;
	UPROPERTY(BlueprintReadOnly, Category = "System") float ClimateScale = 0.015f;
	UPROPERTY(BlueprintReadOnly, Category = "System") FLinearColor Color = FLinearColor::Green;   // vue de loin
};

// Génère le système à partir d'une seed. L'acteur est placé là où se trouve l'étoile.
UCLASS()
class SPACEVOXEL_API AStarSystemManager : public AActor
{
	GENERATED_BODY()

public:
	AStarSystemManager();
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	// Seule celle de l'hôte compte.
	UPROPERTY(EditAnywhere, Category = "System") int32 SystemSeed = 777;

	UPROPERTY(EditAnywhere, Category = "System") int32 MinPlanets = 3;
	UPROPERTY(EditAnywhere, Category = "System") int32 MaxPlanets = 5;

	// Distances à l'étoile, en cm (300000 = 3 km).
	UPROPERTY(EditAnywhere, Category = "System") double FirstOrbit = 300000.0;
	UPROPERTY(EditAnywhere, Category = "System") double OrbitSpacing = 150000.0;

	UPROPERTY(EditAnywhere, Category = "System") bool bDrawDebug = false;

	// Blueprint enfant de ChunkManager : il porte les matériaux et les règles de jeu.
	UPROPERTY(EditAnywhere, Category = "System") TSubclassOf<AChunkManager> PlanetClass;

	// Durée d'un jour en secondes (0 = soleil fixe, venant de l'étoile).
	UPROPERTY(EditAnywhere, Category = "System|Sun") float DayLengthSeconds = 600.f;

	// Matériau lumineux de l'étoile (Unlit), créé dans l'éditeur.
	UPROPERTY(EditAnywhere, Category = "System|Sun") TObjectPtr<UMaterialInterface> StarMaterial;

	UFUNCTION(BlueprintCallable, Category = "System")
	const TArray<FPlanetDesc>& GetPlanets() const { return Planets; }

protected:
	virtual void BeginPlay() override;

private:
	UPROPERTY(ReplicatedUsing = OnRep_ActiveSeed)
	int32 ActiveSeed = MIN_int32;

	UFUNCTION() void OnRep_ActiveSeed();
	void Generate();
	void CreateFarSphere(const FPlanetDesc& Planet);
	void SpawnPlanets();   // hôte uniquement
	void UpdateSun(const FVector& View);

	UPROPERTY() TObjectPtr<AActor> Sun;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> StarSphere;

	UPROPERTY() TObjectPtr<UStaticMesh> SphereMesh;
	UPROPERTY() TObjectPtr<UMaterialInterface> FarMaterial;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> FarSpheres;   // même ordre que Planets

	UPROPERTY() TArray<FPlanetDesc> Planets;
};
