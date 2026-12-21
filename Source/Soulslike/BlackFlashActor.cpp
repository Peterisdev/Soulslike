#include "BlackFlashActor.h"

#include "Components/PostProcessComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "UObject/ConstructorHelpers.h"

namespace BF
{
	static const FLinearColor Black(0.f, 0.f, 0.f, 1.f);
	static const FLinearColor Red(1.00f, 0.05f, 0.04f, 1.f);
	static const FLinearColor Crimson(0.70f, 0.00f, 0.02f, 1.f);

	static float EaseOut(float X) { X = FMath::Clamp(X, 0.f, 1.f); return 1.f - FMath::Cube(1.f - X); }
}

ABlackFlashActor::ABlackFlashActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> MatFinder(TEXT("/Engine/EngineDebugMaterials/M_SimpleUnlitTranslucent.M_SimpleUnlitTranslucent"));
	CubeMesh = CubeFinder.Object;
	SphereMesh = SphereFinder.Object;
	FxMaterial = MatFinder.Object;

	PostProcess = CreateDefaultSubobject<UPostProcessComponent>(TEXT("PostProcess"));
	PostProcess->SetupAttachment(Root);
	PostProcess->bUnbound = true;
	PostProcess->Priority = 90.f;
	PostProcess->BlendWeight = 0.f;
	FPostProcessSettings& S = PostProcess->Settings;
	S.bOverride_ColorSaturation = true;
	S.bOverride_ColorGain = true;
	S.bOverride_VignetteIntensity = true;
	S.bOverride_SceneFringeIntensity = true;
	S.bOverride_BloomIntensity = true;
	S.ColorSaturation = FVector4(0.55f, 0.35f, 0.35f, 1.f);
	S.ColorGain = FVector4(0.55f, 0.22f, 0.22f, 1.f);
	S.VignetteIntensity = 1.6f;
	S.SceneFringeIntensity = 4.f;
	S.BloomIntensity = 3.f;
}

ABlackFlashActor::FPiece& ABlackFlashActor::AddPiece(EKind Kind, UStaticMesh* Mesh, float Birth, float Life,
	const FLinearColor& Color, float Intensity, float Alpha)
{
	FPiece& P = Pieces.AddDefaulted_GetRef();
	P.Kind = Kind;
	P.Birth = Birth;
	P.Life = Life;
	P.Color = Color;
	P.Intensity = Intensity;
	P.Alpha = Alpha;

	UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
	C->SetStaticMesh(Mesh);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	C->SetCastShadow(false);
	C->SetReceivesDecals(false);
	C->bAffectDynamicIndirectLighting = false;
	C->SetCanEverAffectNavigation(false);
	C->SetVisibility(false);
	C->SetupAttachment(GetRootComponent());
	C->RegisterComponent();

	P.Comp = C;
	P.MID = UMaterialInstanceDynamic::Create(FxMaterial, this);
	C->SetMaterial(0, P.MID);
	return P;
}

void ABlackFlashActor::AddBolt(const FVector& Dir, float Length, float Birth)
{
	using namespace BF;
	const int32 Segs = 7;
	const float Life = FMath::FRandRange(0.28f, 0.42f);
	FVector Prev = Origin;
	// Any two vectors perpendicular to Dir, for the zig-zag.
	const FVector U = FVector::CrossProduct(Dir, FMath::VRand()).GetSafeNormal();
	const FVector V = FVector::CrossProduct(Dir, U);
	for (int32 k = 1; k <= Segs; ++k)
	{
		const float Along = Length * k / Segs;
		const float Jitter = Length * 0.08f * (k < Segs ? 1.f : 0.5f);
		const FVector Next = Origin + Dir * Along + U * FMath::FRandRange(-Jitter, Jitter) + V * FMath::FRandRange(-Jitter, Jitter);
		const float SegBirth = Birth + k * 0.008f;
		// Black outline, then a hot red core on top of it.
		FPiece& Out = AddPiece(EKind::Beam, CubeMesh, SegBirth, Life, Black, 1.f, 0.92f);
		Out.A = Prev; Out.B = Next; Out.Width = 11.f * (1.f - 0.07f * k);
		FPiece& In = AddPiece(EKind::Beam, CubeMesh, SegBirth, Life, Red, 14.f, 1.f);
		In.A = Prev; In.B = Next; In.Width = 3.6f * (1.f - 0.07f * k);
		Prev = Next;
	}
}

