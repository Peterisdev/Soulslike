#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BlackFlashSubsystem.generated.h"

/**
 * Combat layer on top of the Blueprint combat character, without touching any Blueprint:
 *
 * 1. Punch detection. While an attack montage plays, the player's fists are swept every frame.
 *    A fast fist touching an enemy / combat prop counts as a hit. If the Blueprint did not already
 *    deal damage to it within a moment (as happens for actors that don't take regular damage,
 *    like the test dummies), the punch applies regular damage itself (25 combo, 60 charged).
 *
 * 2. Black Flash (Yuji Itadori, Jujutsu Kaisen). Any player punch has a chance to land as a Black Flash:
 *    2.5x damage, strong knockback, black-and-red lightning and a hit-stop. After one, the "zone"
 *    opens: the next punches within a few seconds are much more likely to flash too.
 *
 * Console variables:  bf.Enabled (0 = off),  bf.Chance (0..1, base chance per hit),  bf.PunchDamage (0 = off)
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

	/** Plays the effect in front of the player. */
	void Preview();

	/**
	 * One landed hit of a combo attack (hand or foot). Goes through the same Black Flash roll, damage and
	 * skill-energy rules as a regular punch. KnockSpeed pushes the target away along the ground (no hop).
	 */
	void ComboHit(AActor* Target, float Damage, float KnockSpeed);

private:
	struct FPendingPunch
	{
		TWeakObjectPtr<AActor> Target;
		double Contact = 0.0;
		double Due = 0.0;
		float Damage = 25.f;
	};

	UFUNCTION()
	void HandleAnyDamage(AActor* DamagedActor, float Damage, const UDamageType* DamageType, AController* InstigatedBy, AActor* DamageCauser);

	void BindDamageTargets();
	void DetectPunches(float DeltaTime);
	void ResolvePendingPunches();
	void Proc(AActor* Target, float Damage, AController* InstigatedBy, AActor* Causer);

	TSet<TWeakObjectPtr<AActor>> Bound;
	TMap<TWeakObjectPtr<AActor>, double> LastPlayerDamage; // last time regular damage from the player reached an actor
	TMap<TWeakObjectPtr<AActor>, double> LastPunchContact;
	TMap<TWeakObjectPtr<AActor>, double> ContactRoll; // when the Black Flash chance was last rolled for a target (once per punch, on fist touch)
	TArray<FPendingPunch> Pending;
	FVector PrevHand[2] = { FVector::ZeroVector, FVector::ZeroVector };
	bool bHavePrevHands = false;
	double LastAttackTime = -1000.0;
	float ScanTimer = 0.f;
	int32 DebugCaptureStage = 0;
	double DebugCaptureTime = 0.0;
	double LastFlashTime = -1000.0;
};
