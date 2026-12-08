#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "VoxelPlayer.h"
#include "VoxelHUD.h"
#include "VoxelGameMode.generated.h"   // garde ici la ligne exacte que tu avais : le nom doit correspondre à ton fichier

UCLASS()
class SPACEVOXEL_API AVoxelGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AVoxelGameMode()
	{
		DefaultPawnClass = AVoxelPlayer::StaticClass();
		HUDClass = AVoxelHUD::StaticClass();
	}
};