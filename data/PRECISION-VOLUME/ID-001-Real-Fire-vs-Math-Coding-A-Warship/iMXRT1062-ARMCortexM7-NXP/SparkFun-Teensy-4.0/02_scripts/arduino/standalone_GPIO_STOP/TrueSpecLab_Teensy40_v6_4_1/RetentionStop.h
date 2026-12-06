#pragma once

namespace RetentionStop {
// Internal low-level driver. The caller must handle clock transitions and
// peripheral quiescence. Returns 2 only for the verified pin-2 falling edge.
int enter();
}
