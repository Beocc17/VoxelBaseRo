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

	// Luminosité d'un sommet selon son occlusion : 0 = coincé dans un recoin, 3 = à l'air libre.
	// Réglage du style : rapproche les valeurs de 1.0 pour un AO plus discret.
	constexpr float AOLevels[4] = { 0.50f, 0.68f, 0.84f, 1.0f };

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

	// Comme IsOpaqueAt, pour l'occlusion : une case en diagonale d'un chunk voisin (sortie sur
	// DEUX axes à la fois) n'est pas accessible, on la compte comme de l'air.
	bool IsOpaqueForAO(const FChunkData& C, const FChunkNeighbors& N, const FBlockRegistry& Reg,
		int32 X, int32 Y, int32 Z)
	{
		using namespace VoxelConstants;

		int32 Outside = 0;
		if (X < 0 || X >= ChunkSize) Outside++;
		if (Y < 0 || Y >= ChunkSize) Outside++;
		if (Z < 0 || Z >= ChunkSize) Outside++;
		if (Outside >= 2) return false;

		return IsOpaqueAt(C, N, Reg, X, Y, Z);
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

	// Nombre pseudo-aléatoire entre 0 et 1 qui ne dépend que de la position du bloc.
	// Uniquement des entiers : même résultat sur toutes les machines.
	float HashBlock01(int32 X, int32 Y, int32 Z)
	{
		uint32 H = static_cast<uint32>(X) * 73856093u
			^ static_cast<uint32>(Y) * 19349663u
			^ static_cast<uint32>(Z) * 83492791u;
		H ^= H >> 13;
		H *= 0x5bd1e995u;
		H ^= H >> 15;
		return static_cast<float>(H & 0xFFFFu) / 65535.f;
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

	const FIntVector Origin = Chunk.Coord * ChunkSize;

	for (int32 Z = 0; Z < ChunkSize; Z++)
		for (int32 Y = 0; Y < ChunkSize; Y++)
			for (int32 X = 0; X < ChunkSize; X++)
			{
				const uint16 Id = Chunk.Get(X, Y, Z);
				if (Id == BlockIds::Air) continue;

				const FBlockType& Type = Registry.Get(Id);

				// La couleur sert de TEINTE : elle multiplie la texture dans le matériau.
				// Le JSON est en sRGB, la couleur de sommet est lue en linéaire : on convertit une fois par bloc.
				const FLinearColor BaseColor(Type.Color);

				// Variation de teinte propre à CE bloc (même valeur sur ses six faces).
				const float Noise = HashBlock01(Origin.X + X, Origin.Y + Y, Origin.Z + Z);
				const float Variation = 1.f + (Noise * 2.f - 1.f) * Type.TintVariation;

				for (const FFaceDef& Face : Faces)
				{
					const int32 FX = X + Face.Normal.X;
					const int32 FY = Y + Face.Normal.Y;
					const int32 FZ = Z + Face.Normal.Z;
					if (IsOpaqueAt(Chunk, Neighbors, Registry, FX, FY, FZ)) continue;

					// Quelle texture pour cette face ? Dessus, dessous ou côté.
					const int32 Tile = Face.Normal.Z > 0 ? Type.TileTop
						: Face.Normal.Z < 0 ? Type.TileBottom
						: Type.TileSide;
					const double Col = Tile % AtlasTilesPerRow;
					const double Row = Tile / AtlasTilesPerRow;

					// Les deux axes qui bordent la face (l'axe de la normale est exclu).
					const int32 NormalAxis = Face.Normal.X != 0 ? 0 : (Face.Normal.Y != 0 ? 1 : 2);
					const int32 AxisU = (NormalAxis + 1) % 3;
					const int32 AxisV = (NormalAxis + 2) % 3;

					// Occlusion de chaque coin : on regarde les trois cases voisines dans le plan
					// juste devant la face (deux côtés et la diagonale).
					int32 AO[4];
					for (int32 c = 0; c < 4; c++)
					{
						const int32 DirU = Face.Corners[c][AxisU] ? 1 : -1;
						const int32 DirV = Face.Corners[c][AxisV] ? 1 : -1;

						auto Opaque = [&](int32 DU, int32 DV)
							{
								int32 P[3] = { FX, FY, FZ };
								P[AxisU] += DU;
								P[AxisV] += DV;
								return IsOpaqueForAO(Chunk, Neighbors, Registry, P[0], P[1], P[2]);
							};

						const bool bSide1 = Opaque(DirU, 0);
						const bool bSide2 = Opaque(0, DirV);
						const bool bCorner = Opaque(DirU, DirV);

						// Deux côtés pleins : le coin est forcément noir, quelle que soit la diagonale.
						AO[c] = (bSide1 && bSide2) ? 0 : 3 - (bSide1 ? 1 : 0) - (bSide2 ? 1 : 0) - (bCorner ? 1 : 0);
					}

					const int32 Base = Out.Vertices.Num();
					const FVector N(Face.Normal.X, Face.Normal.Y, Face.Normal.Z);

					for (int32 c = 0; c < 4; c++)
					{
						const FIntVector& Corner = Face.Corners[c];
						Out.Vertices.Add(FVector(X + Corner.X, Y + Corner.Y, Z + Corner.Z) * BlockSize);
						Out.Normals.Add(N);

						// Teinte du bloc x variation x occlusion, en linéaire (pas d'encodage sRGB).
						const float Shade = AOLevels[AO[c]] * Variation;
						Out.Colors.Add(FLinearColor(
							BaseColor.R * Shade, BaseColor.G * Shade, BaseColor.B * Shade, 1.f).ToFColor(false));

						// Position dans l'atlas : (case + position dans la case) / nombre de cases par ligne.
						const double U = (Col + Inset + Face.UV[c].X * (1.0 - 2.0 * Inset)) / AtlasTilesPerRow;
						const double V = (Row + Inset + Face.UV[c].Y * (1.0 - 2.0 * Inset)) / AtlasTilesPerRow;
						Out.UV0.Add(FVector2D(U, V));
					}

					// On coupe le quad selon la diagonale qui relie les deux coins les plus clairs :
					// sinon le dégradé d'occlusion forme une « barre » visible en travers de la face.
					if (AO[0] + AO[2] >= AO[1] + AO[3])
					{
						Out.Triangles.Add(Base + 0); Out.Triangles.Add(Base + 1); Out.Triangles.Add(Base + 2);
						Out.Triangles.Add(Base + 0); Out.Triangles.Add(Base + 2); Out.Triangles.Add(Base + 3);
					}
					else
					{
						Out.Triangles.Add(Base + 1); Out.Triangles.Add(Base + 2); Out.Triangles.Add(Base + 3);
						Out.Triangles.Add(Base + 1); Out.Triangles.Add(Base + 3); Out.Triangles.Add(Base + 0);
					}
				}
			}
}