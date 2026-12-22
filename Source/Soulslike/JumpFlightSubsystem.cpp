#include "JumpFlightSubsystem.h"
#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "UObject/UnrealType.h"

static TAutoConsoleVariable<int32> CVarJumpEnabled(TEXT("jump.Enabled"), 1,
	TEXT("1 = tap Space jumps, hold Space flies. 0 = original Blueprint behaviour (press in mid-air = flight)."), ECVF_Default);
static TAutoConsoleVariable<float> CVarFlightHold(TEXT("jump.FlightHold"), 0.35f,
	TEXT("Seconds Space must be held to switch to flight mode."), ECVF_Default);

namespace
{
	const FName JumpAction(TEXT("Jump"));
}

bool UJumpFlightSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld();
}

TStatId UJumpFlightSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UJumpFlightSubsystem, STATGROUP_Tickables);
}

void UJumpFlightSubsystem::Deinitialize()
{
	if (BoundInput && BoundController.IsValid())
	{
		BoundController->PopInputComponent(BoundInput);
	}
	RestoreJumpMapping();
	Super::Deinitialize();
}

ACharacter* UJumpFlightSubsystem::GetCharacter() const
{
	const APlayerController* PC = BoundController.Get();
	return PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
}

UObject* UJumpFlightSubsystem::GetFlightComponent(ACharacter* Ch) const
{
	if (!Ch) { return nullptr; }
	const FObjectProperty* Prop = CastField<FObjectProperty>(Ch->GetClass()->FindPropertyByName(TEXT("SuperheroFlightComponent")));
	return Prop ? Prop->GetObjectPropertyValue_InContainer(Ch) : nullptr;
}

bool UJumpFlightSubsystem::IsFlying(ACharacter* Ch) const
{
	const UCharacterMovementComponent* Move = Ch ? Ch->GetCharacterMovement() : nullptr;
	return Move && Move->MovementMode == MOVE_Flying;
}

void UJumpFlightSubsystem::CallNoParams(UObject* Comp, const TCHAR* FunctionName) const
{
	if (!Comp) { return; }
	if (UFunction* Fn = Comp->FindFunction(FunctionName))
	{
		if (Fn->ParmsSize == 0)
		{
			Comp->ProcessEvent(Fn, nullptr);
		}
		else
		{
			TArray<uint8> Params;
			Params.SetNumZeroed(Fn->ParmsSize);
			Comp->ProcessEvent(Fn, Params.GetData());
		}
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("JumpFlight: %s not found on %s"), FunctionName, *GetNameSafe(Comp));
	}
}

bool UJumpFlightSubsystem::IsLanding(UObject* Comp) const
{
	if (!Comp) { return false; }
	UFunction* Fn = Comp->FindFunction(TEXT("GetIsSuperheroLandingFunc"));
	if (!Fn) { return false; }
	TArray<uint8> Params;
	Params.SetNumZeroed(Fn->ParmsSize);
	Comp->ProcessEvent(Fn, Params.GetData());
	for (TFieldIterator<FBoolProperty> It(Fn); It; ++It)
	{
		if (It->HasAnyPropertyFlags(CPF_OutParm))
		{
			return It->GetPropertyValue_InContainer(Params.GetData());
		}
	}
	return false;
}

void UJumpFlightSubsystem::RestoreJumpMapping()
{
	if (bMappingRemoved && BoundController.IsValid() && BoundController->PlayerInput)
	{
		BoundController->PlayerInput->AddActionMapping(FInputActionKeyMapping(JumpAction, EKeys::SpaceBar));
		bMappingRemoved = false;
	}
}

void UJumpFlightSubsystem::OnPressed()
{
	ACharacter* Ch = GetCharacter();
	if (!Ch || CVarJumpEnabled.GetValueOnGameThread() == 0) { return; }
	UObject* Comp = GetFlightComponent(Ch);
	if (IsLanding(Comp)) { return; }

	bHeld = true;
	bFlightStarted = false;
	bSwallowRelease = false;
	PressTime = FPlatformTime::Seconds();

	if (IsFlying(Ch))
	{
		CallNoParams(Comp, TEXT("StopFlight"));
		bSwallowRelease = true;
		bHeld = false;
		return;
	}
	Ch->Jump(); // one normal jump
}

void UJumpFlightSubsystem::OnReleased()
{
	bHeld = false;
	if (bSwallowRelease)
	{
		bSwallowRelease = false;
		return;
	}
	if (ACharacter* Ch = GetCharacter())
	{
		Ch->StopJumping();
	}
}

void UJumpFlightSubsystem::Tick(float DeltaTime)
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const bool bEnabled = CVarJumpEnabled.GetValueOnGameThread() != 0;

	if (PC && PC != BoundController.Get() && PC->IsLocalController())
	{
		if (BoundInput && BoundController.IsValid()) { BoundController->PopInputComponent(BoundInput); }
		bMappingRemoved = false;
		BoundInput = NewObject<UInputComponent>(PC, TEXT("JumpFlightInput"));
		BoundInput->Priority = 20;
		BoundInput->bBlockInput = false;
		for (const FKey& Key : { EKeys::SpaceBar, EKeys::Gamepad_FaceButton_Bottom })
		{
			FInputKeyBinding& Down = BoundInput->BindKey(Key, IE_Pressed, this, &UJumpFlightSubsystem::OnPressed);
			Down.bConsumeInput = true;
			FInputKeyBinding& Up = BoundInput->BindKey(Key, IE_Released, this, &UJumpFlightSubsystem::OnReleased);
			Up.bConsumeInput = true;
		}
		PC->PushInputComponent(BoundInput);
		BoundController = PC;
	}

	// Detach the Blueprint's own Space -> Jump mapping so only this subsystem reacts to the key.
	if (PC && PC->PlayerInput)
	{
		if (bEnabled && !bMappingRemoved)
		{
			PC->PlayerInput->RemoveActionMapping(FInputActionKeyMapping(JumpAction, EKeys::SpaceBar));
			bMappingRemoved = true;
		}
		else if (!bEnabled && bMappingRemoved)
		{
			RestoreJumpMapping();
		}
	}

	// Holding the key long enough turns the jump into flight mode.
	if (bHeld && !bFlightStarted && bEnabled)
	{
		if (FPlatformTime::Seconds() - PressTime >= CVarFlightHold.GetValueOnGameThread())
		{
			bFlightStarted = true;
			if (ACharacter* Ch = GetCharacter())
			{
				if (!IsFlying(Ch))
				{
					Ch->StopJumping();
					UObject* Comp = GetFlightComponent(Ch);
					if (!IsLanding(Comp))
					{
						CallNoParams(Comp, TEXT("StartFlight"));
						UE_LOG(LogTemp, Log, TEXT("JumpFlight: hold -> flight"));
					}
				}
			}
		}
	}
}
