#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CombatScalingSubsystem.generated.h"

/**
 * One place that sets the numbers of the fight, so offence and health stay in proportion.
 *
 * The Blueprint characters ship with tiny values (player 10 HP / 1 damage, enemy 5 HP / 1 damage),
 * which leaves no room for combos, Black Flash (2.5x) or the Judgement Cut to feel different from
 * each other. Every pawn is rescaled once, the first time it is seen, by writing its Blueprint
 * variables ("Max HP", "Current HP", "Melee Damage"):
 *
 *                      HP      damage per hit      (defaults)
 *   player             x10     x10                 10 -> 100 HP,  1 -> 10 per punch
 *   enemy              x12     x7                   5 ->  60 HP,  1 ->  7 per hit  (each enemy 90-115% of that)
 *
 * With that: a punch takes ~1/6 of an enemy, a martial-art string 1.0-3.5x per strike, a Black Flash
 * 2.5x of a punch, the Judgement Cut 9x of a punch, and an enemy needs ~14 hits to kill you.
 * Console variables (read when a pawn first appears, so set them before play or restart):
 *   combat.PlayerHealthScale  combat.PlayerDamageScale  combat.EnemyHealthScale  combat.EnemyDamageScale
 *   combat.Scaling 0          switches the whole thing off (original numbers)
 */
UCLASS()
class UCombatScalingSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

private:
	void ScalePlayer(APawn* Pawn);
	void ScaleEnemy(APawn* Pawn);

	TSet<TWeakObjectPtr<AActor>> Scaled;
	float ScanTimer = 0.f;
};
