#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "Subsystems/WorldSubsystem.h"
#include "TestDummy.generated.h"

/**
 * Stationary punching bag for testing Black Flash and Judgement Cut.
 * A real Pawn, so it takes normal damage, can be knocked back and is targeted by the Judgement Cut.
 * Shows its health and every hit above its head, and refills itself after being knocked out.
 */
UCLASS(NotBlueprintable)
class ATestDummy : public ACharacter
{
	GENERATED_BODY()

public:
	ATestDummy();

	virtual void Tick(float DeltaSeconds) override;
	virtual float TakeDamage(float DamageAmount, const FDamageEvent& DamageEvent, AController* EventInstigator, AActor* DamageCauser) override;

private:
	static constexpr float MaxHealth = 1000.f;
	float Health = MaxHealth;
	float RefillTimer = -1.f;
};

/**
 * Spawns three test dummies in front of the player at the start of play.
 * Console:  SpawnTestDummy  (spawns one more in front of you)
 * Disable the automatic spawn with  jc.TestDummies 0
 */
UCLASS()
class UTestDummySubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** Spawns a dummy at Distance in front of the player, offset sideways. */
	void SpawnDummy(float Distance, float SideOffset);

private:
	bool bSpawnedInitial = false;
};
