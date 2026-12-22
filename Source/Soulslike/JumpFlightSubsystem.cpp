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
#include "Misc/App.h"
#include "UObject/UnrealType.h"

static TAutoConsoleVariable<int32> CVarJumpEnabled(TEXT("jump.Enabled"), 1,
	TEXT("1 = tap Space jumps, hold Space flies. 0 = original Blueprint behaviour (press in mid-air = flight)."), ECVF_Default);
static TAutoConsoleVariable<float> CVarFlightHold(TEXT("jump.FlightHold"), 0.35f,
	TEXT("Seconds Space must be held to switch to flight mode."), ECVF_Default);

static TAutoConsoleVariable<float> CVarJumpZ(TEXT("jump.ZVelocity"), 420.f,
	TEXT("Jump launch speed of a normal jump (engine default 420)."), ECVF_Default);
static TAutoConsoleVariable<float> CVarGravity(TEXT("jump.Gravity"), 1.f,
	TEXT("Gravity scale on the ground and in a normal jump or fall (engine default 1)."), ECVF_Default);

static TAutoConsoleVariable<float> CVarSprintSpeed(TEXT("sprint.Speed"), 650.f,
	TEXT("Ground sprint speed while Shift is held (walk speed is left as the character has it)."), ECVF_Default);

namespace
{
	const FName JumpAction(TEXT("Jump"));
	const FName SprintAction(TEXT("Sprint"));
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
		BoundController->PlayerInput->AddActionMapping(FInputActionKeyMapping(SprintAction, EKeys::LeftShift));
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

void UJumpFlightSubsystem::SetFlightSprint(ACharacter* Ch, bool bOn) const
{
	UObject* Comp = GetFlightComponent(Ch);
	if (!Comp) { return; }
	if (FBoolProperty* Btn = CastField<FBoolProperty>(Ch->GetClass()->FindPropertyByName(TEXT("IsSprintBtnPressed"))))
	{
		Btn->SetPropertyValue_InContainer(Ch, bOn);
	}
	if (UFunction* Fn = Comp->FindFunction(TEXT("SetSprintEvent")))
	{
		TArray<uint8> Params;
		Params.SetNumZeroed(Fn->ParmsSize);
		for (TFieldIterator<FBoolProperty> It(Fn); It; ++It)
		{
			if (!It->HasAnyPropertyFlags(CPF_OutParm | CPF_ReturnParm))
			{
				It->SetPropertyValue_InContainer(Params.GetData(), bOn);
				break;
			}
		}
		Comp->ProcessEvent(Fn, Params.GetData());
	}
}

void UJumpFlightSubsystem::OnSprintPressed()
{
	ACharacter* Ch = GetCharacter();
	if (!Ch || CVarJumpEnabled.GetValueOnGameThread() == 0) { return; }
	bSprintHeld = true;
	if (IsFlying(Ch))
	{
		bFlightSprint = true;
		SetFlightSprint(Ch, true);
	}
}

void UJumpFlightSubsystem::OnSprintReleased()
{
	bSprintHeld = false;
	if (bFlightSprint)
	{
		bFlightSprint = false;
		if (ACharacter* Ch = GetCharacter()) { SetFlightSprint(Ch, false); }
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
		for (const FKey& Key : { EKeys::LeftShift, EKeys::Gamepad_LeftThumbstick })
		{
			BoundInput->BindKey(Key, IE_Pressed, this, &UJumpFlightSubsystem::OnSprintPressed).bConsumeInput = true;
			BoundInput->BindKey(Key, IE_Released, this, &UJumpFlightSubsystem::OnSprintReleased).bConsumeInput = true;
		}
		bSprintMappingRemoved = false;
		PC->PushInputComponent(BoundInput);
		BoundController = PC;
	}

	// Detach the Blueprint's own Space -> Jump mapping so only this subsystem reacts to the key.
	if (PC && PC->PlayerInput)
	{
		if (bEnabled && !bMappingRemoved)
		{
			PC->PlayerInput->RemoveActionMapping(FInputActionKeyMapping(JumpAction, EKeys::SpaceBar));
			PC->PlayerInput->RemoveActionMapping(FInputActionKeyMapping(SprintAction, EKeys::LeftShift));
			bMappingRemoved = true;
		}
		else if (!bEnabled && bMappingRemoved)
		{
			RestoreJumpMapping();
		}
	}

	// Normal jump feel: engine-default launch speed and gravity, a fixed jump height (holding the key for
	// flight must not stretch the jump), and untouched flight/landing.
	if (bEnabled)
	{
		if (ACharacter* Ch = GetCharacter())
		{
			if (UCharacterMovementComponent* Move = Ch->GetCharacterMovement())
			{
				if (Ch != TunedPawn.Get())
				{
					TunedPawn = Ch;
					UE_LOG(LogTemp, Log, TEXT("JumpFlight: movement was JumpZ %.0f, gravity %.2f, hold %.2f, air control %.2f"),
						Move->JumpZVelocity, Move->GravityScale, Ch->JumpMaxHoldTime, Move->AirControl);
				UE_LOG(LogTemp, Log, TEXT("JumpFlight: ground speed %.0f, accel %.0f, braking %.0f, friction %.1f, brakeFriction %.1f, rotRate %.0f"),
						Move->MaxWalkSpeed, Move->MaxAcceleration, Move->BrakingDecelerationWalking, Move->GroundFriction, Move->BrakingFriction, Move->RotationRate.Yaw);
				}
				Move->JumpZVelocity = CVarJumpZ.GetValueOnGameThread();
				Ch->JumpMaxHoldTime = 0.f;
				Ch->JumpMaxCount = 1;
				// Ground sprint: just a smooth walk speed change (the flight Blueprint is no longer involved).
				if (Move->MovementMode == MOVE_Walking || Move->MovementMode == MOVE_Falling)
				{
					if (BaseWalkSpeed <= 0.f || Ch != TunedPawn.Get()) { BaseWalkSpeed = Move->MaxWalkSpeed; }
					if (bFlightSprint)
					{
						bFlightSprint = false;
						SetFlightSprint(Ch, false); // flight ended while Shift was held
					}
					const float Target = bSprintHeld ? CVarSprintSpeed.GetValueOnGameThread() : BaseWalkSpeed;
					Move->MaxWalkSpeed = FMath::FInterpConstantTo(Move->MaxWalkSpeed, Target, FApp::GetDeltaTime(), 900.f);
				}				if (Move->MovementMode != MOVE_Flying && Move->MovementMode != MOVE_None && !IsLanding(GetFlightComponent(Ch)))
				{
					Move->GravityScale = CVarGravity.GetValueOnGameThread();
				}
			}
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
