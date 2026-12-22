#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "JumpFlightSubsystem.generated.h"

class UInputComponent;
class APlayerController;
class ACharacter;

/**
 * Separates jumping from flying on the Space bar (and gamepad bottom face button), without touching
 * any Blueprint:
 *
 *   tap Space                : one normal jump (no mid-air second press, no accidental flight)
 *   hold Space (jump.FlightHold seconds, default 0.35) : switch to flight mode
 *   Space while flying       : land / leave flight mode
 *
 * The Blueprint's own Space handling (jump on the ground, flight on a mid-air press) is detached from the
 * key at runtime, and this subsystem drives the same jump and the same flight component instead.
 *
 * Ground sprint (Left Shift / left stick click) is also taken over: the old flight Blueprint made a ground\n * sprint run forward on its own and lock out side-steps. Now it just raises walk speed smoothly; in flight\n * mode Shift still triggers the original supersonic sprint.\n *\n * Console variables: jump.FlightHold (seconds to hold), jump.ZVelocity (420), jump.Gravity (1), jump.Enabled (0 = original behaviour), sprint.Speed (ground sprint speed, 650)
 */
UCLASS()
class UJumpFlightSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

private:
	void OnPressed();
	void OnReleased();
	void OnSprintPressed();
	void OnSprintReleased();
	void SetFlightSprint(ACharacter* Ch, bool bOn) const;

	ACharacter* GetCharacter() const;
	UObject* GetFlightComponent(ACharacter* Ch) const;
	bool IsFlying(ACharacter* Ch) const;
	bool IsLanding(UObject* Comp) const;
	void CallNoParams(UObject* Comp, const TCHAR* FunctionName) const;
	void RestoreJumpMapping();

	UPROPERTY() TObjectPtr<UInputComponent> BoundInput;
	UPROPERTY() TWeakObjectPtr<APlayerController> BoundController;

	TWeakObjectPtr<ACharacter> TunedPawn;
	bool bSprintHeld = false;
	bool bFlightSprint = false;
	bool bSprintMappingRemoved = false;
	float BaseWalkSpeed = 0.f;
	bool bHeld = false;
	bool bSwallowRelease = false; // the press already did something else (left flight mode)
	bool bFlightStarted = false;
	bool bMappingRemoved = false;
	double PressTime = 0.0;
};
