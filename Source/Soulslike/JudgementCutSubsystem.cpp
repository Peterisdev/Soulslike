#include "JudgementCutSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Components/InputComponent.h"
#include "JudgementCutActor.h"

static TAutoConsoleVariable<int32> CVarJCEnabled(
	TEXT("jc.Enabled"), 1,
	TEXT("1 = Judgement Cut ability available (V / gamepad Y), 0 = fully disabled (original behaviour)."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarJCCooldown(
	TEXT("jc.Cooldown"), 8.f,
	TEXT("Seconds before the Judgement Cut can be used again."),
	ECVF_Default);

static FAutoConsoleCommandWithWorld CmdJudgementCut(
	TEXT("JudgementCut"),
	TEXT("Performs Vergil's Judgement Cut from the local player's pawn."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (World)
		{
			if (UJudgementCutSubsystem* Sub = World->GetSubsystem<UJudgementCutSubsystem>())
			{
				Sub->Trigger();
			}
		}
	}));

bool UJudgementCutSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->IsGameWorld());
}

TStatId UJudgementCutSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UJudgementCutSubsystem, STATGROUP_Tickables);
}

void UJudgementCutSubsystem::Tick(float DeltaTime)
{
	// (Re)bind input whenever the local player controller changes.
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (PC && PC != BoundController.Get() && PC->IsLocalController())
	{
		if (BoundInput && BoundController.IsValid())
		{
			BoundController->PopInputComponent(BoundInput);
		}
		BoundInput = NewObject<UInputComponent>(PC, TEXT("JudgementCutInput"));
		BoundInput->Priority = 10;
		BoundInput->bBlockInput = false;
		BoundInput->BindKey(EKeys::V, IE_Pressed, this, &UJudgementCutSubsystem::Trigger);
		BoundInput->BindKey(EKeys::Gamepad_FaceButton_Top, IE_Pressed, this, &UJudgementCutSubsystem::Trigger);
		PC->PushInputComponent(BoundInput);
		BoundController = PC;
	}
}

void UJudgementCutSubsystem::Trigger()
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

	const double Now = GetWorld()->GetRealTimeSeconds();
	if (Now < ReadyAt)
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(918, 1.f, FColor::Silver, FString::Printf(TEXT("Judgement Cut ready in %.1fs"), ReadyAt - Now));
		}
		return;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AJudgementCutActor* Cut = GetWorld()->SpawnActor<AJudgementCutActor>(AJudgementCutActor::StaticClass(), FTransform::Identity, Params);
	if (Cut)
	{
		Active = Cut;
		ReadyAt = Now + CVarJCCooldown.GetValueOnGameThread();
		Cut->Begin(Pawn);
	}
}
