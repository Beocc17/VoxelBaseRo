#include "ChunkMesher.h"
#include "BlockRegistry.h"

namespace
{
	struct FFaceDef
	{
		FIntVector Normal;
		FIntVector Corners[4];
		FVector2D UV[4];   // position du coin dans SA case de texture (0 ou 1)
	};

	// Les UV sont choisis pour que les textures des côtés soient DROITES (le haut de l'image
	// vers le haut du bloc). Si une face latérale apparaît en miroir, c'est ici qu'il faut inverser U.
	const FFaceDef Faces[6] =
	{
		// +X
		{ FIntVector(1, 0, 0),{ FIntVector(1,0,0), FIntVector(1,1,0), FIntVector(1,1,1), FIntVector(1,0,1) },
		  { FVector2D(1.0, 1.0), FVector2D(0.0, 1.0), FVector2D(0.0, 0.0), FVector2D(1.0, 0.0) } },
		  // -X
		  { FIntVector(-1, 0, 0),{ FIntVector(0,0,0), FIntVector(0,0,1), FIntVector(0,1,1), FIntVector(0,1,0) },
			{ FVector2D(0.0, 1.0), FVector2D(0.0, 0.0), FVector2D(1.0, 0.0), FVector2D(1.0, 1.0) } },
			// +Y
			{ FIntVector(0, 1, 0),{ FIntVector(0,1,0), FIntVector(0,1,1), FIntVector(1,1,1), FIntVector(1,1,0) },
			  { FVector2D(0.0, 1.0), FVector2D(0.0, 0.0), FVector2D(1.0, 0.0), FVector2D(1.0, 1.0) } },
			  // -Y
			  { FIntVector(0, -1, 0),{ FIntVector(0,0,0), FIntVector(1,0,0), FIntVector(1,0,1), FIntVector(0,0,1) },
				{ FVector2D(1.0, 1.0), FVector2D(0.0, 1.0), FVector2D(0.0, 0.0), FVector2D(1.0, 0.0) } },
				// +Z (dessus)
				{ FIntVector(0, 0, 1),{ FIntVector(0,0,1), FIntVector(1,0,1), FIntVector(1,1,1), FIntVector(0,1,1) },
				  { FVector2D(0.0, 0.0), FVector2D(1.0, 0.0), FVector2D(1.0, 1.0), FVector2D(0.0, 1.0) } },
				  // -Z (dessous)
				  { FIntVector(0, 0, -1),{ FIntVector(0,0,0), FIntVector(0,1,0), FIntVector(1,1,0), FIntVector(1,0,0) },
					{ FVector2D(0.0, 0.0), FVector2D(0.0, 1.0), FVector2D(1.0, 1.0), FVector2D(1.0, 0.0) } },
	};

	// Vrai si le bloc à cette position (peut dépasser d'UNE case hors du chunk) est opaque.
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

	// Vrai si ce chunk est uniforme et opaque ET entouré de six chunks uniformes opaques :
	// aucune face n'est visible, inutile de parcourir ses 32 768 cases.
	bool IsFullyHidden(const FChunkData& C, const FChunkNeighbors& N, const FBlockRegistry& Reg)
	{
		if (!C.IsUniform() || !Reg.Get(C.UniformId).bOpaque) return false;
		for (const FChunkData* Nb : N.Data)
		{
			if (!Nb || !Nb->IsUniform() || !Reg.Get(Nb->UniformId).bOpaque) return false;
		}
		return true;
	}
}

void ChunkMesher::Build(const FChunkData& Chunk, const FChunkNeighbors& Neighbors,
	const FBlockRegistry& Registry, FChunkMeshData& Out)
{
	using namespace VoxelConstants;

	// Chunks sans aucune face à dessiner : on évite tout le parcours.
	if (Chunk.IsUniform() && Chunk.UniformId == BlockIds::Air) return;
	if (IsFullyHidden(Chunk, Neighbors, Registry)) return;

	// Petite marge à l'intérieur de chaque case : évite que le pixel voisin de l'atlas
	// "déborde" sur les bords à cause des arrondis de flottants.
	constexpr double Inset = 0.01;

	for (int32 Z = 0; Z < ChunkSize; Z++)
		for (int32 Y = 0; Y < ChunkSize; Y++)
			for (int32 X = 0; X < ChunkSize; X++)
			{
				const uint16 Id = Chunk.Get(X, Y, Z);
				if (Id == BlockIds::Air) continue;

				const FBlockType& Type = Registry.Get(Id);

				// La couleur sert de TEINTE : elle multiplie la texture dans le matériau.
				// Le JSON est en sRGB, la couleur de sommet est lue en linéaire : on convertit une fois par bloc.
				const FColor Color = FLinearColor(Type.Color).ToFColor(false);

				for (const FFaceDef& Face : Faces)
				{
					if (IsOpaqueAt(Chunk, Neighbors, Registry,
						X + Face.Normal.X, Y + Face.Normal.Y, Z + Face.Normal.Z))
						continue;

					// Quelle texture pour cette face ? Dessus, dessous ou côté.
					const int32 Tile = Face.Normal.Z > 0 ? Type.TileTop
						: Face.Normal.Z < 0 ? Type.TileBottom
						: Type.TileSide;
					const double Col = Tile % AtlasTilesPerRow;
					const double Row = Tile / AtlasTilesPerRow;

					const int32 Base = Out.Vertices.Num();
					const FVector N(Face.Normal.X, Face.Normal.Y, Face.Normal.Z);

					for (int32 c = 0; c < 4; c++)
					{
						const FIntVector& Corner = Face.Corners[c];
						Out.Vertices.Add(FVector(X + Corner.X, Y + Corner.Y, Z + Corner.Z) * BlockSize);
						Out.Normals.Add(N);
						Out.Colors.Add(Color);

						// Position dans l'atlas : (case + position dans la case) / nombre de cases par ligne.
						const double U = (Col + Inset + Face.UV[c].X * (1.0 - 2.0 * Inset)) / AtlasTilesPerRow;
						const double V = (Row + Inset + Face.UV[c].Y * (1.0 - 2.0 * Inset)) / AtlasTilesPerRow;
						Out.UV0.Add(FVector2D(U, V));
					}

					Out.Triangles.Add(Base + 0); Out.Triangles.Add(Base + 1); Out.Triangles.Add(Base + 2);
					Out.Triangles.Add(Base + 0); Out.Triangles.Add(Base + 2); Out.Triangles.Add(Base + 3);
				}
			}
}