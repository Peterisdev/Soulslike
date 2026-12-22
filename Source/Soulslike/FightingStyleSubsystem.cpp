#include "FightingStyleSubsystem.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Components/InputComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "UObject/UnrealType.h"

static TAutoConsoleVariable<int32> CVarStyleEnabled(TEXT("style.Enabled"), 1, TEXT("0 = fighting styles off."), ECVF_Default);
static TAutoConsoleVariable<float> CVarStyleRate(TEXT("style.PlayRate"), 1.3f, TEXT("Playback speed of style moves."), ECVF_Default);

namespace
{
	struct FStyleDef
	{
		const TCHAR* Name;
		const TCHAR* Asset;
		float Start;   // seconds into the 5 s generated clip where the action begins
		float End;     // and where it is done (the rest of the clip is idle)
	};

	// Active windows come from measuring hand speed in each generated clip.
	const FStyleDef Styles[] =
	{
		{ TEXT("Default"), nullptr, 0.f, 0.f },
		{ TEXT("Boxing: jab, cross, hook"), TEXT("/Game/Variant_Combat/Anims/Kimodo/A_Boxing_JabCrossHook.A_Boxing_JabCrossHook"), 1.00f, 2.60f },
		{ TEXT("Wing Chun: chain punch"), TEXT("/Game/Variant_Combat/Anims/Kimodo/A_WingChun_ChainPunch.A_WingChun_ChainPunch"), 0.20f, 2.20f },
		{ TEXT("Karate: lunge, reverse punch, backfist"), TEXT("/Game/Variant_Combat/Anims/Kimodo/A_Karate_Lunge.A_Karate_Lunge"), 0.20f, 2.50f },
		{ TEXT("Muay Thai: punch, elbow, knee"), TEXT("/Game/Variant_Combat/Anims/Kimodo/A_MuayThai_PunchElbowKnee.A_MuayThai_PunchElbowKnee"), 0.20f, 1.90f },
		{ TEXT("Kung Fu: palm, claw, spinning backfist"), TEXT("/Game/Variant_Combat/Anims/Kimodo/A_KungFu_PalmClawSpin.A_KungFu_PalmClawSpin"), 0.20f, 2.80f },
	};
	constexpr int32 NumStyles = UE_ARRAY_COUNT(Styles);
}

static FAutoConsoleCommandWithWorldAndArgs GStyleCmd(TEXT("FightingStyle"), TEXT("FightingStyle <0-5>: pick a fighting style (0 = default)"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (UFightingStyleSubsystem* S = World ? World->GetSubsystem<UFightingStyleSubsystem>() : nullptr)
		{
			S->SetStyle(Args.Num() > 0 ? FCString::Atoi(*Args[0]) : 0);
		}
	}));

bool UFightingStyleSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld();
}

TStatId UFightingStyleSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UFightingStyleSubsystem, STATGROUP_Tickables);
}

void UFightingStyleSubsystem::Deinitialize()
{
	if (BoundInput && BoundController.IsValid()) { BoundController->PopInputComponent(BoundInput); }
	Super::Deinitialize();
}

void UFightingStyleSubsystem::SetBlueprintAttackLock(ACharacter* Ch, bool bLock) const
{
	if (!Ch) { return; }
	if (FBoolProperty* P = CastField<FBoolProperty>(Ch->GetClass()->FindPropertyByName(TEXT("Is Attacking"))))
	{
		P->SetPropertyValue_InContainer(Ch, bLock);
	}
}

void UFightingStyleSubsystem::SetStyle(int32 Index)
{
	StyleIndex = FMath::Clamp(Index, 0, NumStyles - 1);
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(7711, 3.f, FColor(255, 210, 120),
			FString::Printf(TEXT("Fighting style: %s"), Styles[StyleIndex].Name));
	}
}

void UFightingStyleSubsystem::CycleStyle()
{
	SetStyle((StyleIndex + 1) % NumStyles);
}

void UFightingStyleSubsystem::OnAttackPressed()
{
	if (StyleIndex == 0 || CVarStyleEnabled.GetValueOnGameThread() == 0) { return; }
	if (bBusy)
	{
		bBuffered = true; // chain into the next press once this move is nearly done
		return;
	}
	if (const APlayerController* PC = BoundController.Get())
	{
		StartMove(Cast<ACharacter>(PC->GetPawn()));
	}
}

