#include "BlackFlashSubsystem.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "BlackFlashActor.h"
#include "MartialArtsSubsystem.h"
#include "SoulslikeUtil.h"
#include "Components/SkeletalMeshComponent.h"
#include "CollisionQueryParams.h"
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

static TAutoConsoleVariable<int32> CVarPunchDamage(
	TEXT("bf.PunchDamage"), 1,
	TEXT("1 = punches that the Blueprint did not damage get regular damage from C++, 0 = off."),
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

namespace
{
	constexpr float FistMinSpeed = 450.f;      // uu/s: slower than this is not a strike
	constexpr float FistRadius = 38.f;
	constexpr float RehitDelay = 0.45f;        // seconds before the same target can be struck again
	constexpr float BlueprintGrace = 0.12f;    // wait this long to see if the Blueprint damages it first
}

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
	DetectPunches(DeltaTime);
	ResolvePendingPunches();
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
	for (auto It = LastPlayerDamage.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid()) { It.RemoveCurrent(); }
	}
	for (auto It = LastPunchContact.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid()) { It.RemoveCurrent(); }
	}
}

void UBlackFlashSubsystem::DetectPunches(float DeltaTime)
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const ACharacter* Player = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	USkeletalMeshComponent* Mesh = Player ? Player->GetMesh() : nullptr;
	UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
	const UAnimMontage* Montage = Anim ? Anim->GetCurrentActiveMontage() : nullptr;
	// Either one of the Blueprint's attack montages, or one of the extra martial-art strikes.
	const UMartialArtsSubsystem* Martial = GetWorld()->GetSubsystem<UMartialArtsSubsystem>();
	const float MartialMultiplier = Martial ? Martial->GetDamageMultiplier(Montage) : 0.f;
	const bool bBlueprintAttack = Montage && Montage->GetName().Contains(TEXT("Attack"));
	if (!Montage || (!bBlueprintAttack && MartialMultiplier <= 0.f) || DeltaTime <= KINDA_SMALL_NUMBER)
	{
		bHavePrevHands = false;
		return;
	}
	// Damage scales with the character's own Melee Damage so it fits the Blueprint's health values.
	const float BaseDamage = SoulslikeUtil::GetPlayerMeleeDamage(Player);
	const float Damage = bBlueprintAttack ? BaseDamage * (Montage->GetName().Contains(TEXT("Charged")) ? 2.f : 1.f)
	                                      : BaseDamage * MartialMultiplier;

	static const FName HandBones[2] = { FName(TEXT("hand_r")), FName(TEXT("hand_l")) };
	FCollisionQueryParams Params(SCENE_QUERY_STAT(PunchSweep), false, Player);
	FCollisionObjectQueryParams Objects;
	Objects.AddObjectTypesToQuery(ECC_Pawn);
	Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
	Objects.AddObjectTypesToQuery(ECC_PhysicsBody);

	const double Now = GetWorld()->GetRealTimeSeconds();
	for (int32 i = 0; i < 2; ++i)
	{
		const FVector Cur = Mesh->GetSocketLocation(HandBones[i]);
		if (bHavePrevHands && FVector::Dist(PrevHand[i], Cur) / DeltaTime >= FistMinSpeed)
		{
			TArray<FHitResult> Hits;
			GetWorld()->SweepMultiByObjectType(Hits, PrevHand[i], Cur, FQuat::Identity, Objects, FCollisionShape::MakeSphere(FistRadius), Params);
			for (const FHitResult& Hit : Hits)
			{
				AActor* Target = Hit.GetActor();
				if (!Target || !Bound.Contains(Target))
				{
					continue;
				}
				const double* Last = LastPunchContact.Find(Target);
				if (Last && Now - *Last < RehitDelay)
				{
					continue;
				}
				LastPunchContact.Add(Target, Now);
				FPendingPunch& P = Pending.AddDefaulted_GetRef();
				P.Target = Target;
				P.Contact = Now;
				P.Due = Now + BlueprintGrace;
				P.Damage = Damage;
			}
		}
		PrevHand[i] = Cur;
	}
	bHavePrevHands = true;
}

void UBlackFlashSubsystem::ResolvePendingPunches()
{
	if (Pending.IsEmpty())
	{
		return;
	}
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	APawn* Player = PC ? PC->GetPawn() : nullptr;
	const double Now = GetWorld()->GetRealTimeSeconds();

	for (int32 i = Pending.Num() - 1; i >= 0; --i)
	{
		const FPendingPunch P = Pending[i];
		if (Now < P.Due)
		{
			continue;
		}
		Pending.RemoveAtSwap(i);

		AActor* Target = P.Target.Get();
		if (!Target || !Player || CVarPunchDamage.GetValueOnGameThread() == 0)
		{
			continue;
		}
		// Did the Blueprint already hurt it with this punch?
		const double* LastHurt = LastPlayerDamage.Find(Target);
		if (LastHurt && *LastHurt >= P.Contact)
		{
			continue;
		}
		// +-10% spread so repeated hits don't read as identical numbers.
		UGameplayStatics::ApplyDamage(Target, P.Damage * FMath::FRandRange(0.9f, 1.1f), PC, Player, UDamageType::StaticClass());
		if (ACharacter* Ch = Cast<ACharacter>(Target))
		{
			const FVector Dir = (Ch->GetActorLocation() - Player->GetActorLocation()).GetSafeNormal2D();
			Ch->LaunchCharacter(Dir * 300.f + FVector(0, 0, 120.f), true, true);
		}
	}
}

void UBlackFlashSubsystem::HandleAnyDamage(AActor* DamagedActor, float Damage, const UDamageType* DamageType,
	AController* InstigatedBy, AActor* DamageCauser)
{
	if (Damage <= 0.f || !IsValid(DamagedActor))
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
	LastPlayerDamage.Add(DamagedActor, Now);

	if (CVarBFEnabled.GetValueOnGameThread() == 0)
	{
		return;
	}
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
