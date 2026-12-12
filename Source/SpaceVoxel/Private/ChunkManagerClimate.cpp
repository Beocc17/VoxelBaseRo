// Partie "climat / terraformation" de AChunkManager (même classe, fichier séparé).
#include "ChunkManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Engine/World.h"

void AChunkManager::SetClimateTarget(float Temperature, float Humidity)
{
	if (!HasAuthority()) return;   // seul l'hôte décide
	TargetClimate.TempOffset = FMath::Clamp(Temperature, -1.f, 1.f);
	TargetClimate.HumidityOffset = FMath::Clamp(Humidity, -1.f, 1.f);
	SaveClimate();
	UE_LOG(LogTemp, Warning, TEXT("CLIMAT cible : temp %.2f, hum %.2f"),
		TargetClimate.TempOffset, TargetClimate.HumidityOffset);
}

void AChunkManager::AddClimateTarget(float DeltaTemperature, float DeltaHumidity)
{
	SetClimateTarget(TargetClimate.TempOffset + DeltaTemperature,
		TargetClimate.HumidityOffset + DeltaHumidity);
}

void AChunkManager::UpdateClimate(float DeltaSeconds)
{
	// 1. Serveur : le climat se rapproche de la cible, un petit pas à la fois.
	if (HasAuthority())
	{
		ClimateTimer += DeltaSeconds;
		if (ClimateTimer >= ClimateStepSeconds)
		{
			ClimateTimer = 0.f;
			const float DT = FMath::Clamp(TargetClimate.TempOffset - ClimateState.TempOffset, -ClimateStep, ClimateStep);
			const float DH = FMath::Clamp(TargetClimate.HumidityOffset - ClimateState.HumidityOffset, -ClimateStep, ClimateStep);
			if (DT != 0.f || DH != 0.f)
			{
				ClimateState.TempOffset += DT;
				ClimateState.HumidityOffset += DH;
				ApplyClimate();   // les clients le font dans OnRep_Climate
			}
		}
	}

	// 2. Tout le monde : transforme quelques chunks, si le meshing n'est pas déjà débordé.
	int32 Done = 0;
	while (Done < MaxRefreshPerFrame && DirtyMesh.Num() < 16 && RefreshQueue.Num() > 0)
	{
		const FIntVector Coord = RefreshQueue[0];
		RefreshQueue.RemoveAt(0);
		RefreshQueued.Remove(Coord);

		const TSharedPtr<FChunkData>* Found = Chunks.Find(Coord);
		if (!Found) continue;   // déchargé entre-temps

		if (RefreshChunk(**Found)) DirtyMesh.Add(Coord);
		Done++;
	}
}

void AChunkManager::ApplyClimate()
{
	UE_LOG(LogTemp, Warning, TEXT("CLIMAT cible : temp %.2f, hum %.2f"),
		TargetClimate.TempOffset, TargetClimate.HumidityOffset);

	Planet.TempOffset = ClimateState.TempOffset;
	Planet.HumidityOffset = ClimateState.HumidityOffset;

	// Les chunks déjà en file gardent leur place : aucun n'est oublié si le climat change encore.
	TArray<FIntVector> New;
	for (const TPair<FIntVector, TSharedPtr<FChunkData>>& Pair : Chunks)
	{
		if (!RefreshQueued.Contains(Pair.Key)) New.Add(Pair.Key);
	}
	New.Sort([this](const FIntVector& A, const FIntVector& B)
		{
			return MinDistSqToCenters(A) < MinDistSqToCenters(B);
		});
	for (const FIntVector& C : New)
	{
		RefreshQueue.Add(C);
		RefreshQueued.Add(C);
	}

	OnClimateChanged.Broadcast();
}

bool AChunkManager::RefreshChunk(FChunkData& Chunk) const
{
	return ChunkGenerator::RefreshSurface(Chunk, Seed, TerrainBlocks, Planet, *Biomes);
}

void AChunkManager::OnRep_Climate()
{
	if (bWorldStarted) ApplyClimate();
}

void AChunkManager::LoadClimate()
{
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *(Save.GetDir() / TEXT("climate.txt")))) return;

	TArray<FString> Parts;
	Text.ParseIntoArrayWS(Parts);
	if (Parts.Num() < 4) return;

	ClimateState.TempOffset = FCString::Atof(*Parts[0]);
	ClimateState.HumidityOffset = FCString::Atof(*Parts[1]);
	TargetClimate.TempOffset = FCString::Atof(*Parts[2]);
	TargetClimate.HumidityOffset = FCString::Atof(*Parts[3]);
}

void AChunkManager::SaveClimate() const
{
	if (GetNetMode() == NM_Client || Save.GetDir().IsEmpty()) return;

	const FString Text = FString::Printf(TEXT("%f %f %f %f"),
		ClimateState.TempOffset, ClimateState.HumidityOffset,
		TargetClimate.TempOffset, TargetClimate.HumidityOffset);
	FFileHelper::SaveStringToFile(Text, *(Save.GetDir() / TEXT("climate.txt")));
}