void UFightingStyleSubsystem::StartMove(ACharacter* Ch)
{
	if (!Ch || !Ch->GetMesh() || !Ch->GetMesh()->GetAnimInstance()) { return; }
	const FStyleDef& Def = Styles[StyleIndex];
	if (!Def.Asset) { return; }

	TObjectPtr<UAnimSequence>& Seq = Loaded.FindOrAdd(StyleIndex);
	if (!Seq) { Seq = LoadObject<UAnimSequence>(nullptr, Def.Asset); }
	if (!Seq)
	{
		UE_LOG(LogTemp, Warning, TEXT("FightingStyle: could not load %s"), Def.Asset);
		return;
	}

	const float Rate = FMath::Max(0.2f, CVarStyleRate.GetValueOnGameThread());
	const float BlendIn = 0.12f, BlendOut = 0.2f;
	const float Span = (Def.End - Def.Start) / Rate;
	UAnimMontage* M = Ch->GetMesh()->GetAnimInstance()->PlaySlotAnimationAsDynamicMontage(
		Seq, FName(TEXT("DefaultSlot")), BlendIn, BlendOut, Rate, 1, FMath::Max(0.05f, Span - BlendOut), Def.Start);
	if (!M) { return; }

	SetBlueprintAttackLock(Ch, true); // the Blueprint must not start its own punch on this click
	if (APlayerController* PC = BoundController.Get())
	{
		PC->SetIgnoreMoveInput(true);
		bLocked = true;
	}
	MovePawn = Ch;
	bBusy = true;
	bBuffered = false;
	MoveStart = GetWorld()->GetRealTimeSeconds();
	MoveEnd = MoveStart + Span;
	UE_LOG(LogTemp, Log, TEXT("FightingStyle: %s (%.2fs)"), Def.Name, Span);
}

void UFightingStyleSubsystem::EndMove(ACharacter* Ch)
{
	bBusy = false;
	if (bLocked && BoundController.IsValid())
	{
		BoundController->SetIgnoreMoveInput(false);
		bLocked = false;
	}
	// Keep the Blueprint locked out while a style is active; release it only in Default style (see Tick).
}

void UFightingStyleSubsystem::Tick(float DeltaTime)
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (PC && PC != BoundController.Get() && PC->IsLocalController())
	{
		if (BoundInput && BoundController.IsValid()) { BoundController->PopInputComponent(BoundInput); }
		BoundInput = NewObject<UInputComponent>(PC, TEXT("FightingStyleInput"));
		BoundInput->Priority = 15;
		BoundInput->bBlockInput = false;
		BoundInput->BindKey(EKeys::Z, IE_Pressed, this, &UFightingStyleSubsystem::CycleStyle).bConsumeInput = false;
		BoundInput->BindKey(EKeys::Gamepad_DPad_Up, IE_Pressed, this, &UFightingStyleSubsystem::CycleStyle).bConsumeInput = false;
		BoundInput->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &UFightingStyleSubsystem::OnAttackPressed).bConsumeInput = false;
		BoundInput->BindKey(EKeys::Gamepad_RightShoulder, IE_Pressed, this, &UFightingStyleSubsystem::OnAttackPressed).bConsumeInput = false;
		PC->PushInputComponent(BoundInput);
		BoundController = PC;
	}

	ACharacter* Ch = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	const bool bStyleOn = StyleIndex != 0 && CVarStyleEnabled.GetValueOnGameThread() != 0;

	if (bBusy)
	{
		const double Now = GetWorld()->GetRealTimeSeconds();
		if (!Ch || Ch != MovePawn.Get() || Now >= MoveEnd)
		{
			EndMove(Ch);
			if (bBuffered && bStyleOn && Ch)
			{
				bBuffered = false;
				StartMove(Ch);
			}
		}
	}

	// Style active: the Blueprint's own attacks stay locked out. Default style: hand them back.
	if (Ch)
	{
		if (bStyleOn) { SetBlueprintAttackLock(Ch, true); }
		else if (!bBusy) { SetBlueprintAttackLock(Ch, false); }
	}
}
