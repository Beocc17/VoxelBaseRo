#include "ChunkGenerator.h"
#include "ChunkData.h"
#include "VoxelBiomes.h"
#include "VoxelClimate.h"

void ChunkGenerator::Generate(FChunkData& Chunk, int32 Seed, const FTerrainBlocks& Blocks,
	const FPlanetParams& Planet, const FVoxelBiomeTable& Biomes)
{
	using namespace VoxelConstants;

	// Origine du chunk et centre du chunk, en coordonnées de BLOCS.
	const FIntVector Origin = Chunk.Coord * ChunkSize;
	const double Half = ChunkSize * 0.5;
	const FVector ChunkCenter(Origin.X + Half, Origin.Y + Half, Origin.Z + Half);

	const double Dist = (ChunkCenter - Planet.Center).Size();
	const double HalfDiag = Half * 1.7320508;   // sqrt(3) × demi-côté : rayon de la sphère qui englobe le cube

	// 1. Chunk entièrement dans le vide : il est déjà rempli de zéros (air).
	if (Dist - HalfDiag > Planet.OuterRadius()) return;

	// 2. Chunk entièrement enfoui : même au point le plus proche de la surface, on est
	//    à plus de 4 blocs de profondeur. C'est de la pierre partout, sans calcul de bruit.
	const double DeepLimit = Planet.InnerRadius() - 4.0;
	if (Dist + HalfDiag < DeepLimit)
	{
		for (uint16& B : Chunk.Blocks) B = Blocks.Stone;
		return;
	}

	// 3. Chunk de surface : on décide bloc par bloc.
	// Décalage dérivé de la seed : deux seeds donnent deux planètes différentes.
	const double Off = (Seed % 10000) * 0.137;
	const FVector NoiseOffset(Off, Off * 2.1, Off * 0.7);

	for (int32 Z = 0; Z < ChunkSize; Z++)
		for (int32 Y = 0; Y < ChunkSize; Y++)
			for (int32 X = 0; X < ChunkSize; X++)
			{
				// Centre du bloc, relatif au centre de la planète.
				const FVector Rel(
					Origin.X + X + 0.5 - Planet.Center.X,
					Origin.Y + Y + 0.5 - Planet.Center.Y,
					Origin.Z + Z + 0.5 - Planet.Center.Z);
				const double R = Rel.Size();

				uint16 Id;
				if (R > Planet.OuterRadius())
				{
					Id = BlockIds::Air;
				}
				else if (R < FMath::Max(DeepLimit, 1e-3))
				{
					Id = Blocks.Stone;
				}
				else
				{
					// Le bruit dépend de la DIRECTION (pas de la position) : il est continu sur toute
					// la sphère. Le résultat est borné à [-1, 1] pour garantir les rayons annoncés.
					const FVector Dir = Rel / R;
					const double N = FMath::Clamp<double>(
						FMath::PerlinNoise3D(Dir * (Planet.Radius * Planet.NoiseScale) + NoiseOffset), -1.0, 1.0);

					const double SurfaceR = Planet.Radius + N * Planet.Amplitude;
					const double Depth = SurfaceR - R;   // > 0 : sous la surface

					if (Depth < 0.0)
					{
						Id = BlockIds::Air;
					}
					else if (Depth < 4.0)
					{
						// Couche de surface (4 blocs) : le biome dépend du climat à cet endroit.
						double Temp, Hum;
						VoxelClimate::Sample(Dir, Planet, Seed, Temp, Hum);
						const FVoxelBiome& Biome = Biomes.Select(Temp, Hum);

						if (Depth < 1.0)                      Id = Biome.Top;
						else if (Depth < 1.0 + Biome.FillerDepth)  Id = Biome.Filler;
						else                                       Id = Blocks.Stone;
					}
					else
					{
						Id = Blocks.Stone;
					}
				}

				Chunk.Blocks[Index(X, Y, Z)] = Id;
			}
}