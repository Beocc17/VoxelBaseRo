#pragma once

#include "CoreMinimal.h"
#include "VoxelConstants.h"

// Données pures d'un chunk. "struct F" : pas de UObject, pas de garbage collector.
// Un chunk est soit PLEIN (Blocks contient ChunkVolume cases), soit UNIFORME (Blocks est vide
// et toutes les cases valent UniformId : aucune mémoire de blocs n'est utilisée).
struct FChunkData
{
	FIntVector Coord;        // coordonnées du chunk (pas des blocs)
	TArray<uint16> Blocks;   // vide = chunk uniforme
	uint16 UniformId = 0;    // contenu d'un chunk uniforme (0 = air)
	bool bNeedsRemesh = false;
	bool bModified = false;  // à sauvegarder / synchroniser

	// Cases touchées par un joueur (posées OU cassées) : la terraformation n'y touche jamais.
	TSet<uint16> EditedBlocks;
	bool bNeedsEditRebuild = false;   // ancienne sauvegarde (v1) : liste à reconstituer

	// Climat avec lequel la surface a été calculée. Valeur impossible = "à recalculer".
	double AppliedTemp = TNumericLimits<double>::Max();
	double AppliedHum = TNumericLimits<double>::Max();

	FChunkData() = default;

	// Un chunk neuf est uniforme (air). Appeler Materialize() avant d'écrire dans Blocks.
	explicit FChunkData(const FIntVector& InCoord)
		: Coord(InCoord)
	{
	}

	bool IsUniform() const { return Blocks.Num() == 0; }

	// Devient uniforme : libère le tableau.
	void MakeUniform(uint16 Id)
	{
		Blocks.Empty();
		UniformId = Id;
	}

	// Alloue le tableau complet, rempli avec le contenu uniforme actuel. Sans effet si déjà plein.
	void Materialize()
	{
		if (Blocks.Num() == 0) Blocks.Init(UniformId, VoxelConstants::ChunkVolume);
	}

	// Repasse en uniforme si toutes les cases sont identiques (économise 64 Ko).
	void TryCompact()
	{
		if (IsUniform()) return;
		const uint16 First = Blocks[0];
		for (const uint16 B : Blocks)
		{
			if (B != First) return;
		}
		MakeUniform(First);
	}

	uint16 GetAtIndex(int32 I) const
	{
		return IsUniform() ? UniformId : Blocks[I];
	}

	uint16 Get(int32 X, int32 Y, int32 Z) const
	{
		return GetAtIndex(VoxelConstants::Index(X, Y, Z));
	}

	// Réservé aux actions des joueurs (la génération écrit directement dans Blocks).
	void Set(int32 X, int32 Y, int32 Z, uint16 Id)
	{
		Materialize();
		const int32 I = VoxelConstants::Index(X, Y, Z);
		Blocks[I] = Id;
		EditedBlocks.Add(static_cast<uint16>(I));
		bNeedsRemesh = true;
		bModified = true;
	}
};