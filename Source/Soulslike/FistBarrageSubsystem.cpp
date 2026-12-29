#include "FistBarrageSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Components/InputComponent.h"
#include "FistBarrageActor.h"
#include "ResourceSubsystem.h"

static TAutoConsoleVariable<int32> CVarJCEnabled(
	TEXT("fb.Enabled"), 1,
	TEXT("1 = Fist Barrage ability available (V / gamepad LB + X), 0 = fully disabled (original behaviour)."),
	ECVF_Default);

static FAutoConsoleCommandWithWorld CmdFistBarrage(
	TEXT("FistBarrage"),
	TEXT("Performs the Fist Barrage skill from the local player's pawn."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (World)
		{
			if (UFistBarrageSubsystem* Sub = World->GetSubsystem<UFistBarrageSubsystem>())
			{
				Sub->Trigger();
			}
		}
	}));

bool UFistBarrageSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->IsGameWorld());
}

TStatId UFistBarrageSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UFistBarrageSubsystem, STATGROUP_Tickables);
}

void UFistBarrageSubsystem::Tick(float DeltaTime)
{
	// (Re)bind input whenever the local player controller changes.
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (PC && PC != BoundController.Get() && PC->IsLocalController())
	{
		if (BoundInput && BoundController.IsValid())
		{
			BoundController->PopInputComponent(BoundInput);
		}
		BoundInput = NewObject<UInputComponent>(PC, TEXT("FistBarrageInput"));
		BoundInput->Priority = 10;
		BoundInput->bBlockInput = false;
		BoundInput->BindKey(EKeys::V, IE_Pressed, this, &UFistBarrageSubsystem::Trigger);
		BoundInput->BindKey(EKeys::Gamepad_FaceButton_Left, IE_Pressed, this, &UFistBarrageSubsystem::TriggerFromPad);
		PC->PushInputComponent(BoundInput);
		BoundController = PC;
	}
}

void UFistBarrageSubsystem::TriggerFromPad()
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (PC && PC->IsInputKeyDown(EKeys::Gamepad_LeftShoulder))
	{
		Trigger();
	}
}

void UFistBarrageSubsystem::Trigger()
{
	if (CVarJCEnabled.GetValueOnGameThread() == 0 || Active.IsValid())
	{
		return;
	}
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (!Pawn)
	{
		return;
	}

	// The backflip needs solid ground under the feet (not mid-air, not in flight).
	if (const ACharacter* Ch = Cast<ACharacter>(Pawn))
	{
		const UCharacterMovementComponent* Move = Ch->GetCharacterMovement();
		if (!Move || !Move->IsMovingOnGround())
		{
			if (GEngine)
			{
				GEngine->AddOnScreenDebugMessage(919, 1.5f, FColor::Orange, TEXT("Fist Barrage needs solid ground"));
			}
			return;
		}
	}

	// Costs part of the skill energy gauge (filled by landing hits); nothing is spent unless it can be paid in full.
	UResourceSubsystem* Res = GetWorld()->GetSubsystem<UResourceSubsystem>();
	const float Cost = Res ? Res->GetFistBarrageCost() : 0.f;
	if (Res && !Res->TryConsume(Cost))
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(918, 1.5f, FColor::Cyan, FString::Printf(TEXT("Fist Barrage needs %.0f energy (you have %.0f) - land hits to charge it"), Cost, Res->GetEnergy()));
		}
		return;
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AFistBarrageActor* Cut = GetWorld()->SpawnActor<AFistBarrageActor>(AFistBarrageActor::StaticClass(), FTransform::Identity, Params);
	if (Cut)
	{
		Active = Cut;
		Cut->Begin(Pawn);
	}
}
