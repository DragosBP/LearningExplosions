#pragma once

#include "CoreMinimal.h"
#include "ComponentVisualizer.h"

/**
 * Editor viewport preview for a selected ExplosionEpicenter: draws the charge AXIS arrow (from the
 * profile's directional geometry) and a fireball-size ring. Static (edit-time) preview computed from
 * the epicenter's Profile -- there is no live SimTime in the editor.
 */
class FExplosionEpicenterVisualizer : public FComponentVisualizer
{
public:
	virtual void DrawVisualization(const UActorComponent* Component, const FSceneView* View,
		FPrimitiveDrawInterface* PDI) override;
};
