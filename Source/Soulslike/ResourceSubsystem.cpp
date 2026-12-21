#include "ResourceSubsystem.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<float> CVarGainScale(
	TEXT("res.GainScale"), 1.f,
	TEXT("Multiplier on all skill energy gained from landing hits."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarJCCost(
	TEXT("res.JudgementCutCost"), 50.f,
	TEXT("Skill energy (of 100) the Judgement Cut spends. 25 = one segment."),
	ECVF_Default);

static FAutoConsoleCommandWithWorldAndArgs CmdAddEnergy(
	TEXT("AddEnergy"),
	TEXT("AddEnergy <amount>: gives the player skill energy (testing)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (World)
		{
			if (UResourceSubsystem* Res = World->GetSubsystem<UResourceSubsystem>())
			{
				Res->AddEnergy(Args.Num() > 0 ? FCString::Atof(*Args[0]) : 100.f);
			}
		}
	}));

bool UResourceSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld();
}

TStatId UResourceSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UResourceSubsystem, STATGROUP_Tickables);
}

void UResourceSubsystem::Tick(float DeltaTime)
{
	// A new body (respawn) starts with an empty gauge.
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (Pawn && Pawn != Owner.Get())
	{
		Owner = Pawn;
		Energy = 0.f;
	}
}

float UResourceSubsystem::GetJudgementCutCost() const
{
	return FMath::Clamp(CVarJCCost.GetValueOnGameThread(), 0.f, MaxEnergy);
}

void UResourceSubsystem::AddEnergy(float Amount)
{
	Energy = FMath::Clamp(Energy + Amount * CVarGainScale.GetValueOnGameThread(), 0.f, MaxEnergy);
}

bool UResourceSubsystem::TryConsume(float Cost)
{
	if (Energy + KINDA_SMALL_NUMBER < Cost)
	{
		return false;
	}
	Energy = FMath::Max(0.f, Energy - Cost);
	return true;
}
