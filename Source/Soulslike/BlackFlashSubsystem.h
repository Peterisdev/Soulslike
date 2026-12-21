#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BlackFlashSubsystem.generated.h"

/**
 * Gives the player's punches a chance to land as a Black Flash (Yuji Itadori, Jujutsu Kaisen):
 * 2.5x damage, strong knockback, black-and-red lightning and a hit-stop.
 * Works by listening to damage on enemies / combat props, so no Blueprint or animation is edited.
 * After a Black Flash the "zone" opens: the next punches within a few seconds are far more likely to flash too.
 *
 * Console variables:  bf.Enabled (0 = off),  bf.Chance (0..1, base chance per hit)
 * Console command:    BlackFlash  (previews the effect in front of the player)
 */
UCLASS()
class UBlackFlashSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** Plays the effect (and optionally forces the bonus) at the given actor. */
	void Preview();

private:
	UFUNCTION()
	void HandleAnyDamage(AActor* DamagedActor, float Damage, const UDamageType* DamageType, AController* InstigatedBy, AActor* DamageCauser);

	void BindDamageTargets();
	void Proc(AActor* Target, float Damage, AController* InstigatedBy, AActor* Causer);

	TSet<TWeakObjectPtr<AActor>> Bound;
	float ScanTimer = 0.f;
	double LastFlashTime = -1000.0;
};
