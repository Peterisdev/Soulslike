#include "BlackFlashSubsystem.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "BlackFlashActor.h"
#include "ResourceSubsystem.h"
#include "SoulslikeUtil.h"
#include "Components/SkeletalMeshComponent.h"
#include "CollisionQueryParams.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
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
	TEXT("bf.Chance"), 0.20f,
	TEXT("Base chance (0..1) that a punch lands as a Black Flash. 2.5x (max 40%) while in the zone, and never twice within 0.7 seconds."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarPunchDamage(
	TEXT("bf.PunchDamage"), 1,
	TEXT("1 = punches that the Blueprint did not damage get regular damage from C++, 0 = off."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarBFDebugCapture(
	TEXT("bf.DebugCapture"), 0,
	TEXT("Developer: 1 = once the level has settled, preview a Black Flash and save a screenshot of it (use with bf.DebugPhase to freeze a moment)."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarBFDebugCaptureDelay(
	TEXT("bf.DebugCaptureDelay"), 4.f,
	TEXT("Developer: seconds between the preview and the screenshot of bf.DebugCapture."),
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
	constexpr float ArmExtension = 42.f;       // cm shoulder-to-hand: the arm is (nearly) straight, so the fist is at the end of the punch, not winding up
	constexpr float FistTouchDist = 4.f;       // cm gap between the fist's surface and the enemy's body at which it counts as touching
	constexpr float FistSize = 8.f;            // cm: radius of the fist around the hand point
	constexpr float PunchForward = 40.f;       // cm the fist must be in front of the player: a punch is only landing at the end of the swing      // cm from the wrist to the target's collision: the fist is actually touching it
	constexpr float BlueprintGrace = 0.12f;    // wait this long to see if the Blueprint damages it first

	// Gap in cm between a point (the fist) and the enemy's actual body: the distance to its skeleton's bone
	// segments minus their thickness. The capsule is much bigger than the visible body, so it can't be used
	// to tell when a fist really touches. Negative = inside the body. Returns a huge value if there is no skeleton.
	float DistanceToBody(const ACharacter* Enemy, const FVector& P)
	{
		struct FSeg { const TCHAR* Bone; float Radius; };
		static const FSeg Segs[] = {
			{ TEXT("spine_01"), 19.f }, { TEXT("spine_02"), 19.f }, { TEXT("spine_03"), 19.f }, { TEXT("spine_04"), 19.f },
			{ TEXT("spine_05"), 18.f }, { TEXT("neck_01"), 8.f }, { TEXT("head"), 12.f },
			{ TEXT("upperarm_l"), 8.f }, { TEXT("upperarm_r"), 8.f }, { TEXT("lowerarm_l"), 7.f }, { TEXT("lowerarm_r"), 7.f },
			{ TEXT("hand_l"), 7.f }, { TEXT("hand_r"), 7.f },
			{ TEXT("thigh_l"), 11.f }, { TEXT("thigh_r"), 11.f }, { TEXT("calf_l"), 8.f }, { TEXT("calf_r"), 8.f },
			{ TEXT("foot_l"), 7.f }, { TEXT("foot_r"), 7.f } };
		const USkeletalMeshComponent* M = Enemy ? Enemy->GetMesh() : nullptr;
		float Best = TNumericLimits<float>::Max();
		if (!M)
		{
			return Best;
		}
		for (const FSeg& S : Segs)
		{
			const FName Bone(S.Bone);
			if (M->GetBoneIndex(Bone) == INDEX_NONE)
			{
				continue;
			}
			const FName Parent = M->GetParentBone(Bone);
			const FVector B = M->GetBoneLocation(Bone, EBoneSpaces::WorldSpace);
			const FVector A = Parent.IsNone() ? B : M->GetBoneLocation(Parent, EBoneSpaces::WorldSpace);
			Best = FMath::Min(Best, FMath::PointDistToSegment(P, A, B) - S.Radius);
		}
		return Best;
	}}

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
	if (CVarBFDebugCapture.GetValueOnGameThread() != 0)
	{
		const double RealNow = GetWorld()->GetRealTimeSeconds();
		if (DebugCaptureStage == 0 && RealNow > 12.0)
		{
			DebugCaptureStage = 1;
			UE_LOG(LogTemp, Log, TEXT("BlackFlash debug capture: spawning preview"));
			if (CVarBFDebugCapture.GetValueOnGameThread() == 2)
			{
				// Fist Barrage preview instead of the Black Flash.
				if (APlayerController* CastPC = GetWorld()->GetFirstPlayerController())
				{
					CastPC->ConsoleCommand(TEXT("AddEnergy 100"));
					CastPC->ConsoleCommand(TEXT("FistBarrage"));
				}
			}
			else
			{
				Preview();
			}
			DebugCaptureTime = RealNow;
		}
		else if (DebugCaptureStage == 1 && RealNow > DebugCaptureTime + CVarBFDebugCaptureDelay.GetValueOnGameThread())
		{
			DebugCaptureStage = 2;
			UE_LOG(LogTemp, Log, TEXT("BlackFlash debug capture: screenshot"));
			if (APlayerController* DebugPC = GetWorld()->GetFirstPlayerController())
			{
				DebugPC->ConsoleCommand(TEXT("HighResShot 1"));
			}
		}
	}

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
		// Only things you are meant to hit: not trigger volumes, checkpoints, spawners or lava, which share the BP_Combat_ prefix.
		const FString ClassName = Actor->GetClass()->GetName();
		const bool bCombatProp = !Pawn && (ClassName.StartsWith(TEXT("BP_Combat_Dummy")) || ClassName.StartsWith(TEXT("BP_Combat_DamageableBox")));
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
	for (auto It = ContactRoll.CreateIterator(); It; ++It)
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
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	ACharacter* Player = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	USkeletalMeshComponent* Mesh = Player ? Player->GetMesh() : nullptr;
	UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
	const UAnimMontage* Montage = Anim ? Anim->GetCurrentActiveMontage() : nullptr;
	if (!Montage || !Montage->GetName().Contains(TEXT("Attack")) || DeltaTime <= KINDA_SMALL_NUMBER)
	{
		bHavePrevHands = false;
		return;
	}
	// A charged punch first holds a Charge section (wind-up, the fists move but nothing is hit yet); only the
	// Attack section that follows is the strike.
	if (Montage->GetName().Contains(TEXT("Charged")) && Anim->Montage_GetCurrentSection(Montage) != FName(TEXT("Attack")))
	{
		bHavePrevHands = false;
		return;
	}
	// Damage scales with the character's own Melee Damage so it fits the Blueprint's health values.
	const float BaseDamage = SoulslikeUtil::GetPlayerMeleeDamage(Player);
	const float Damage = BaseDamage * (Montage->GetName().Contains(TEXT("Charged")) ? 2.f : 1.f);
	LastAttackTime = GetWorld()->GetRealTimeSeconds(); // an attack animation is playing right now

	static const FName HandBones[2] = { FName(TEXT("hand_r")), FName(TEXT("hand_l")) };
	static const FName ArmBones[2] = { FName(TEXT("upperarm_r")), FName(TEXT("upperarm_l")) };
	FCollisionQueryParams Params(SCENE_QUERY_STAT(PunchSweep), false, Player);
	FCollisionObjectQueryParams Objects;
	Objects.AddObjectTypesToQuery(ECC_Pawn);
	Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
	Objects.AddObjectTypesToQuery(ECC_PhysicsBody);

	const double Now = GetWorld()->GetRealTimeSeconds();
	for (int32 i = 0; i < 2; ++i)
	{
		const FVector Cur = Mesh->GetSocketLocation(HandBones[i]);
		// A punch only connects once the arm is extended: the wind-up and the first frames of the swing are fast
		// too, and would otherwise count as a hit the instant the button is pressed.
		const bool bExtended = FVector::Dist(Mesh->GetSocketLocation(ArmBones[i]), Cur) >= ArmExtension;
		const FVector Vel2D = FVector(Cur - PrevHand[i]).GetSafeNormal2D();
		const bool bForward = FVector::DotProduct(Cur - Player->GetActorLocation(), Player->GetActorForwardVector()) >= PunchForward;
		// The fist's own surface point, a little beyond the wrist along the forearm.
		const FVector Fist = Cur + (Cur - Mesh->GetSocketLocation(i == 0 ? FName(TEXT("lowerarm_r")) : FName(TEXT("lowerarm_l")))).GetSafeNormal() * FistSize;
		if (bHavePrevHands && bExtended && bForward && FVector::Dist(PrevHand[i], Cur) / DeltaTime >= FistMinSpeed)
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
				// The fist must be travelling towards the target, not past or away from it.
				if (FVector::DotProduct(Vel2D, (Target->GetActorLocation() - Cur).GetSafeNormal2D()) < 0.f)
				{
					continue;
				}
				// Black Flash: only when the fist is physically touching the target (a few cm from its collision),
				// not merely near it during the wind-up. The chance is rolled once per punch, on the first touch.
				{
					const double* Rolled = ContactRoll.Find(Target);
					UPrimitiveComponent* HitComp = Hit.GetComponent();
					float TouchDist = TNumericLimits<float>::Max();
					if (HitComp && !(Rolled && Now - *Rolled < RehitDelay))
					{
						// Against the enemy's real body (bones) when it has a skeleton; otherwise its collision, a tight margin.
						const float BodyGap = DistanceToBody(Cast<ACharacter>(Target), Fist);
						if (BodyGap < TNumericLimits<float>::Max())
						{
							TouchDist = BodyGap - FistSize;
						}
						else
						{
							FVector Closest;
							const float D = HitComp->GetClosestPointOnCollision(Fist, Closest);
							if (D >= 0.f) { TouchDist = D - FistSize; }
						}
					}
					if (TouchDist <= FistTouchDist)
					{
						ContactRoll.Add(Target, Now);
						const bool bInReach = FVector::Dist(Target->GetActorLocation(), Player->GetActorLocation()) <= 450.f;
						if (bInReach && CVarBFEnabled.GetValueOnGameThread() != 0 && Now - LastFlashTime >= 0.7)
						{
							const float Base = CVarBFChance.GetValueOnGameThread();
							const bool bInZone = (Now - LastFlashTime) < 4.0;
							const float Chance = bInZone ? FMath::Min(0.4f, Base * 2.5f) : Base;
							if (FMath::FRand() <= Chance)
							{
								LastFlashTime = Now;
								Proc(Target, Damage, PC, Player);
							}
						}
					}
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

void UBlackFlashSubsystem::ComboHit(AActor* Target, float Damage, float KnockSpeed)
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	APawn* Player = PC ? PC->GetPawn() : nullptr;
	if (!Target || !Player || Target == Player)
	{
		return;
	}
	const double Now = GetWorld()->GetRealTimeSeconds();
	LastAttackTime = Now; // counts as an attack for the skill-energy gain in HandleAnyDamage

	if (!Bound.Contains(Target))
	{
		Target->OnTakeAnyDamage.AddUniqueDynamic(this, &UBlackFlashSubsystem::HandleAnyDamage);
		Bound.Add(Target);
	}

	// Black Flash roll, exactly as for a punch that touches the target.
	const bool bInReach = FVector::Dist(Target->GetActorLocation(), Player->GetActorLocation()) <= 450.f;
	if (bInReach && CVarBFEnabled.GetValueOnGameThread() != 0 && Now - LastFlashTime >= 0.7)
	{
		const float Base = CVarBFChance.GetValueOnGameThread();
		const bool bInZone = (Now - LastFlashTime) < 4.0;
		const float Chance = bInZone ? FMath::Min(0.4f, Base * 2.5f) : Base;
		if (FMath::FRand() <= Chance)
		{
			LastFlashTime = Now;
			Proc(Target, Damage, PC, Player);
		}
	}

	if (CVarPunchDamage.GetValueOnGameThread() == 0)
	{
		return;
	}
	UGameplayStatics::ApplyDamage(Target, Damage * FMath::FRandRange(0.9f, 1.1f), PC, Player, UDamageType::StaticClass());
	if (ACharacter* Ch = Cast<ACharacter>(Target))
	{
		if (KnockSpeed > 0.f)
		{
			const FVector Dir = (Ch->GetActorLocation() - Player->GetActorLocation()).GetSafeNormal2D();
			Ch->LaunchCharacter(Dir * KnockSpeed, true, false); // along the ground only: no hop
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
	// Our own bonus damage and the Fist Barrage must not proc.
	if (DamageType && (DamageType->IsA<UBlackFlashDamageType>() || DamageType->IsA<UFistBarrageDamageType>()))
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

	// Landing hits is what fills the skill energy gauge: heavier hits give more. It only counts a real,
	// successful hit: the player is mid-attack (or just was), and the victim is within punching reach.
	const bool bAttackingNow = (Now - LastAttackTime) < 0.6;
	const bool bInReach = FVector::Dist(DamagedActor->GetActorLocation(), Player->GetActorLocation()) <= 450.f;
	if (bAttackingNow && bInReach)
	{
		if (UResourceSubsystem* Res = GetWorld()->GetSubsystem<UResourceSubsystem>())
		{
			const float Melee = SoulslikeUtil::GetPlayerMeleeDamage(Player);
			Res->AddEnergy(5.f * FMath::Clamp(Damage / FMath::Max(Melee, 0.01f), 0.5f, 3.f));
		}
	}

	// The Black Flash is rolled only in DetectPunches, the instant the fist physically connects.
}

void UBlackFlashSubsystem::Proc(AActor* Target, float Damage, AController* InstigatedBy, AActor* Causer)
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APawn* Player = PC ? PC->GetPawn() : nullptr;
	const FVector Dir = Player ? (Target->GetActorLocation() - Player->GetActorLocation()).GetSafeNormal() : Target->GetActorForwardVector();

	// Impact point: the middle of the target at chest height, so the burst sits well away from the puncher.
	const FVector Where = Target->GetActorLocation() + FVector(0, 0, 30.f);

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ABlackFlashActor* Fx = GetWorld()->SpawnActor<ABlackFlashActor>(ABlackFlashActor::StaticClass(), FTransform::Identity, Params))
	{
		Fx->Begin(Where, Dir);
	}

	if (UResourceSubsystem* Res = GetWorld()->GetSubsystem<UResourceSubsystem>()) { Res->AddEnergy(8.f); }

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
