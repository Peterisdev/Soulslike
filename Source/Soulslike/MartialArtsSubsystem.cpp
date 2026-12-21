#include "MartialArtsSubsystem.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Components/InputComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "LockOnSubsystem.h"

static TAutoConsoleVariable<int32> CVarMAEnabled(
	TEXT("ma.Enabled"), 1,
	TEXT("1 = extra martial-art combos on F / Left Bumper, 0 = disabled."),
	ECVF_Default);

namespace
{
	constexpr float ChainFromProgress = 0.5f;   // a strike can be cancelled into the next one after this fraction
	constexpr float ChainWindow = 0.6f;         // seconds after a strike ends in which the string continues
}

bool UMartialArtsSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld();
}

TStatId UMartialArtsSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UMartialArtsSubsystem, STATGROUP_Tickables);
}

void UMartialArtsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// The project only has Attack_01/02/03 and ChargedAttack; the strings below re-time and re-order them.
	Chains.Add({ TEXT("Tiger Combo"), {
		{ TEXT("MM_Attack_02"),      1.30f, 0.00f, 1.0f, 320.f },
		{ TEXT("MM_Attack_01"),      1.40f, 0.00f, 1.0f, 260.f },
		{ TEXT("MM_Attack_03"),      1.15f, 0.10f, 1.5f, 360.f },
		{ TEXT("MM_ChargedAttack"),  1.10f, 0.15f, 3.0f, 520.f },
	} });
	Chains.Add({ TEXT("Dragon Rush"), {
		{ TEXT("MM_Attack_01"),      1.60f, 0.00f, 1.0f, 300.f },
		{ TEXT("MM_Attack_01"),      1.70f, 0.05f, 1.0f, 240.f },
		{ TEXT("MM_Attack_02"),      1.60f, 0.00f, 1.2f, 280.f },
		{ TEXT("MM_Attack_03"),      1.30f, 0.15f, 2.0f, 380.f },
		{ TEXT("MM_ChargedAttack"),  1.30f, 0.20f, 2.5f, 520.f },
	} });
	Chains.Add({ TEXT("Crane Cascade"), {
		{ TEXT("MM_Attack_03"),      1.40f, 0.10f, 1.3f, 340.f },
		{ TEXT("MM_Attack_02"),      1.50f, 0.00f, 1.1f, 260.f },
		{ TEXT("MM_Attack_02"),      1.70f, 0.10f, 1.4f, 260.f },
		{ TEXT("MM_Attack_01"),      1.50f, 0.00f, 1.6f, 300.f },
		{ TEXT("MM_ChargedAttack"),  1.20f, 0.10f, 3.5f, 560.f },
	} });
}

float UMartialArtsSubsystem::GetDamageMultiplier(const UAnimMontage* Montage) const
{
	return (Montage && Montage == ActiveMontage.Get()) ? CurrentMultiplier : 0.f;
}

bool UMartialArtsSubsystem::IsOurMontagePlaying(float* OutProgress) const
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const ACharacter* Player = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	UAnimInstance* Anim = (Player && Player->GetMesh()) ? Player->GetMesh()->GetAnimInstance() : nullptr;
	UAnimMontage* Montage = ActiveMontage.Get();
	if (!Anim || !Montage || !Anim->Montage_IsPlaying(Montage))
	{
		return false;
	}
	if (OutProgress)
	{
		*OutProgress = Anim->Montage_GetPosition(Montage) / FMath::Max(Montage->GetPlayLength(), 0.01f);
	}
	return true;
}

