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

	/** Writes a numeric Blueprint variable by name. Returns false if it does not exist. */
	inline bool SetNumber(UObject* Object, const TCHAR* VariableName, double Value)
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
		void* Ptr = Prop->ContainerPtrToValuePtr<void>(Object);
		if (Prop->IsFloatingPoint()) { Prop->SetFloatingPointPropertyValue(Ptr, Value); }
		else { Prop->SetIntPropertyValue(Ptr, static_cast<int64>(FMath::RoundToInt(Value))); }
		return true;
	}

	/** Damage one regular punch of the player deals (the Blueprint's "Melee Damage"). */
	inline float GetPlayerMeleeDamage(const UObject* Player)
	{
		double Value = 0.0;
		return (GetNumber(Player, TEXT("Melee Damage"), Value) && Value > 0.0) ? static_cast<float>(Value) : 1.f;
	}
}
