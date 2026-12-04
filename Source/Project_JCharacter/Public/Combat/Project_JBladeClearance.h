#pragma once
#include "CoreMinimal.h"

namespace ProjectJBladeClearance
{
	inline TConstArrayView<FName> Sockets()
	{
		static const FName Names[] = { TEXT("ArcFloorStart"), TEXT("ArcFloorMiddle"), TEXT("ArcFloorEnd") };
		return MakeArrayView(Names);
	}
}
