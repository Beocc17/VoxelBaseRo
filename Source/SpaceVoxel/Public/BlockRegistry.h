#pragma once

#include "CoreMinimal.h"

// Définition d'un type de bloc. Données pures : aucune dépendance au rendu.
struct FBlockType
{
	FName Name;                          // identifiant texte : "base:stone"
	FString DisplayName;                 // nom affiché au joueur
	FColor Color = FColor::Magenta;      // couleur de sommet (atlas de textures plus tard)
	bool bSolid = true;                  // bloque le joueur et peut être visé
	bool bOpaque = true;				 // cache les faces des blocs voisins
	// Amplitude de la variation de teinte entre deux blocs de ce type (0 = aucune, 0.06 = ±6 %).
	float TintVariation = 0.06f;
	// Textures par face : noms de fichiers PNG sans extension. NAME_None = pas de texture.
	FName TexTop, TexSide, TexBottom;

	// Numéro de case dans l'atlas, renseigné par FTextureAtlas::Build. 0 = case blanche.
	int32 TileTop = 0, TileSide = 0, TileBottom = 0;
};

// Table des blocs : numéro (uint16, utilisé dans les chunks) <-> définition.
// Lue uniquement depuis le thread principal (meshing, collisions).
class FBlockRegistry
{
public:
	static constexpr uint16 InvalidId = 0xFFFF;

	FBlockRegistry();   // enregistre l'air en ID 0

	// Ajoute un bloc. Si le nom existe déjà, remplace sa définition (un mod peut redéfinir
	// un bloc) et garde son numéro. L'air (ID 0) ne peut pas être modifié.
	uint16 Register(const FBlockType& Type);

	// Numéro d'un bloc par son nom, ou InvalidId s'il est inconnu.
	uint16 FindId(FName Name) const;

	// Définition d'un bloc. Un numéro inconnu renvoie un bloc "inconnu" magenta.
	const FBlockType& Get(uint16 Id) const;

	int32 Num() const { return Types.Num(); }

	// Lit tous les *.json d'un dossier (ordre alphabétique). Renvoie le nombre de blocs lus.
	int32 LoadFromDirectory(const FString& Dir);

	// Pierre, terre, herbe : filet de sécurité si aucun fichier JSON n'est trouvé.
	void RegisterDefaults();
	
	// Accès en écriture à la table : réservé à l'assemblage de l'atlas.
	TArray<FBlockType>& MutableTypes() { return Types; }

private:
	TArray<FBlockType> Types;          // l'indice = le numéro du bloc
	TMap<FName, uint16> NameToId;
	FBlockType Unknown;
};