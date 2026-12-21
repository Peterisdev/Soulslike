#include "BlackFlashSubsystem.h"

#include "BlackFlashActor.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "SoulslikeDamageTypes.h"

static TAutoConsoleVariable<int32> CVarBFEnabled(
	TEXT("bf.Enabled"), 1,
	TEXT("1 = punches can land as a Black Flash, 0 = disabled (original behaviour)."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarBFChance(
	TEXT("bf.Chance"), 0.2f,
	TEXT("Base chance (0..1) that a punch lands as a Black Flash. 0.6 while in the zone."),
	ECVF_Default);

static FAutoConsoleCommandWithWorld CmdBlackFlash(
	TEXT("BlackFlash"),
	TEXT("Previews the Black Flash effect in front of the local player."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (World)
		{
			if (UBlackFlashSubsystem* Sub = World->GetSubsystem<UBlackFlashSubsystem>())
			{
				Sub->Preview();
			}
		}
	}));

bool UBlackFlashSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld();
}

TStatId UBlackFlashSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBlackFlashSubsystem, STATGROUP_Tickables);
}

void UBlackFlashSubsystem::Tick(float DeltaTime)
{
	// Enemies and props spawn and respawn at runtime, so re-scan a couple of times a second.
	ScanTimer -= DeltaTime;
	if (ScanTimer <= 0.f)
	{
		ScanTimer = 0.5f;
		BindDamageTargets();
	}
}

void UBlackFlashSubsystem::BindDamageTargets()
{
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		AActor* Actor = *It;
		if (!Actor->CanBeDamaged() || Bound.Contains(Actor))
		{
			continue;
		}
		const APawn* Pawn = Cast<APawn>(Actor);
		const bool bEnemy = Pawn && !Pawn->IsPlayerControlled();
		const bool bCombatProp = !Pawn && Actor->GetClass()->GetName().StartsWith(TEXT("BP_Combat_"));
		if (bEnemy || bCombatProp)
		{
			Actor->OnTakeAnyDamage.AddUniqueDynamic(this, &UBlackFlashSubsystem::HandleAnyDamage);
			Bound.Add(Actor);
		}
	}
	// Forget destroyed actors.
	for (auto It = Bound.CreateIterator(); It; ++It)
	{
		if (!It->IsValid()) { It.RemoveCurrent(); }
	}
}

void UBlackFlashSubsystem::HandleAnyDamage(AActor* DamagedActor, float Damage, const UDamageType* DamageType,
	AController* InstigatedBy, AActor* DamageCauser)
{
	if (CVarBFEnabled.GetValueOnGameThread() == 0 || Damage <= 0.f || !IsValid(DamagedActor))
	{
		return;
	}
	// Our own bonus damage and the Judgement Cut must not proc.
	if (DamageType && (DamageType->IsA<UBlackFlashDamageType>() || DamageType->IsA<UJudgementCutDamageType>()))
	{
		return;
	}
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APawn* Player = PC ? PC->GetPawn() : nullptr;
	if (!Player || DamagedActor == Player)
	{
		return;
	}
	const bool bFromPlayer = (DamageCauser == Player) || (InstigatedBy && InstigatedBy == PC);
	if (!bFromPlayer)
	{
		return;
	}

	const double Now = GetWorld()->GetRealTimeSeconds();
	const bool bInZone = (Now - LastFlashTime) < 5.0;
	const float Chance = bInZone ? FMath::Max(0.6f, CVarBFChance.GetValueOnGameThread()) : CVarBFChance.GetValueOnGameThread();
	if (FMath::FRand() > Chance)
	{
		return;
	}
	LastFlashTime = Now;
	Proc(DamagedActor, Damage, InstigatedBy, DamageCauser);
}

void UBlackFlashSubsystem::Proc(AActor* Target, float Damage, AController* InstigatedBy, AActor* Causer)
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APawn* Player = PC ? PC->GetPawn() : nullptr;
	const FVector Dir = Player ? (Target->GetActorLocation() - Player->GetActorLocation()).GetSafeNormal() : Target->GetActorForwardVector();

	// Impact point: on the target, on the side facing the puncher, around chest height.
	const FVector Where = Target->GetActorLocation() - Dir * 40.f + FVector(0, 0, 30.f);

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ABlackFlashActor* Fx = GetWorld()->SpawnActor<ABlackFlashActor>(ABlackFlashActor::StaticClass(), FTransform::Identity, Params))
	{
		Fx->Begin(Where, Dir);
	}

	// 2.5x total damage: the punch already landed once, add the remaining 1.5x.
	UGameplayStatics::ApplyDamage(Target, Damage * 1.5f, InstigatedBy, Causer, UBlackFlashDamageType::StaticClass());

	if (ACharacter* Ch = Cast<ACharacter>(Target))
	{
		Ch->LaunchCharacter(Dir * 1100.f + FVector(0, 0, 220.f), true, true);
	}
}

void UBlackFlashSubsystem::Preview()
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APawn* Player = PC ? PC->GetPawn() : nullptr;
	if (!Player)
	{
		return;
	}
	const FVector Dir = Player->GetActorForwardVector();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ABlackFlashActor* Fx = GetWorld()->SpawnActor<ABlackFlashActor>(ABlackFlashActor::StaticClass(), FTransform::Identity, Params))
	{
		Fx->Begin(Player->GetActorLocation() + Dir * 220.f + FVector(0, 0, 40.f), Dir);
	}
}
