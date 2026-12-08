#include "VoxelTextureAtlas.h"
#include "BlockRegistry.h"
#include "VoxelConstants.h"
#include "Engine/Texture2D.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"
#include "Misc/FileHelper.h"

UTexture2D* FVoxelTextureAtlas::Build(const FString& TexturesDir, FBlockRegistry& Registry)
{
	using namespace VoxelConstants;

	IImageWrapperModule& ImageModule = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	TSharedPtr<IImageWrapper> Png = ImageModule.CreateImageWrapper(EImageFormat::PNG);

	int32 TileSize = 0;                  // fixée par le premier PNG valide
	TArray<TArray<uint8>> Tiles;         // pixels BGRA de chaque case ; l'indice = numéro de case
	Tiles.AddDefaulted();                // case 0 réservée : blanche, remplie plus bas
	TMap<FName, int32> NameToTile;       // un PNG n'est lu (et signalé) qu'une seule fois

	// Renvoie le numéro de case d'une texture, ou 0 (blanc) si elle est absente ou invalide.
	auto GetTile = [&](FName Name) -> int32
		{
			if (Name.IsNone()) return 0;
			if (const int32* Known = NameToTile.Find(Name)) return *Known;

			int32 Result = 0;
			const FString Path = TexturesDir / (Name.ToString() + TEXT(".png"));

			TArray<uint8> File;
			if (!FFileHelper::LoadFileToArray(File, *Path))
			{
				UE_LOG(LogTemp, Warning, TEXT("Texture introuvable : %s"), *Path);
			}
			else if (!Png.IsValid() || !Png->SetCompressed(File.GetData(), File.Num()))
			{
				UE_LOG(LogTemp, Warning, TEXT("PNG invalide : %s"), *Path);
			}
			else
			{
				const int32 W = Png->GetWidth();
				const int32 H = Png->GetHeight();
				TArray64<uint8> Raw;

				if (W <= 0 || W != H)
				{
					UE_LOG(LogTemp, Warning, TEXT("Texture non carrée (%dx%d) : %s"), W, H, *Path);
				}
				else if (TileSize != 0 && W != TileSize)
				{
					UE_LOG(LogTemp, Warning, TEXT("Texture %dx%d refusée (l'atlas est en %dx%d) : %s"), W, H, TileSize, TileSize, *Path);
				}
				else if (Tiles.Num() >= AtlasTilesPerRow * AtlasTilesPerRow)
				{
					UE_LOG(LogTemp, Warning, TEXT("Atlas plein, texture ignorée : %s"), *Path);
				}
				else if (!Png->GetRaw(ERGBFormat::BGRA, 8, Raw) || Raw.Num() != static_cast<int64>(W) * H * 4)
				{
					UE_LOG(LogTemp, Warning, TEXT("Décodage impossible : %s"), *Path);
				}
				else
				{
					TileSize = W;
					Result = Tiles.Num();
					TArray<uint8>& Tile = Tiles.AddDefaulted_GetRef();
					Tile.Append(Raw.GetData(), static_cast<int32>(Raw.Num()));
				}
			}

			NameToTile.Add(Name, Result);   // mémorise aussi les échecs : un seul avertissement par texture
			return Result;
		};

	// Chaque bloc obtient sa case par face.
	for (FBlockType& Type : Registry.MutableTypes())
	{
		Type.TileTop = GetTile(Type.TexTop);
		Type.TileSide = GetTile(Type.TexSide);
		Type.TileBottom = GetTile(Type.TexBottom);
	}

	if (TileSize == 0) TileSize = 16;   // aucune texture : atlas minimal avec la seule case blanche

	// --- Assemblage de l'image finale ---
	const int32 AtlasSize = TileSize * AtlasTilesPerRow;
	TArray<uint8> Atlas;
	Atlas.Init(0, AtlasSize * AtlasSize * 4);

	Tiles[0].Init(255, TileSize * TileSize * 4);   // case 0 : blanc opaque

	for (int32 t = 0; t < Tiles.Num(); t++)
	{
		const int32 Col = t % AtlasTilesPerRow;
		const int32 Row = t / AtlasTilesPerRow;
		for (int32 y = 0; y < TileSize; y++)
		{
			// On copie une ligne de pixels de la case vers sa place dans l'atlas.
			const int32 Dst = ((Row * TileSize + y) * AtlasSize + Col * TileSize) * 4;
			FMemory::Memcpy(&Atlas[Dst], &Tiles[t][y * TileSize * 4], TileSize * 4);
		}
	}

	// --- Création de la texture ---
	UTexture2D* Texture = UTexture2D::CreateTransient(AtlasSize, AtlasSize, PF_B8G8R8A8);
	if (!Texture) return nullptr;

	Texture->Filter = TF_Nearest;      // pixels nets, pas de flou
	Texture->SRGB = true;              // les PNG sont en sRGB : le moteur convertit à la lecture
	Texture->NeverStream = true;
	Texture->AddressX = TA_Clamp;
	Texture->AddressY = TA_Clamp;

	FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
	void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Data, Atlas.GetData(), Atlas.Num());
	Mip.BulkData.Unlock();
	Texture->UpdateResource();

	UE_LOG(LogTemp, Warning, TEXT("Atlas : %d texture(s), cases de %d px, image de %dx%d."),
		Tiles.Num() - 1, TileSize, AtlasSize, AtlasSize);
	return Texture;
}