#include "CombatScalingSubsystem.h"

#include "EngineUtils.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "SoulslikeUtil.h"

static TAutoConsoleVariable<int32> CVarScaling(
	TEXT("combat.Scaling"), 1,
	TEXT("1 = rescale player and enemy health / damage (see UCombatScalingSubsystem), 0 = original Blueprint numbers."),
	ECVF_Default);
static TAutoConsoleVariable<float> CVarPlayerHealth(TEXT("combat.PlayerHealthScale"), 10.f, TEXT("Multiplier on the player's Max HP."), ECVF_Default);
static TAutoConsoleVariable<float> CVarPlayerDamage(TEXT("combat.PlayerDamageScale"), 10.f, TEXT("Multiplier on the player's Melee Damage."), ECVF_Default);
static TAutoConsoleVariable<float> CVarEnemyHealth(TEXT("combat.EnemyHealthScale"), 12.f, TEXT("Multiplier on enemy Max HP."), ECVF_Default);
static TAutoConsoleVariable<float> CVarEnemyDamage(TEXT("combat.EnemyDamageScale"), 7.f, TEXT("Multiplier on enemy Melee Damage."), ECVF_Default);

bool UCombatScalingSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld();
}

TStatId UCombatScalingSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCombatScalingSubsystem, STATGROUP_Tickables);
}

void UCombatScalingSubsystem::Tick(float DeltaTime)
{
	ScanTimer -= DeltaTime;
	if (ScanTimer > 0.f)
	{
		return;
	}
	ScanTimer = 0.2f; // catches freshly spawned / respawned pawns almost immediately

	for (auto It = Scaled.CreateIterator(); It; ++It)
	{
		if (!It->IsValid()) { It.RemoveCurrent(); }
	}
	if (CVarScaling.GetValueOnGameThread() == 0)
	{
		return;
	}
	for (TActorIterator<APawn> It(GetWorld()); It; ++It)
	{
		APawn* Pawn = *It;
		if (Scaled.Contains(Pawn))
		{
			continue;
		}
		double Probe = 0.0;
		if (!SoulslikeUtil::GetNumber(Pawn, TEXT("Max HP"), Probe))
		{
			continue; // not a Blueprint combatant (e.g. the test dummy has its own health)
		}
		Scaled.Add(Pawn);
		const bool bPlayer = Pawn->IsPlayerControlled() || Pawn->ActorHasTag(TEXT("Player"));
		if (bPlayer) { ScalePlayer(Pawn); }
		else { ScaleEnemy(Pawn); }
		double NewMax = 0.0, NewDmg = 0.0;
		SoulslikeUtil::GetNumber(Pawn, TEXT("Max HP"), NewMax);
		SoulslikeUtil::GetNumber(Pawn, TEXT("Melee Damage"), NewDmg);
		UE_LOG(LogTemp, Log, TEXT("CombatScaling: %s %s -> Max HP %.0f, Melee Damage %.1f"), bPlayer ? TEXT("player") : TEXT("enemy"), *Pawn->GetName(), NewMax, NewDmg);
	}
}

void UCombatScalingSubsystem::ScalePlayer(APawn* Pawn)
{
	const float HealthScale = FMath::Max(0.01f, CVarPlayerHealth.GetValueOnGameThread());
	const float DamageScale = FMath::Max(0.01f, CVarPlayerDamage.GetValueOnGameThread());
	double MaxHp = 0.0, Hp = 0.0, Dmg = 0.0;
	if (SoulslikeUtil::GetNumber(Pawn, TEXT("Max HP"), MaxHp))   { SoulslikeUtil::SetNumber(Pawn, TEXT("Max HP"), MaxHp * HealthScale); }
	if (SoulslikeUtil::GetNumber(Pawn, TEXT("Current HP"), Hp))  { SoulslikeUtil::SetNumber(Pawn, TEXT("Current HP"), Hp * HealthScale); }
	if (SoulslikeUtil::GetNumber(Pawn, TEXT("Melee Damage"), Dmg)) { SoulslikeUtil::SetNumber(Pawn, TEXT("Melee Damage"), Dmg * DamageScale); }
}

void UCombatScalingSubsystem::ScaleEnemy(APawn* Pawn)
{
	// Each enemy is a little different, so a group does not all die on the same hit.
	const float Variance = FMath::FRandRange(0.9f, 1.15f);
	const float HealthScale = FMath::Max(0.01f, CVarEnemyHealth.GetValueOnGameThread()) * Variance;
	const float DamageScale = FMath::Max(0.01f, CVarEnemyDamage.GetValueOnGameThread());
	double MaxHp = 0.0, Hp = 0.0, Dmg = 0.0;
	if (SoulslikeUtil::GetNumber(Pawn, TEXT("Max HP"), MaxHp))   { SoulslikeUtil::SetNumber(Pawn, TEXT("Max HP"), MaxHp * HealthScale); }
	if (SoulslikeUtil::GetNumber(Pawn, TEXT("Current HP"), Hp))  { SoulslikeUtil::SetNumber(Pawn, TEXT("Current HP"), Hp * HealthScale); }
	if (SoulslikeUtil::GetNumber(Pawn, TEXT("Melee Damage"), Dmg)) { SoulslikeUtil::SetNumber(Pawn, TEXT("Melee Damage"), Dmg * DamageScale); }
}
