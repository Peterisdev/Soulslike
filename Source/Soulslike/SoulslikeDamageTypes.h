#pragma once

#include "CoreMinimal.h"
#include "GameFramework/DamageType.h"
#include "SoulslikeDamageTypes.generated.h"

/** Damage dealt by the Fist Barrage. Never triggers Black Flash. */
UCLASS()
class UFistBarrageDamageType : public UDamageType
{
	GENERATED_BODY()
};

/** The extra damage dealt by a Black Flash. Never triggers another Black Flash. */
UCLASS()
class UBlackFlashDamageType : public UDamageType
{
	GENERATED_BODY()
};
