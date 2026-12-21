#include "HealthBarSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Components/PrimitiveComponent.h"
#include "Rendering/DrawElements.h"
#include "Misc/App.h"
#include "ResourceSubsystem.h"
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

	/** Skill energy gauge shown under the health bar: Energy of EnergyMax, in Segments chunks; SkillCost lights up what the next skill would spend. */
	void SetEnergy(float InEnergy, float InEnergyMax, int32 InSegments, float InSkillCost)
	{
		Energy = InEnergy;
		EnergyMax = FMath::Max(InEnergyMax, 1.f);
		Segments = FMath::Max(InSegments, 1);
		SkillCost = InSkillCost;
	}

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		return FVector2D(BarWidth() + 2.f * Pad, BarHeight + GaugeGap + GaugeHeight + 2.f * Pad);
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

		// Skill energy: short blue segmented gauge under the health bar (the Stellar Blade style chunks).
		const float GY = Y + H + GaugeGap;
		const float GW = W * 0.55f;
		const float SegGap = 4.f;
		const float SegW = (GW - SegGap * (Segments - 1)) / Segments;
		const float PerSeg = EnergyMax / Segments;
		const bool bCanCast = SkillCost > 0.f && Energy + KINDA_SMALL_NUMBER >= SkillCost;
		const float Pulse = 0.65f + 0.35f * FMath::Sin(Clock * 6.f);
		for (int32 i = 0; i < Segments; ++i)
		{
			const float SX = X + i * (SegW + SegGap);
			const float Fill = FMath::Clamp((Energy - i * PerSeg) / PerSeg, 0.f, 1.f);
			Box(SX - 1.f, GY - 1.f, SegW + 2.f, GaugeHeight + 2.f, FLinearColor(0.f, 0.f, 0.f, 0.6f), Layer + 5);
			Box(SX, GY, SegW, GaugeHeight, FLinearColor(0.02f, 0.05f, 0.09f, 0.9f), Layer + 6);
			if (Fill > 0.f)
			{
				const bool bFull = Fill >= 1.f;
				const float Glow = (bFull && bCanCast) ? Pulse : 1.f;
				Box(SX, GY, SegW * Fill, GaugeHeight, bFull ? FLinearColor(0.35f * Glow, 0.80f * Glow, 1.f * Glow, 1.f) : FLinearColor(0.16f, 0.45f, 0.78f, 1.f), Layer + 7);
				Box(SX, GY, SegW * Fill, 1.f, FLinearColor(0.85f, 0.95f, 1.f, 0.55f), Layer + 8);
			}
			// Frame; bright while the segment is part of what the next skill would spend.
			const bool bSpent = SkillCost > 0.f && (i * PerSeg) < SkillCost - KINDA_SMALL_NUMBER;
			const FLinearColor Edge = (bCanCast && bSpent) ? FLinearColor(0.55f, 0.9f, 1.f, 0.95f) : FLinearColor(0.32f, 0.42f, 0.5f, 0.85f);
			Box(SX, GY - 1.f, SegW, 1.f, Edge, Layer + 9);
			Box(SX, GY + GaugeHeight, SegW, 1.f, Edge, Layer + 9);
			Box(SX - 1.f, GY - 1.f, 1.f, GaugeHeight + 2.f, Edge, Layer + 9);
			Box(SX + SegW, GY - 1.f, 1.f, GaugeHeight + 2.f, Edge, Layer + 9);
		}
		return Layer + 10;
	}

private:
	float BarWidth() const { return FMath::Clamp(280.f + Max * 3.6f, 300.f, 700.f); } // grows with Max HP, like the real thing

	static constexpr float BarHeight = 15.f;
	static constexpr float GaugeGap = 7.f;
	static constexpr float GaugeHeight = 7.f;
	static constexpr float Pad = 8.f;

	FSlateColorBrush White = FSlateColorBrush(FLinearColor::White);
	bool bInitialised = false;
	float Health = 1.f;
	float Max = 1.f;
	float Trail = 1.f;
	float TrailHold = 0.f;
	float Clock = 0.f;
	float Energy = 0.f;
	float EnergyMax = 100.f;
	int32 Segments = 4;
	float SkillCost = 0.f;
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
	if (const UResourceSubsystem* Res = GetWorld()->GetSubsystem<UResourceSubsystem>())
	{
		Bar->SetEnergy(Res->GetEnergy(), Res->GetMaxEnergy(), UResourceSubsystem::NumSegments, Res->GetJudgementCutCost());
	}
}
