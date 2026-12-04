#include "Combat/Project_JGameplayEffect_TwinCut.h"
#include "Project_JAttributeSet.h"

UProject_JGameplayEffect_TwinCut::UProject_JGameplayEffect_TwinCut()
{
	DurationPolicy = EGameplayEffectDurationType::Instant;
	auto& Damage = Modifiers.AddDefaulted_GetRef();
	Damage.Attribute = UProject_JAttributeSet::GetHealthAttribute();
	Damage.ModifierOp = EGameplayModOp::Additive;
	Damage.ModifierMagnitude = FScalableFloat(-2.5f);
}
