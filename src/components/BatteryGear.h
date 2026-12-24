#pragma once

class GfxRenderer;

// The settings icon: a gear around the battery percentage. The gear is as complete as the battery is full; what is
// used up is gone clockwise from the top. A bolt under the number shows that it charges.
void drawBatteryGear(const GfxRenderer& r, int centerX, int centerY);
