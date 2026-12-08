#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "VoxelHUD.generated.h"

// Interface en jeu : réticule au centre, barre des blocs en bas.
// Le HUD n'existe que chez le joueur local (jamais sur un serveur sans écran).
UCLASS()
class SPACEVOXEL_API AVoxelHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;   // appelée à chaque frame pour dessiner
};