void ABlackFlashActor::Begin(const FVector& Location, const FVector& Direction)
{
	using namespace BF;
	if (!CubeMesh || !SphereMesh || !FxMaterial)
	{
		Destroy();
		return;
	}
	Origin = Location;
	const FVector Fwd = Direction.GetSafeNormal();

	// Distortion core + red shell.
	AddPiece(EKind::Core, SphereMesh, 0.f, 0.55f, Black, 1.f, 0.9f);
	AddPiece(EKind::Shell, SphereMesh, 0.f, 0.30f, Red, 7.f, 0.4f);

	// Lightning: most of it bursts along the punch, the rest radiates freely.
	for (int32 i = 0; i < 14; ++i)
	{
		FVector Dir = FMath::VRand();
		if (i < 6) { Dir = (Fwd + Dir * 0.55f).GetSafeNormal(); }
		AddBolt(Dir, FMath::FRandRange(220.f, 520.f), FMath::FRandRange(0.f, 0.05f));
	}

	// Black and crimson sparks.
	for (int32 i = 0; i < 34; ++i)
	{
		FPiece& S = AddPiece(EKind::Spark, CubeMesh, FMath::FRandRange(0.f, 0.04f), FMath::FRandRange(0.45f, 0.8f),
			(i % 2) ? Black : Crimson, (i % 2) ? 1.f : 9.f, 1.f);
		S.A = Origin;
		S.Vel = FMath::VRand() * FMath::FRandRange(400.f, 1500.f) + Fwd * 400.f;
		S.B = FVector(FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f));
		S.Spin = FVector(FMath::FRandRange(-900.f, 900.f), FMath::FRandRange(-900.f, 900.f), FMath::FRandRange(-900.f, 900.f));
		S.Width = FMath::FRandRange(6.f, 16.f);
	}

	// Brief hit-stop, unless time is already being manipulated (e.g. Judgement Cut).
	if (FMath::IsNearlyEqual(UGameplayStatics::GetGlobalTimeDilation(this), 1.f, 0.001f))
	{
		SavedDilation = 1.f;
		bHitStopActive = true;
		UGameplayStatics::SetGlobalTimeDilation(this, HitStopDilation);
	}

	SetActorTickEnabled(true);
}

void ABlackFlashActor::RestoreTime()
{
	if (bHitStopActive)
	{
		bHitStopActive = false;
		if (UWorld* World = GetWorld())
		{
			if (!World->bIsTearingDown)
			{
				UGameplayStatics::SetGlobalTimeDilation(World, SavedDilation);
			}
		}
	}
}

void ABlackFlashActor::UpdatePiece(FPiece& P, float Real)
{
	using namespace BF;
	const float T = Time - P.Birth;
	if (T < 0.f)
	{
		return;
	}
	const float K = FMath::Clamp(T / P.Life, 0.f, 1.f);
	if (K >= 1.f)
	{
		if (P.bShown) { P.Comp->SetVisibility(false); P.bShown = false; }
		return;
	}
	if (!P.bShown)
	{
		P.bShown = true;
		P.Comp->SetVisibility(true);
	}

	float Alpha = P.Alpha;
	float Intensity = P.Intensity;

	switch (P.Kind)
	{
	case EKind::Core:
	{
		// Punches out fast, holds, then collapses.
		const float D = 300.f * EaseOut(T / 0.10f) * (1.f - 0.5f * FMath::Square(K));
		P.Comp->SetWorldLocationAndRotation(Origin, FQuat::Identity);
		P.Comp->SetWorldScale3D(FVector(D / 100.f));
		Alpha *= (K < 0.4f) ? 1.f : 1.f - (K - 0.4f) / 0.6f;
		break;
	}
	case EKind::Shell:
	{
		const float D = FMath::Lerp(150.f, 520.f, EaseOut(K));
		P.Comp->SetWorldLocationAndRotation(Origin, FQuat::Identity);
		P.Comp->SetWorldScale3D(FVector(D / 100.f));
		Alpha *= 1.f - K;
		break;
	}
	case EKind::Beam:
	{
		const FVector Axis = P.B - P.A;
		const float Len = Axis.Size();
		const float Grow = EaseOut(T / 0.03f);
		const float Flicker = 0.75f + 0.25f * FMath::Sin(Time * 95.f + P.Birth * 400.f);
		P.Comp->SetWorldLocationAndRotation((P.A + P.B) * 0.5f, Axis.Rotation());
		P.Comp->SetWorldScale3D(FVector(FMath::Max(Len * Grow, 1.f) / 100.f, P.Width / 100.f, P.Width / 100.f));
		Alpha *= (K < 0.5f) ? 1.f : 1.f - (K - 0.5f) / 0.5f;
		Intensity *= Flicker;
		break;
	}
	case EKind::Spark:
	{
		P.Vel *= FMath::Max(0.f, 1.f - 2.f * Real);
		P.Vel.Z -= 500.f * Real;
		P.A += P.Vel * Real;
		P.B += P.Spin * Real;
		P.Comp->SetWorldLocationAndRotation(P.A, FRotator(P.B.X, P.B.Y, P.B.Z));
		P.Comp->SetWorldScale3D(FVector(P.Width / 100.f, P.Width / 400.f, P.Width / 400.f) * 3.f * (1.f - 0.6f * K));
		Alpha *= 1.f - K * K;
		break;
	}
	}

	P.MID->SetVectorParameterValue(TEXT("Color"),
		FLinearColor(P.Color.R * Intensity, P.Color.G * Intensity, P.Color.B * Intensity, Alpha));
}

void ABlackFlashActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	const float Real = FMath::Min(static_cast<float>(FApp::GetDeltaTime()), 0.1f);
	Time += Real;

	if (bHitStopActive && Time >= HitStopDuration)
	{
		RestoreTime();
	}

	for (FPiece& P : Pieces)
	{
		UpdatePiece(P, Real);
	}

	// Dark red screen punch that decays quickly.
	PostProcess->BlendWeight = FMath::Exp(-Time * 6.f);

	if (Time >= TotalDuration)
	{
		Destroy();
	}
}

void ABlackFlashActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	RestoreTime(); // never leave time slowed if removed mid-hit-stop
	Super::EndPlay(EndPlayReason);
}
