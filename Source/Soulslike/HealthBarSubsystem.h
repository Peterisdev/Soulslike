#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "HealthBarSubsystem.generated.h"

class SWidget;
class SEldenHealthBar;

/**
 * Elden Ring style health bar for the player, top-left of the screen:
 * a long thin red bar in a dark, gold-edged frame that grows with Max HP, and a pale chunk that
 * lingers where the health just was and then drains away.
 *
 * Reads the Blueprint character's "Current HP" and "Max HP" variables, so nothing in the Blueprint changes.
 * The old floating life bar above the character is not touched; hide it in the Blueprint if you prefer.
 *
 * Console variable: hud.HealthBar (0 = hidden)
 */
UCLASS()
class UHealthBarSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

private:
	void RemoveWidget();

	TSharedPtr<SWidget> Root;
	TSharedPtr<SEldenHealthBar> Bar;
	TWeakObjectPtr<class UGameViewportClient> Viewport;
	TWeakObjectPtr<const APawn> HiddenOverheadFor;
};
