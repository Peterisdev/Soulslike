#pragma once

#include "CoreMinimal.h"
#include "UObject/UnrealType.h"

namespace SoulslikeUtil
{
	/**
	 * Reads a numeric Blueprint variable by name (e.g. "Current HP"), so C++ can use values owned by
	 * the Blueprint character without editing it. Returns false if the variable does not exist.
	 */
	inline bool GetNumber(const UObject* Object, const TCHAR* VariableName, double& OutValue)
	{
		if (!Object)
		{
			return false;
		}
		const FNumericProperty* Prop = CastField<FNumericProperty>(Object->GetClass()->FindPropertyByName(FName(VariableName)));
		if (!Prop)
		{
			return false;
		}
		const void* Ptr = Prop->ContainerPtrToValuePtr<void>(Object);
		OutValue = Prop->IsFloatingPoint() ? Prop->GetFloatingPointPropertyValue(Ptr) : static_cast<double>(Prop->GetSignedIntPropertyValue(Ptr));
		return true;
	}

	/** Damage one regular punch of the player deals (the Blueprint's "Melee Damage"). */
	inline float GetPlayerMeleeDamage(const UObject* Player)
	{
		double Value = 0.0;
		return (GetNumber(Player, TEXT("Melee Damage"), Value) && Value > 0.0) ? static_cast<float>(Value) : 1.f;
	}
}
