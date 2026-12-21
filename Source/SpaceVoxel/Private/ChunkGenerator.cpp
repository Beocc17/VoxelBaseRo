#include "ChunkGenerator.h"
#include "ChunkData.h"
#include "VoxelBiomes.h"
#include "VoxelClimate.h"

namespace
{
	constexpr double SurfaceDepth = 4.0;

	FVector SeedOffset(int32 Seed)
	{
		const double Off = (Seed % 10000) * 0.137;
		return FVector(Off, Off * 2.1, Off * 0.7);
	}

	// Position du bloc (son centre), relative au centre de la planète.
	FVector RelativePos(const FIntVector& Origin, int32 X, int32 Y, int32 Z, const FPlanetParams& Planet)
	{
		return FVector(
			Origin.X + X + 0.5 - Planet.Center.X,
			Origin.Y + Y + 0.5 - Planet.Center.Y,
			Origin.Z + Z + 0.5 - Planet.Center.Z);
	}

	// Relief entre -1 et 1, ne dépend que de la DIRECTION : c'est ce qui garantit une surface continue.
	double SurfaceNoise(const FVector& Dir, const FVector& NoiseOffset, const FPlanetParams& Planet)
	{
		const FVector OnSurface = Dir * Planet.Radius;   // point sur la sphère moyenne, en blocs
		double Sum = 0.0, Norm = 0.0, Amp = 1.0, Freq = Planet.NoiseScale;

		for (int32 O = 0; O < Planet.Octaves; O++)
		{
			// Un petit décalage par couche, pour qu'elles ne soient pas identiques.
			const FVector Shift(O * 17.3, O * 31.7, O * 5.9);
			Sum += Amp * FMath::PerlinNoise3D(OnSurface * Freq + NoiseOffset + Shift);
			Norm += Amp;
			Amp *= Planet.Gain;
			Freq *= Planet.Lacunarity;
		}
		return FMath::Clamp(Sum / Norm, -1.0, 1.0);
	}
	
	// LA règle du terrain, partagée par la génération et la terraformation.
	uint16 NaturalBlock(const FVector& Rel, int32 Seed, const FVector& NoiseOffset,
		const FTerrainBlocks& Blocks, const FPlanetParams& Planet, const FVoxelBiomeTable& Biomes)
	{
		const double R = Rel.Size();
		if (R > Planet.OuterRadius()) return BlockIds::Air;
		if (R < FMath::Max(Planet.InnerRadius() - SurfaceDepth, 1e-3)) return Blocks.Stone;

		const FVector Dir = Rel / R;
		const double N = SurfaceNoise(Dir, NoiseOffset, Planet);
		const double Depth = Planet.Radius + N * Planet.Amplitude - R;   // > 0 : sous la surface

		if (Depth < 0.0) return BlockIds::Air;
		if (Depth >= SurfaceDepth) return Blocks.Stone;

		double Temp, Hum;
		VoxelClimate::Sample(Dir, Planet, Seed, Temp, Hum);
		const FVoxelBiome& Biome = Biomes.Select(Temp, Hum);

		if (Depth < 1.0) return Biome.Top;
		if (Depth < 1.0 + Biome.FillerDepth) return Biome.Filler;
		return Blocks.Stone;
	}

	// Distance du centre du chunk au centre de la planète, et rayon de sa sphère englobante.
	void ChunkBounds(const FChunkData& Chunk, const FPlanetParams& Planet, double& Dist, double& HalfDiag)
	{
		const double Half = VoxelConstants::ChunkSize * 0.5;
		const FIntVector O = Chunk.Coord * VoxelConstants::ChunkSize;
		Dist = (FVector(O.X + Half, O.Y + Half, O.Z + Half) - Planet.Center).Size();
		HalfDiag = Half * 1.7320508;
	}
}

