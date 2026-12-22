#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "StarSystemManager.generated.h"

class AChunkManager;
class UStaticMesh;
class UStaticMeshComponent;
class UInstancedStaticMeshComponent;
class UMaterialInterface;

// Genre de corps céleste.
UENUM(BlueprintType)
enum class EBodyKind : uint8
{
	Rocky,       // planète rocheuse (chunks)
	Moon,        // lune (chunks), placée près d'une planète
	GasGiant,    // géante gazeuse : AUCUN chunk, juste une grosse sphère
	Asteroid     // astéroïde (chunks), petit et irrégulier
};

// Description d'un corps : des données seulement, rien n'est encore construit.
USTRUCT(BlueprintType)
struct FPlanetDesc
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "System") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "System") FName Type;
	UPROPERTY(BlueprintReadOnly, Category = "System") EBodyKind Kind = EBodyKind::Rocky;
	UPROPERTY(BlueprintReadOnly, Category = "System") int32 Parent = INDEX_NONE;   // lune : numéro de sa planète
	UPROPERTY(BlueprintReadOnly, Category = "System") FVector Location = FVector::ZeroVector;   // monde, en cm
	UPROPERTY(BlueprintReadOnly, Category = "System") int32 Seed = 0;
	UPROPERTY(BlueprintReadOnly, Category = "System") int32 Radius = 128;      // en blocs
	UPROPERTY(BlueprintReadOnly, Category = "System") int32 Amplitude = 10;    // en blocs
	UPROPERTY(BlueprintReadOnly, Category = "System") float Temperature = 0.8f;
	UPROPERTY(BlueprintReadOnly, Category = "System") float Humidity = 0.5f;
	UPROPERTY(BlueprintReadOnly, Category = "System") float NoiseScale = 0.02f;
	UPROPERTY(BlueprintReadOnly, Category = "System") int32 Octaves = 1;
	UPROPERTY(BlueprintReadOnly, Category = "System") float ClimateScale = 0.015f;
	UPROPERTY(BlueprintReadOnly, Category = "System") FLinearColor Color = FLinearColor::Green;    // vue de loin
	UPROPERTY(BlueprintReadOnly, Category = "System") FLinearColor Color2 = FLinearColor::White;   // 2e couleur des bandes (géantes)
	UPROPERTY(BlueprintReadOnly, Category = "System") int32 Bands = 8;                              // nombre de bandes (géantes)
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

	// Nombre de planètes principales (rocheuses ou géantes).
	UPROPERTY(EditAnywhere, Category = "System") int32 MinPlanets = 3;
	UPROPERTY(EditAnywhere, Category = "System") int32 MaxPlanets = 5;

	// Distances à l'étoile, en cm (300000 = 3 km).
	UPROPERTY(EditAnywhere, Category = "System") double FirstOrbit = 300000.0;
	UPROPERTY(EditAnywhere, Category = "System") double OrbitSpacing = 150000.0;

	// --- Lunes et astéroïdes ---
	// Nombre maximal de lunes par planète (tirage de 0 à ce nombre). Sans type "lune" dans le JSON : aucune.
	UPROPERTY(EditAnywhere, Category = "System|Bodies") int32 MaxMoonsPerPlanet = 2;
	// Écart entre deux lunes d'une même planète, en BLOCS.
	UPROPERTY(EditAnywhere, Category = "System|Bodies") double MoonSpacing = 3000.0;
	// Nombre maximal d'astéroïdes isolés (tirage de 0 à ce nombre). Sans type "astéroïde" : aucun.
	UPROPERTY(EditAnywhere, Category = "System|Bodies") int32 MaxAsteroids = 3;

	// --- Ceintures d'astéroïdes (utilisent les types "astéroïde" du JSON) ---
	// Nombre maximal de ceintures (tirage de 1 à ce nombre). 0 = aucune.
	UPROPERTY(EditAnywhere, Category = "System|Belts") int32 MaxBelts = 2;
	UPROPERTY(EditAnywhere, Category = "System|Belts", meta = (ClampMin = "0", ClampMax = "5000")) int32 AsteroidsPerBelt = 300;
	// Largeur et épaisseur d'une ceinture, en cm.
	UPROPERTY(EditAnywhere, Category = "System|Belts") double BeltWidth = 400000.0;
	UPROPERTY(EditAnywhere, Category = "System|Belts") double BeltThickness = 80000.0;
	// Un astéroïde reçoit ses vrais blocs quand un joueur passe à moins de cette distance (cm).
	UPROPERTY(EditAnywhere, Category = "System|Belts") double BeltSpawnDistance = 300000.0;

	// HÔTE : crée tout de suite le corps de ceinture n° Index (même numérotation que PlanetIndex, à partir de 0).
	void WakeBody(int32 Index);

	// Matériau des géantes gazeuses (voir l'éditeur). Paramètres : ColorA, ColorB (vecteurs), Bands (scalaire).
	UPROPERTY(EditAnywhere, Category = "System|Bodies") TObjectPtr<UMaterialInterface> GasGiantMaterial;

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
	void UpdateBeltBodies(float DeltaSeconds);        // hôte : crée et détruit les astéroïdes proches
	void UpdateBeltVisibility(const FVector& View);   // tous : cache la sphère lointaine des astéroïdes proches
	AChunkManager* SpawnBeltBody(int32 BeltIndex);    // hôte
	FTransform BeltFarTransform(int32 BeltIndex, bool bVisible) const;

	UPROPERTY() TObjectPtr<AActor> Sun;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> StarSphere;

	UPROPERTY() TObjectPtr<UStaticMesh> SphereMesh;
	UPROPERTY() TObjectPtr<UMaterialInterface> FarMaterial;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> FarSpheres;   // même ordre que Planets

	// Planètes principales d'abord, puis lunes, puis astéroïdes.
	UPROPERTY() TArray<FPlanetDesc> Planets;
	// Astéroïdes de ceinture : numéro global = Planets.Num() + indice dans ce tableau.
	UPROPERTY() TArray<FPlanetDesc> Belt;
	UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> BeltInstances;   // un seul composant pour toute la vue lointaine
	TArray<bool> BeltHidden;                                // même ordre que Belt
	TMap<int32, TWeakObjectPtr<AChunkManager>> BeltBodies;  // hôte : astéroïdes qui ont leurs vrais blocs
	TMap<int32, double> Pinned;                             // hôte : indice -> instant de fin de maintien
	float BeltTimer = 0.f;
	float BeltBodyTimer = 0.f;
};