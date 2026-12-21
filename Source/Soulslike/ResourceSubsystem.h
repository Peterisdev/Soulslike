#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "ResourceSubsystem.generated.h"

/**
 * The player's skill energy, in the spirit of Stellar Blade's Beta gauge, except that it is earned by
 * being aggressive instead of by parrying or dodging: every hit the player lands on an enemy adds a
 * little (heavier hits add more, a Black Flash adds a bonus), and skills spend part of it.
 *
 *   gauge        0 - 100, shown as 4 segments under the health bar
 *   gain         ~5 per punch, ~10 per charged punch, +8 per Black Flash
 *   Judgement Cut costs 50 (two segments), so the rest stays available for other skills
 *
 * New skills should call TryConsume(Cost) before they fire; it only spends when the full cost is there.
 * Console variables: res.GainScale (multiplier on all gains), res.JudgementCutCost
 * Console command:   AddEnergy <amount>   (testing)
 */
UCLASS()
class UResourceSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static constexpr float MaxEnergy = 100.f;
	static constexpr int32 NumSegments = 4;

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	float GetEnergy() const { return Energy; }
	float GetMaxEnergy() const { return MaxEnergy; }

	/** Cost of the Judgement Cut (res.JudgementCutCost). */
	float GetJudgementCutCost() const;

	void AddEnergy(float Amount);

	/** Spends Cost if there is at least that much. Returns whether it was spent. */
	bool TryConsume(float Cost);

private:
	float Energy = 0.f;
	TWeakObjectPtr<APawn> Owner;
};
