#include "TestDummy.h"

#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/DamageEvents.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "UObject/ConstructorHelpers.h"

static TAutoConsoleVariable<int32> CVarTestDummies(
	TEXT("jc.TestDummies"), 1,
	TEXT("1 = spawn three test dummies in front of the player at the start of play, 0 = none."),
	ECVF_Default);

static FAutoConsoleCommandWithWorld CmdSpawnTestDummy(
	TEXT("SpawnTestDummy"),
	TEXT("Spawns a test dummy in front of the local player."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (World)
		{
			if (UTestDummySubsystem* Sub = World->GetSubsystem<UTestDummySubsystem>())
			{
				Sub->SpawnDummy(500.f, 0.f);
			}
		}
	}));

ATestDummy::ATestDummy()
{
	PrimaryActorTick.bCanEverTick = true;

	GetCapsuleComponent()->InitCapsuleSize(40.f, 90.f);

	static ConstructorHelpers::FObjectFinder<USkeletalMesh> MeshFinder(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple"));
	if (MeshFinder.Succeeded())
	{
		GetMesh()->SetSkeletalMesh(MeshFinder.Object);
	}
	GetMesh()->SetRelativeLocation(FVector(0.f, 0.f, -90.f));
	GetMesh()->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));

	GetCharacterMovement()->GroundFriction = 8.f;
	GetCharacterMovement()->BrakingDecelerationWalking = 2000.f;
	bUseControllerRotationYaw = false;
}

float ATestDummy::TakeDamage(float DamageAmount, const FDamageEvent& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
	const float Dealt = Super::TakeDamage(DamageAmount, DamageEvent, EventInstigator, DamageCauser);
	if (Dealt > 0.f)
	{
		Health -= Dealt;
		const bool bBonus = DamageEvent.DamageTypeClass && DamageEvent.DamageTypeClass->GetName().Contains(TEXT("BlackFlash"));
		const FString Text = FString::Printf(TEXT("%s%.1f"), bBonus ? TEXT("BLACK FLASH +") : TEXT("-"), Dealt);
#if ENABLE_DRAW_DEBUG
		DrawDebugString(GetWorld(), GetActorLocation() + FVector(0, 0, 150.f + FMath::FRandRange(0.f, 40.f)), Text, nullptr,
			bBonus ? FColor::Red : FColor::White, 1.2f, false, bBonus ? 1.8f : 1.2f);
#endif
		if (Health <= 0.f && RefillTimer < 0.f)
		{
			Health = 0.f;
			RefillTimer = 1.5f;
		}
	}
	return Dealt;
}

void ATestDummy::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (RefillTimer >= 0.f)
	{
		RefillTimer -= DeltaSeconds;
		if (RefillTimer < 0.f) { Health = MaxHealth; }
	}
#if ENABLE_DRAW_DEBUG
	const FString Status = (RefillTimer >= 0.f) ? FString(TEXT("K.O.")) : FString::Printf(TEXT("DUMMY  %.1f / %.0f"), Health, MaxHealth);
	DrawDebugString(GetWorld(), GetActorLocation() + FVector(0, 0, 130.f), Status, nullptr,
		(RefillTimer >= 0.f) ? FColor::Orange : FColor::Green, 0.f, false, 1.f);
#endif
}

bool UTestDummySubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld();
}

TStatId UTestDummySubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UTestDummySubsystem, STATGROUP_Tickables);
}

void UTestDummySubsystem::Tick(float DeltaTime)
{
	if (bSpawnedInitial || CVarTestDummies.GetValueOnGameThread() == 0)
	{
		return;
	}
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (PC && PC->GetPawn())
	{
		bSpawnedInitial = true;
		SpawnDummy(550.f, -350.f);
		SpawnDummy(650.f, 0.f);
		SpawnDummy(550.f, 350.f);
	}
}

void UTestDummySubsystem::SpawnDummy(float Distance, float SideOffset)
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APawn* Player = PC ? PC->GetPawn() : nullptr;
	if (!Player)
	{
		return;
	}
	const FVector Fwd = FRotator(0.f, Player->GetActorRotation().Yaw, 0.f).Vector();
	const FVector Right = FRotationMatrix(FRotator(0.f, Player->GetActorRotation().Yaw, 0.f)).GetScaledAxis(EAxis::Y);
	FVector Loc = Player->GetActorLocation() + Fwd * Distance + Right * SideOffset;

	// Drop onto the floor.
	FHitResult Hit;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(TestDummyGround), false, Player);
	if (GetWorld()->LineTraceSingleByChannel(Hit, Loc + FVector(0, 0, 500.f), Loc - FVector(0, 0, 2000.f), ECC_WorldStatic, Params))
	{
		Loc.Z = Hit.ImpactPoint.Z + 95.f;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
	const FRotator FaceBack = (-Fwd).Rotation();
	GetWorld()->SpawnActor<ATestDummy>(ATestDummy::StaticClass(), Loc, FaceBack, SpawnParams);
}
