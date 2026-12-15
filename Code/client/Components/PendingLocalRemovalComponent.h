#pragma once

#ifndef TP_INTERNAL_COMPONENTS_GUARD
#error Include Components.h instead
#endif

#include <cstdint>

// v3.2.6: ownership grace window for transient NiNode flickers on LOCALLY owned actors.
// ActorRemovedEvent also fires for 1-frame NiNode drops (armor equip, facegen rebuild, cell-seam
// crossing); cancelling ownership on that flicker produced the assign->cancel->relinquish loops in
// the 04.12.2026 log (received local actor -> CancelServerAssignment 28-800 ms later, DC59A x4,
// DC59E claim->relinquish in 14 ms). The entity keeps its LocalComponent while marked;
// CharacterService re-checks on the next ActorRemovedEvent and on every OnUpdate tick:
// NiNode back -> mark cleared, ownership survives; DeadlineMs reached -> real cancellation.
struct PendingLocalRemovalComponent
{
    // Steady-clock deadline for the grace window. 0 = expired: the next evaluation must perform
    // the real CancelServerAssignment instead of waiting again.
    uint64_t DeadlineMs{0};
};