void UMartialArtsSubsystem::Tick(float DeltaTime)
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController();

	// (Re)bind input whenever the local player controller changes.
	if (PC && PC != BoundController.Get() && PC->IsLocalController())
	{
		if (BoundInput && BoundController.IsValid()) { BoundController->PopInputComponent(BoundInput); }
		BoundInput = NewObject<UInputComponent>(PC, TEXT("MartialArtsInput"));
		BoundInput->Priority = 10;
		BoundInput->bBlockInput = false;
		BoundInput->BindKey(EKeys::F, IE_Pressed, this, &UMartialArtsSubsystem::Press);
		BoundInput->BindKey(EKeys::Gamepad_LeftShoulder, IE_Pressed, this, &UMartialArtsSubsystem::Press);
		PC->PushInputComponent(BoundInput);
		BoundController = PC;
	}

	float Progress = 0.f;
	const bool bPlaying = IsOurMontagePlaying(&Progress);
	const double Now = GetWorld()->GetRealTimeSeconds();
	if (bWasPlaying && !bPlaying) { LastEndTime = Now; }
	bWasPlaying = bPlaying;

	// A press made too early is remembered and fires as soon as chaining is allowed.
	if (bBuffered)
	{
		if (bPlaying)
		{
			if (Progress >= ChainFromProgress) { bBuffered = false; PlayStep(); }
		}
		else
		{
			bBuffered = false;
			if (Now - LastEndTime <= ChainWindow) { PlayStep(); }
		}
	}
}

void UMartialArtsSubsystem::Press()
{
	if (CVarMAEnabled.GetValueOnGameThread() == 0 || Chains.IsEmpty())
	{
		return;
	}
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const ACharacter* Player = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	UAnimInstance* Anim = (Player && Player->GetMesh()) ? Player->GetMesh()->GetAnimInstance() : nullptr;
	if (!Anim) { return; }

	// Don't fight the Blueprint's own attacks.
	const UAnimMontage* Current = Anim->GetCurrentActiveMontage();
	if (Current && Current != ActiveMontage.Get() && Current->GetName().Contains(TEXT("Attack")))
	{
		return;
	}

	float Progress = 0.f;
	if (IsOurMontagePlaying(&Progress))
	{
		if (Progress >= ChainFromProgress) { PlayStep(); } else { bBuffered = true; }
		return;
	}
	if (GetWorld()->GetRealTimeSeconds() - LastEndTime > ChainWindow)
	{
		Step = 0; // too slow: the string starts over
	}
	PlayStep();
}

bool UMartialArtsSubsystem::PlayStep()
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	ACharacter* Player = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	UAnimInstance* Anim = (Player && Player->GetMesh()) ? Player->GetMesh()->GetAnimInstance() : nullptr;
	if (!Anim) { return false; }

	const FChain& Chain = Chains[ChainIndex % Chains.Num()];
	if (Step >= Chain.Moves.Num()) { Step = 0; }
	const FMove& Move = Chain.Moves[Step];

	const FString Path = FString::Printf(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/%s.%s"), Move.Sequence, Move.Sequence);
	UAnimSequence* Seq = LoadObject<UAnimSequence>(nullptr, *Path);
	if (!Seq) { return false; }

	UAnimMontage* Montage = Anim->PlaySlotAnimationAsDynamicMontage(Seq, FName(TEXT("DefaultSlot")), 0.06f, 0.2f, Move.Rate, 1, -1.f, Move.StartTime);
	if (!Montage) { return false; }
	ActiveMontage = Montage;
	CurrentMultiplier = Move.Damage;
	bWasPlaying = true;

	// Step into the strike, towards the lock-on target when there is one.
	FVector Dir = Player->GetActorForwardVector();
	if (const ULockOnSubsystem* Lock = GetWorld()->GetSubsystem<ULockOnSubsystem>())
	{
		if (const AActor* Target = Lock->GetTarget())
		{
			Dir = (Target->GetActorLocation() - Player->GetActorLocation()).GetSafeNormal2D();
			Player->SetActorRotation(FRotator(0.f, Dir.Rotation().Yaw, 0.f));
		}
	}
	if (Player->GetCharacterMovement() && Player->GetCharacterMovement()->IsMovingOnGround())
	{
		Player->LaunchCharacter(Dir * Move.Lunge, true, false);
	}

	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(917, 1.2f, Step == Chain.Moves.Num() - 1 ? FColor::Orange : FColor::Cyan,
			FString::Printf(TEXT("%s  %d / %d%s"), Chain.Name, Step + 1, Chain.Moves.Num(), Step == Chain.Moves.Num() - 1 ? TEXT("  FINISHER") : TEXT("")));
	}

	// Advance; after the finisher the next string in the rotation is ready.
	if (++Step >= Chain.Moves.Num())
	{
		Step = 0;
		ChainIndex = (ChainIndex + 1) % Chains.Num();
	}
	return true;
}
