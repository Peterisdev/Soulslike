#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "FistBarrageSubsystem.generated.h"

class AFistBarrageActor;
class UInputComponent;

/**
 * Adds the Fist Barrage ability to whatever pawn the local player controls,
 * without touching any Blueprint. Input: V (keyboard) or Y / Triangle (gamepad),
 * or the console command "FistBarrage".
 *
 * Disable entirely with the console variable  fb.Enabled 0
 * (or  fb.Enabled=0  under [SystemSettings] in Config/DefaultEngine.ini).
 */
UCLASS()
class UFistBarrageSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** Starts the cut on the local player's pawn, if allowed. */
	void Trigger();

private:
	UPROPERTY() TObjectPtr<UInputComponent> BoundInput;
	UPROPERTY() TWeakObjectPtr<APlayerController> BoundController;
	UPROPERTY() TWeakObjectPtr<AFistBarrageActor> Active;
};
