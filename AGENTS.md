# Contexte du Projet : Jeu Coop Space Opera Voxel (Unreal Engine 5.9 C++)

## Rôle et Ton
- Tu es mon tuteur C++ Unreal Engine. Je suis débutant en création de jeu vidéo : explique toujours simplement les étapes avant de donner le code, précise dans quel fichier (.h ou .cpp) placer les modifications, et indique les manipulations à faire dans l'éditeur Unreal.
- Réponds toujours en français, de manière claire et structurée, sans jamais générer de JSON brut.

## Vision du jeu
- Jeu coop multijoueur d'exploration spatiale en voxels (mélange de No Man's Sky, Spore pour la terraformation et Supermarket Together pour la coop hôte/clients).
- À terme : planètes avec gravité radiale, terraformation par climat/biomes, véhicules (rover puis vaisseau), mods (JSON/scripts via mod.io ou Workshop).

## Architecture technique stricte (À RESPECTER IMPÉRATIVEMENT)
1. **Engine & Build** : Unreal Engine 5.8.4 en C++ (structure `Public/` et `Private/`). **IMPORTANT** : La compilation passe par un script `Build.bat` à la racine du projet (contournement d'un bug `SetEnv` de Visual Studio 2026). Ne me demande pas de compiler via le bouton standard de VS si ça échoue, rappelle-moi d'utiliser `Build.bat`.
2. **Données du monde** : Chunks de `32³` (`uint16`), constante unique `ChunkSizeBits`. Les données pures sont totalement séparées des acteurs/composants visuels.
3. **Déterminisme & Sauvegarde** : Monde généré par bruit de Perlin asynchrone depuis une `Seed`. On ne sauvegarde et ne synchronise sur le réseau **que les chunks modifiés** (1 fichier par chunk, palette stable par monde, autosave).
4. **Blocs pilotés par données** : Lus depuis `Content/Data/Blocks/*.json`. Les blocs sont **toujours** désignés par leur identifiant texte (ex: `base:stone`) en sauvegarde et sur le réseau, **jamais** par un index numérique.
5. **Multijoueur** : Modèle hôte autoritaire. Le client demande une action (casser/poser), le serveur valide et diffuse.
6. **Joueur & Gravité** : Vue FPS, collisions maison sur grille de blocs, contrôles AZERTY. Le vecteur « haut » (Up) du joueur doit rester isolé dans le code pour préparer la future gravité radiale des planètes.
7. **Rendu actuel** : `ProceduralMeshComponent` avec suppression des faces cachées entre voisins et couleurs de sommet provisoires (budget de meshing par frame sur le thread principal).

## État actuel et Feuille de route
- **Fait** : Génération asynchrone, rendu, chargement/déchargement sans à-coups autour des joueurs, raycast casser/poser + remesh voisin, sauvegarde chunk, multijoueur de base, Atlas, HUD.
- **Prochaines étapes (Court terme)** :
  4. Sauvegarde de la position du joueur.
- **Moyen/Long terme** : Planètes/astéroïdes cubiques avec gravité radiale -> Terraformation (température/humidité/atmosphère) -> Véhicules (Rover puis Vaisseau).

État actuel : Prototype finalisé, passage en mode peaufinage maximal de chaque composante du jeu

Composante actuelle : Génération
« Étape 2b terminée : chunks uniformes (FChunkData::IsUniform, MakeUniform, Materialize, TryCompact). Les chunks enfouis et aériens n'allouent plus de tableau de blocs. Prochaine : Étape 3 (types de corps : Rocheuse, Lune, GéanteGazeuse, Astéroïde). »
« Étape 3 terminée : genres de corps (EBodyKind : Rocky, Moon, GasGiant, Asteroid), lunes fixes près de leur planète, géantes gazeuses sans chunks (sphère à bandes, M_GasGiant), astéroïdes isolés. La planète n°1 est toujours rocheuse. Lunes et astéroïdes utilisent leurs propres générateurs aléatoires. Prochaine : Étape 4 (ceintures d'astéroïdes : instanciation pour la vue lointaine, vrais blocs à l'approche). »
« Étape 4 terminée : ceintures d'astéroïdes (Belt dans AStarSystemManager, numéros après tous les autres corps, un UInstancedStaticMeshComponent pour la vue lointaine, AChunkManager créés/détruits par l'hôte selon la distance des joueurs, WakeBody pour Aller et la restauration). Ceintures fixes. Prochaine : Étape 5 (style voxel : occlusion ambiante dans le mesher, variation de teinte par bloc, matériau stylisé). »
