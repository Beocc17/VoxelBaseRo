#pragma once

#include "CoreMinimal.h"
#include "ChunkData.h"

class FBlockRegistry;

// Sauvegarde d'un monde : un fichier par chunk modifié, plus une palette et la seed.
class FWorldSave
{
public:
	// Ouvre (ou crée) le dossier du monde. Renvoie la seed à utiliser : celle du disque si le
	// monde existe déjà, sinon DefaultSeed. Peut enregistrer dans le registre des blocs
	// "manquants" : à appeler au démarrage, avant tout thread.
	int32 Open(const FString& InDir, FBlockRegistry& Registry, int32 DefaultSeed);

	// Une sauvegarde existe-t-elle pour ce chunk ? (liste en mémoire : pas d'accès disque)
	bool Has(const FIntVector& Coord) const { return SavedCoords.Contains(Coord); }

	const FString& GetDir() const { return Dir; }

	// Table "numéro dans le monde -> numéro dans le registre", partagée et immuable.
	// Une tâche asynchrone en garde une copie : on la REMPLACE quand la palette grandit.
	TSharedPtr<const TArray<uint16>> GetLoadTable() const { return LoadTable; }

	// Écrit un chunk sur disque. Thread principal uniquement. Renvoie false en cas d'échec.
	bool SaveChunk(const FChunkData& Chunk, const FBlockRegistry& Registry);

	// Lit un chunk. Statique et sans état partagé : utilisable depuis un thread de calcul.
	// Renvoie nullptr si le fichier est absent ou corrompu.
	static TSharedPtr<FChunkData> LoadChunkFile(
		const FString& InDir, const FIntVector& Coord, const TArray<uint16>& WorldToRuntime);

private:
	static FString ChunkPath(const FString& InDir, const FIntVector& Coord);

	uint16 WorldIndexOf(FName Name);   // numéro dans le monde, ajouté à la fin s'il est nouveau
	bool WritePalette() const;
	void RebuildLoadTable(const FBlockRegistry& Registry);

	FString Dir;
	TArray<FName> Palette;                   // indice = numéro dans le monde
	TMap<FName, uint16> PaletteIndex;
	bool bPaletteDirty = false;
	TSet<FIntVector> SavedCoords;
	TSharedPtr<const TArray<uint16>> LoadTable;
};