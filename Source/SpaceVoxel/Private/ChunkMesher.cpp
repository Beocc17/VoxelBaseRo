#include "ChunkMesher.h"
#include "BlockRegistry.h"

namespace
{
	struct FFaceDef
	{
		FIntVector Normal;
		FIntVector Corners[4];
	};

	const FFaceDef Faces[6] =
	{
		{ FIntVector(1, 0, 0),{ FIntVector(1,0,0), FIntVector(1,1,0), FIntVector(1,1,1), FIntVector(1,0,1) } },
		{ FIntVector(-1, 0, 0),{ FIntVector(0,0,0), FIntVector(0,0,1), FIntVector(0,1,1), FIntVector(0,1,0) } },
		{ FIntVector(0, 1, 0),{ FIntVector(0,1,0), FIntVector(0,1,1), FIntVector(1,1,1), FIntVector(1,1,0) } },
		{ FIntVector(0, -1, 0),{ FIntVector(0,0,0), FIntVector(1,0,0), FIntVector(1,0,1), FIntVector(0,0,1) } },
		{ FIntVector(0, 0, 1),{ FIntVector(0,0,1), FIntVector(1,0,1), FIntVector(1,1,1), FIntVector(0,1,1) } },
		{ FIntVector(0, 0, -1),{ FIntVector(0,0,0), FIntVector(0,1,0), FIntVector(1,1,0), FIntVector(1,0,0) } },
	};

	// Vrai si le bloc à cette position (peut dépasser d'UNE case hors du chunk) est opaque,
	// donc cache la face qui le touche. Le voisin absent compte comme de l'air.
	bool IsOpaqueAt(const FChunkData& C, const FChunkNeighbors& N, const FBlockRegistry& Reg,
		int32 X, int32 Y, int32 Z)
	{
		using namespace VoxelConstants;

		if (X >= 0 && X < ChunkSize && Y >= 0 && Y < ChunkSize && Z >= 0 && Z < ChunkSize)
			return Reg.Get(C.Get(X, Y, Z)).bOpaque;

		const FChunkData* Nb = nullptr;
		if (X < 0) { Nb = N.Data[1]; X = ChunkSize - 1; }
		else if (X >= ChunkSize) { Nb = N.Data[0]; X = 0; }
		else if (Y < 0) { Nb = N.Data[3]; Y = ChunkSize - 1; }
		else if (Y >= ChunkSize) { Nb = N.Data[2]; Y = 0; }
		else if (Z < 0) { Nb = N.Data[5]; Z = ChunkSize - 1; }
		else { Nb = N.Data[4]; Z = 0; }

		return Nb != nullptr && Reg.Get(Nb->Get(X, Y, Z)).bOpaque;
	}
}

void ChunkMesher::Build(const FChunkData& Chunk, const FChunkNeighbors& Neighbors,
	const FBlockRegistry& Registry, FChunkMeshData& Out)
{
	using namespace VoxelConstants;

	for (int32 Z = 0; Z < ChunkSize; Z++)
		for (int32 Y = 0; Y < ChunkSize; Y++)
			for (int32 X = 0; X < ChunkSize; X++)
			{
				const uint16 Id = Chunk.Get(X, Y, Z);
				if (Id == BlockIds::Air) continue;

				// La couleur vient maintenant des données, plus d'une fonction codée en dur.
				const FColor Color = Registry.Get(Id).Color;

				for (const FFaceDef& Face : Faces)
				{
					if (IsOpaqueAt(Chunk, Neighbors, Registry,
						X + Face.Normal.X, Y + Face.Normal.Y, Z + Face.Normal.Z))
						continue;

					const int32 Base = Out.Vertices.Num();
					const FVector N(Face.Normal.X, Face.Normal.Y, Face.Normal.Z);

					for (const FIntVector& Corner : Face.Corners)
					{
						Out.Vertices.Add(FVector(X + Corner.X, Y + Corner.Y, Z + Corner.Z) * BlockSize);
						Out.Normals.Add(N);
						Out.Colors.Add(Color);
					}

					Out.Triangles.Add(Base + 0); Out.Triangles.Add(Base + 1); Out.Triangles.Add(Base + 2);
					Out.Triangles.Add(Base + 0); Out.Triangles.Add(Base + 2); Out.Triangles.Add(Base + 3);
				}
			}
}