#include "Combat/Project_JCombatNodeEffects.h"
#include "Combat/Project_JGameplayAbility_Melee.h"
#include "Combat/Project_JAttackDefinition.h"
#include "Project_JAbilitySystemComponent.h"
#include "Project_JAttributeSet.h"
#include "Engine/World.h"
#include "NativeGameplayTags.h"

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_GuardConfirmed, "State.Combat.GuardConfirmed");

UProject_JCombatNodeTimer::UProject_JCombatNodeTimer()
{
	DurationPolicy = EGameplayEffectDurationType::HasDuration;
	DurationMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(1.f));
}

UProject_JCombatNodeDamage::UProject_JCombatNodeDamage()
{
	DurationPolicy = EGameplayEffectDurationType::Instant;
	auto& Mod = Modifiers.AddDefaulted_GetRef();
	Mod.Attribute = UProject_JAttributeSet::GetHealthAttribute();
	Mod.ModifierOp = EGameplayModOp::Additive;
	FSetByCallerFloat Param;
	Param.DataTag = FGameplayTag::RequestGameplayTag(TEXT("Data.Combat.HealthDelta"));
	Mod.ModifierMagnitude = FGameplayEffectModifierMagnitude(Param);
}

namespace
{
FActiveGameplayEffectHandle GrantFor(UAbilitySystemComponent& ASC, const FGameplayTagContainer& Tags, float Seconds)
{
	if (Tags.IsEmpty() || !FMath::IsFinite(Seconds) || Seconds <= 0.f) return {};
	auto Spec = ASC.MakeOutgoingSpec(UProject_JCombatNodeTimer::StaticClass(), 1.f, ASC.MakeEffectContext());
	if (!Spec.IsValid()) return {};
	Spec.Data->DynamicGrantedTags.AppendTags(Tags);
	Spec.Data->SetDuration(FMath::Min(Seconds,120.f),true);
	return ASC.ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
}
}

void UProject_JGameplayAbility_Melee::ReleaseNodeDefense()
{
	auto* ASC = DefenseOwner.Get();
	DefenseOwner.Reset();
	GuardUntil = 0.;
	const auto Previous = DefenseHandle;
	DefenseHandle.Invalidate();
	if (!ASC) return;
	if (ASC->InterceptHealthHit.IsBoundToObject(this)) ASC->InterceptHealthHit.Unbind();
	if (Previous.IsValid()) ASC->RemoveActiveGameplayEffect(Previous);
}

bool UProject_JGameplayAbility_Melee::InterceptFrontalHit(const AActor* Source)
{
	auto* ASC = DefenseOwner.Get();
	const auto* Avatar = ASC ? ASC->GetAvatarActor() : nullptr;
	if (!ASC || !IsActive() || bEndingAttack || !IsValid(Avatar) || !IsValid(Source) || Source == Avatar ||
		Avatar != GetAvatarActorFromActorInfo() || GuardUntil <= Avatar->GetWorld()->GetTimeSeconds() ||
		FVector::DotProduct(Avatar->GetActorForwardVector(),(Source->GetActorLocation()-Avatar->GetActorLocation()).GetSafeNormal2D()) < .5)
		return false;
	GuardUntil = 0.;
	const auto Token = GrantFor(*ASC,FGameplayTagContainer(TAG_GuardConfirmed),1.5f);
	if (DefenseOwner.Get() == ASC) DefenseHandle = Token;
	else if (Token.IsValid()) ASC->RemoveActiveGameplayEffect(Token);
	return true;
}

void UProject_JGameplayAbility_Melee::CommitNodeEffects(const UProject_JAttackDefinition& Attack)
{
	auto* ASC = Cast<UProject_JAbilitySystemComponent>(GetAbilitySystemComponentFromActorInfo());
	if (!ASC || !ASC->IsOwnerActorAuthoritative()) return;
	if (!Attack.NodeCooldownEffect && Attack.SharedCooldownSeconds > 0.f)
		GrantFor(*ASC, Attack.CooldownBlockedTags, Attack.SharedCooldownSeconds);
	if (!IsActive() || bEndingAttack) return;
	if (Attack.FrontalGuardSeconds > 0.f)
	{
		DefenseOwner = ASC;
		GuardUntil = ASC->GetWorld()->GetTimeSeconds() + FMath::Min(1.f, Attack.FrontalGuardSeconds);
		ASC->InterceptHealthHit.BindUObject(this, &ThisClass::InterceptFrontalHit);
	}
	else if (Attack.ResolveHealthFraction > 0.f && Attack.ResolveHealthFraction <= .25f)
	{
		const auto Health = UProject_JAttributeSet::GetHealthAttribute();
		const float Cost = ASC->GetNumericAttribute(UProject_JAttributeSet::GetMaxHealthAttribute()) * Attack.ResolveHealthFraction;
		if (!(Cost > 0.f && ASC->GetNumericAttribute(Health) > Cost && ASC->GetNumericAttributeBase(Health) > Cost)) return;
		ASC->ApplyModToAttribute(Health,EGameplayModOp::Additive,-Cost);
		if (!IsActive() || bEndingAttack) return;
		DefenseOwner = ASC;
		const auto Token = GrantFor(*ASC, FGameplayTagContainer(FGameplayTag::RequestGameplayTag(TEXT("State.Combat.Resolve"))),10.f);
		if (DefenseOwner.Get() == ASC) DefenseHandle = Token;
		else if (Token.IsValid()) ASC->RemoveActiveGameplayEffect(Token);
	}
}
