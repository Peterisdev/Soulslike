#include "HealthBarSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Components/PrimitiveComponent.h"
#include "Rendering/DrawElements.h"
#include "SoulslikeUtil.h"
#include "Styling/SlateBrush.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Layout/SBox.h"

static TAutoConsoleVariable<int32> CVarHealthBar(
	TEXT("hud.HealthBar"), 1,
	TEXT("1 = show the Elden Ring style player health bar, 0 = hide it."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarHideOverhead(
	TEXT("hud.HideOverheadLifeBar"), 1,
	TEXT("1 = hide the Blueprint's floating green life bar above the player (the HUD bar replaces it)."),
	ECVF_Default);

// ---------------------------------------------------------------------------------------------
// The bar itself: a plain Slate leaf widget that paints boxes and a gradient.
// ---------------------------------------------------------------------------------------------
class SEldenHealthBar : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEldenHealthBar) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&) {}

	/** Feed the current values; Real is unscaled seconds so the bar animates during hit-stop / slow motion. */
	void Update(float InHealth, float InMax, float Real)
	{
		const float NewMax = FMath::Max(InMax, 1.f);
		const float NewHealth = FMath::Clamp(InHealth, 0.f, NewMax);
		if (!bInitialised)
		{
			bInitialised = true;
			Trail = NewHealth;
		}
		if (NewHealth < Health - KINDA_SMALL_NUMBER)
		{
			// Took damage: the pale chunk stays where the health was, then drains.
			TrailHold = 0.55f;
		}
		Health = NewHealth;
		Max = NewMax;
		Clock += Real;

		if (Trail < Health)
		{
			Trail = Health; // healing: no trail
		}
		else if (TrailHold > 0.f)
		{
			TrailHold -= Real;
		}
		else
		{
			Trail = FMath::Max(Health, Trail - Real * Max * 0.9f);
		}
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(BarWidth() + 2.f * Pad, BarHeight + 2.f * Pad);
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Clip, FSlateWindowElementList& Out,
		int32 Layer, const FWidgetStyle& Style, bool bParentEnabled) const override
	{
		const float W = BarWidth();
		const float H = BarHeight;
		const float X = Pad, Y = Pad;
		const float Frac = Health / Max;
		const float TrailFrac = Trail / Max;

		auto Box = [&](float Bx, float By, float Bw, float Bh, const FLinearColor& Color, int32 L)
		{
			if (Bw <= 0.f || Bh <= 0.f) { return; }
			FSlateDrawElement::MakeBox(Out, L, Geo.ToPaintGeometry(FVector2f(Bw, Bh), FSlateLayoutTransform(FVector2f(Bx, By))),
				&White, ESlateDrawEffect::None, Color);
		};

		// Soft shadow + dark track.
		Box(X - 3.f, Y - 3.f, W + 6.f, H + 6.f, FLinearColor(0.f, 0.f, 0.f, 0.55f), Layer);
		Box(X, Y, W, H, FLinearColor(0.045f, 0.012f, 0.012f, 0.92f), Layer + 1);

		// Pale chunk of recently lost health.
		if (TrailFrac > Frac)
		{
			Box(X + W * Frac, Y, W * (TrailFrac - Frac), H, FLinearColor(0.88f, 0.70f, 0.28f, 0.95f), Layer + 2);
		}

		// Red fill with a vertical gradient (brighter on top), pulsing slightly when low.
		if (Frac > 0.f)
		{
			const float Pulse = (Frac < 0.25f) ? 0.78f + 0.22f * FMath::Sin(Clock * 7.f) : 1.f;
			TArray<FSlateGradientStop> Stops;
			Stops.Add(FSlateGradientStop(FVector2D(0.f, 0.f), FLinearColor(0.86f * Pulse, 0.17f * Pulse, 0.11f * Pulse, 1.f)));
			Stops.Add(FSlateGradientStop(FVector2D(0.f, H * 0.45f), FLinearColor(0.66f * Pulse, 0.07f * Pulse, 0.05f * Pulse, 1.f)));
			Stops.Add(FSlateGradientStop(FVector2D(0.f, H), FLinearColor(0.34f * Pulse, 0.02f * Pulse, 0.03f * Pulse, 1.f)));
			FSlateDrawElement::MakeGradient(Out, Layer + 3, Geo.ToPaintGeometry(FVector2f(W * Frac, H), FSlateLayoutTransform(FVector2f(X, Y))),
				Stops, Orient_Horizontal /* stops are laid out along Y in the widget's own space */, ESlateDrawEffect::None);
			// Thin highlight along the top edge.
			Box(X, Y, W * Frac, 1.f, FLinearColor(1.f, 0.55f, 0.45f, 0.35f), Layer + 4);
		}

		// Gold-grey frame, like the ornate edge of the original.
		const FLinearColor Frame(0.60f, 0.52f, 0.34f, 0.95f);
		const FLinearColor FrameDim(0.28f, 0.24f, 0.16f, 0.9f);
		Box(X - 1.f, Y - 1.f, W + 2.f, 1.f, Frame, Layer + 5);          // top
		Box(X - 1.f, Y + H, W + 2.f, 1.f, FrameDim, Layer + 5);         // bottom
		Box(X - 1.f, Y - 1.f, 1.f, H + 2.f, Frame, Layer + 5);          // left
		Box(X + W, Y - 1.f, 1.f, H + 2.f, Frame, Layer + 5);           // right
		// End caps that stick out a little.
		Box(X - 4.f, Y - 3.f, 2.f, H + 6.f, Frame, Layer + 5);
		Box(X + W + 2.f, Y - 3.f, 2.f, H + 6.f, Frame, Layer + 5);
		return Layer + 6;
	}

