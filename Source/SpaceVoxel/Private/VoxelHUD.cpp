#include "VoxelHUD.h"
#include "VoxelPlayer.h"
#include "ChunkManager.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"

void AVoxelHUD::DrawHUD()
{
	Super::DrawHUD();
	if (!Canvas) return;

	// Centre de l'écran, quelle que soit la résolution.
	const float CX = Canvas->ClipX * 0.5f;
	const float CY = Canvas->ClipY * 0.5f;

	// --- Réticule : une croix blanche avec un liseré noir pour rester lisible sur tout fond ---
	const float Len = 8.f, Gap = 3.f;
	const FLinearColor Black(0.f, 0.f, 0.f, 0.8f);
	const FLinearColor White = FLinearColor::White;

	// Le trait noir, plus épais, est dessiné en premier : il fait le contour.
	DrawLine(CX - Gap - Len, CY, CX - Gap, CY, Black, 4.f);
	DrawLine(CX + Gap, CY, CX + Gap + Len, CY, Black, 4.f);
	DrawLine(CX, CY - Gap - Len, CX, CY - Gap, Black, 4.f);
	DrawLine(CX, CY + Gap, CX, CY + Gap + Len, Black, 4.f);

	DrawLine(CX - Gap - Len, CY, CX - Gap, CY, White, 2.f);
	DrawLine(CX + Gap, CY, CX + Gap + Len, CY, White, 2.f);
	DrawLine(CX, CY - Gap - Len, CX, CY - Gap, White, 2.f);
	DrawLine(CX, CY + Gap, CX, CY + Gap + Len, White, 2.f);

	// --- Barre des blocs ---
	const AVoxelPlayer* Player = Cast<AVoxelPlayer>(GetOwningPawn());
	if (!Player || !Player->ChunkWorld) return;

	const FBlockRegistry& Reg = Player->ChunkWorld->GetRegistry();
	if (Reg.Num() <= 1) return;   // seulement l'air : rien à afficher

	// Le numéro 0 (air) n'est jamais sélectionnable.
	const int32 Selected = FMath::Clamp(static_cast<int32>(Player->GetSelectedBlock()), 1, Reg.Num() - 1);

	// 9 cases par page. La page affichée est celle qui contient le bloc sélectionné.
	constexpr int32 PerPage = 9;
	const int32 Page = (Selected - 1) / PerPage;
	const int32 First = 1 + Page * PerPage;
	const int32 Last = FMath::Min(First + PerPage - 1, Reg.Num() - 1);
	const int32 Shown = Last - First + 1;

	const float Slot = 44.f, Pad = 6.f;
	const float TotalW = Shown * Slot + (Shown - 1) * Pad;
	float X = CX - TotalW * 0.5f;
	const float Y = Canvas->ClipY - 80.f;

	for (int32 Id = First; Id <= Last; Id++)
	{
		if (Id == Selected)
		{
			DrawRect(White, X - 3.f, Y - 3.f, Slot + 6.f, Slot + 6.f);   // cadre blanc = sélectionné
		}
		else
		{
			DrawRect(Black, X - 1.f, Y - 1.f, Slot + 2.f, Slot + 2.f);
		}
		const FBlockType& Type = Reg.Get(Id);
		UTexture2D* Atlas = Player->ChunkWorld->GetAtlasTexture();
		if (Atlas)
		{
			// Une case de l'atlas, teintée par la couleur du bloc (blanc = texture telle quelle).
			constexpr float T = 1.f / VoxelConstants::AtlasTilesPerRow;
			const float U = (Type.TileSide % VoxelConstants::AtlasTilesPerRow) * T;
			const float V = (Type.TileSide / VoxelConstants::AtlasTilesPerRow) * T;
			DrawTexture(Atlas, X, Y, Slot, Slot, U, V, T, T, FLinearColor(Type.Color));
		}
		else
		{
			DrawRect(FLinearColor(Type.Color), X, Y, Slot, Slot);
		}

		// Quantité possédée (hors mode créatif) ; case assombrie s'il n'en reste plus.
		if (!Player->ChunkWorld->bCreativeMode)
		{
			const int32 Count = Player->CountOf(Type.Name);
			if (Count <= 0)
			{
				DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.65f), X, Y, Slot, Slot);
			}
			else
			{
				DrawText(FString::FromInt(Count), FLinearColor::White, X + 3.f, Y + Slot - 16.f, nullptr, 0.9f);
			}
		}

		X += Slot + Pad;
	}

	// Nom du bloc sélectionné, centré au-dessus de la barre.
	const FString Name = Reg.Get(Selected).DisplayName;
	float TextW = 0.f, TextH = 0.f;
	GetTextSize(Name, TextW, TextH, nullptr, 1.2f);
	DrawText(Name, White, CX - TextW * 0.5f, Y - TextH - 10.f, nullptr, 1.2f);
}