void ChunkGenerator::Generate(FChunkData& Chunk, int32 Seed, const FTerrainBlocks& Blocks,
	const FPlanetParams& Planet, const FVoxelBiomeTable& Biomes)
{
	using namespace VoxelConstants;

	Chunk.AppliedTemp = Planet.TempOffset;
	Chunk.AppliedHum = Planet.HumidityOffset;

	double Dist, HalfDiag;
	ChunkBounds(Chunk, Planet, Dist, HalfDiag);

	// Vide : uniforme, air.
	if (Dist - HalfDiag > Planet.OuterRadius())
	{
		Chunk.MakeUniform(BlockIds::Air);
		return;
	}

	// Enfoui : uniforme, pierre. C'est ici que la mémoire est économisée.
	if (Dist + HalfDiag < Planet.InnerRadius() - SurfaceDepth)
	{
		Chunk.MakeUniform(Blocks.Stone);
		return;
	}

	Chunk.Materialize();

	const FIntVector Origin = Chunk.Coord * ChunkSize;
	const FVector NoiseOffset = SeedOffset(Seed);

	for (int32 Z = 0; Z < ChunkSize; Z++)
		for (int32 Y = 0; Y < ChunkSize; Y++)
			for (int32 X = 0; X < ChunkSize; X++)
			{
				Chunk.Blocks[Index(X, Y, Z)] = NaturalBlock(
					RelativePos(Origin, X, Y, Z, Planet), Seed, NoiseOffset, Blocks, Planet, Biomes);
			}

	// Chunk de bordure qui se révèle tout air ou toute pierre : on libère le tableau.
	Chunk.TryCompact();
}

bool ChunkGenerator::RefreshSurface(FChunkData& Chunk, int32 Seed, const FTerrainBlocks& Blocks,
	const FPlanetParams& Planet, const FVoxelBiomeTable& Biomes)
{
	using namespace VoxelConstants;

	// Ancienne sauvegarde : tout ce qui diffère du terrain d'origine (climat à 0) vient d'un joueur.
	if (Chunk.bNeedsEditRebuild)
	{
		FPlanetParams Original = Planet;
		Original.TempOffset = 0.0;
		Original.HumidityOffset = 0.0;

		FChunkData Reference(Chunk.Coord);
		Generate(Reference, Seed, Blocks, Original, Biomes);
		for (int32 I = 0; I < ChunkVolume; I++)
		{
			if (Chunk.GetAtIndex(I) != Reference.GetAtIndex(I)) Chunk.EditedBlocks.Add(static_cast<uint16>(I));
		}
		Chunk.bNeedsEditRebuild = false;
	}

	if (Chunk.AppliedTemp == Planet.TempOffset && Chunk.AppliedHum == Planet.HumidityOffset) return false;
	Chunk.AppliedTemp = Planet.TempOffset;
	Chunk.AppliedHum = Planet.HumidityOffset;

	double Dist, HalfDiag;
	ChunkBounds(Chunk, Planet, Dist, HalfDiag);
	const double DeepLimit = Planet.InnerRadius() - SurfaceDepth;
	if (Dist - HalfDiag > Planet.OuterRadius() || Dist + HalfDiag < DeepLimit) return false;

	// Chunk d'air pur : aucun bloc de surface à transformer.
	if (Chunk.IsUniform() && Chunk.UniformId == BlockIds::Air) return false;

	const FIntVector Origin = Chunk.Coord * ChunkSize;
	const FVector NoiseOffset = SeedOffset(Seed);
	bool bChanged = false;

	for (int32 Z = 0; Z < ChunkSize; Z++)
		for (int32 Y = 0; Y < ChunkSize; Y++)
			for (int32 X = 0; X < ChunkSize; X++)
			{
				const int32 I = Index(X, Y, Z);
				const uint16 Current = Chunk.GetAtIndex(I);
				if (Current == BlockIds::Air || Chunk.EditedBlocks.Contains(static_cast<uint16>(I))) continue;

				// Seule la coquille de surface peut changer : on évite le bruit ailleurs.
				const FVector Rel = RelativePos(Origin, X, Y, Z, Planet);
				const double R = Rel.Size();
				if (R < DeepLimit || R > Planet.OuterRadius()) continue;

				const uint16 Id = NaturalBlock(Rel, Seed, NoiseOffset, Blocks, Planet, Biomes);
				if (Id != BlockIds::Air && Id != Current)
				{
					Chunk.Materialize();   // un chunk uniforme qui change devient un chunk plein
					Chunk.Blocks[I] = Id;
					bChanged = true;
				}
			}

	return bChanged;
}
