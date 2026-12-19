#pragma once

// The session's own helpers its step files share (session.cpp, session_gt3.cpp).

#include "gt4r/sim/ground.h"
#include "sim/exact/car_record.h"

namespace gt4r::sim {

// The road's answer into a wheel's ground record (0x3956F8; session.cpp's fill).
void session_fill_ground(gt3r::sim::exact::Ground& g, bool hit, const GroundHit& h);

} // namespace gt4r::sim
