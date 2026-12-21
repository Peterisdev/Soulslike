#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "MartialArtsSubsystem.generated.h"

class UAnimMontage;
class UInputComponent;

/**
 * Extra martial-art fist combos for the player, played on top of the Blueprint character
 * (no Blueprint or animation asset is edited).
 *
 * Press  F  (gamepad: Left Bumper)  repeatedly to chain a string of strikes. Press again just before the
 * current strike ends to keep the string going. Three different strings rotate each time one is finished:
 *   Tiger Combo      4 hits, ends with the heavy finisher
 *   Dragon Rush      5 fast hits, ends with a heavy finisher
 *   Crane Cascade    5 hits that build in power
 * Every strike steps towards the locked-on target (or forward), and each hit is dealt through the
 * punch detection of UBlackFlashSubsystem, so Black Flash can proc on any of them.
 *
 * The moves are the character's existing punch animations re-timed and re-ordered, because
 * no other martial-art animations exist in the project.
 *
 * Console variable: ma.Enabled (0 = off)
 */
UCLASS()
class UMartialArtsSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** > 0 if Montage is one of our strikes: the damage multiplier of that strike. */
	float GetDamageMultiplier(const UAnimMontage* Montage) const;

	void Press();

private:
	struct FMove
	{
		const TCHAR* Sequence;  // animation asset name under /Game/Characters/Mannequins/Anims/Unarmed/Attack
		float Rate;
		float StartTime;        // seconds into the animation (skips wind-up)
		float Damage;           // multiplier on the player's Melee Damage
		float Lunge;            // forward step speed
	};
	struct FChain
	{
		const TCHAR* Name;
		TArray<FMove> Moves;
	};

	bool PlayStep();
	bool IsOurMontagePlaying(float* OutProgress = nullptr) const;

	TArray<FChain> Chains;
	int32 ChainIndex = 0;
	int32 Step = 0;
	bool bBuffered = false;
	bool bWasPlaying = false;
	double LastEndTime = -1000.0;
	float CurrentMultiplier = 0.f;
	TWeakObjectPtr<UAnimMontage> ActiveMontage;

	UPROPERTY() TObjectPtr<UInputComponent> BoundInput;
	UPROPERTY() TWeakObjectPtr<APlayerController> BoundController;
};
