#pragma once

#include "CoreMinimal.h"
#include "ChunkData.h"

class FBlockRegistry;

// Encodage d'un chunk pour le réseau : indépendant des numéros de blocs de chaque machine.
namespace ChunkNetCodec
{
	// Écrase Out. Le contenu est : liste des noms de blocs utilisés, puis séries (nom, répétitions).
	void Encode(const FChunkData& Chunk, const FBlockRegistry& Registry, TArray<uint8>& Out);

	// Renvoie nullptr si les données sont invalides ou tronquées (jamais de chunk à moitié rempli).
	// Un nom de bloc inconnu de cette machine devient de l'air, avec un avertissement.
	TSharedPtr<FChunkData> Decode(const TArray<uint8>& Bytes, const FIntVector& Coord, const FBlockRegistry& Registry);
}