private:
	float BarWidth() const { return FMath::Clamp(280.f + Max * 3.6f, 300.f, 700.f); } // grows with Max HP, like the real thing

	static constexpr float BarHeight = 15.f;
	static constexpr float Pad = 8.f;

	FSlateColorBrush White = FSlateColorBrush(FLinearColor::White);
	bool bInitialised = false;
	float Health = 1.f;
	float Max = 1.f;
	float Trail = 1.f;
	float TrailHold = 0.f;
	float Clock = 0.f;
};

// ---------------------------------------------------------------------------------------------
// Subsystem
// ---------------------------------------------------------------------------------------------
bool UHealthBarSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld();
}

TStatId UHealthBarSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UHealthBarSubsystem, STATGROUP_Tickables);
}

void UHealthBarSubsystem::RemoveWidget()
{
	if (Root.IsValid() && Viewport.IsValid())
	{
		Viewport->RemoveViewportWidgetContent(Root.ToSharedRef());
	}
	Root.Reset();
	Bar.Reset();
}

void UHealthBarSubsystem::Deinitialize()
{
	RemoveWidget();
	Super::Deinitialize();
}

void UHealthBarSubsystem::Tick(float DeltaTime)
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	double Hp = 0.0, MaxHp = 0.0;
	const bool bShow = CVarHealthBar.GetValueOnGameThread() != 0 && Pawn
		&& SoulslikeUtil::GetNumber(Pawn, TEXT("Current HP"), Hp) && SoulslikeUtil::GetNumber(Pawn, TEXT("Max HP"), MaxHp);

	// The Blueprint's floating green life bar sits on top of the character; the HUD bar replaces it.
	if (Pawn && bShow && CVarHideOverhead.GetValueOnGameThread() != 0 && HiddenOverheadFor.Get() != Pawn)
	{
		HiddenOverheadFor = Pawn;
		TInlineComponentArray<UPrimitiveComponent*> Prims;
		Pawn->GetComponents(Prims);
		for (UPrimitiveComponent* C : Prims)
		{
			if (C->GetClass()->GetName() == TEXT("WidgetComponent") && C->GetName().Contains(TEXT("Life")))
			{
				C->SetVisibility(false);
				C->SetHiddenInGame(true);
			}
		}
	}

	if (!bShow)
	{
		RemoveWidget();
		return;
	}

	if (!Root.IsValid())
	{
		UGameViewportClient* VC = GetWorld()->GetGameViewport();
		if (!VC) { return; }
		Viewport = VC;
		Bar = SNew(SEldenHealthBar);
		Root = SNew(SBox)
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Top)
			.Padding(FMargin(44.f, 28.f))
			[
				Bar.ToSharedRef()
			];
		VC->AddViewportWidgetContent(Root.ToSharedRef(), 20);
	}

	const float Real = FMath::Min(static_cast<float>(FApp::GetDeltaTime()), 0.1f);
	Bar->Update(static_cast<float>(Hp), static_cast<float>(MaxHp), Real);
}
