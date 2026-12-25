#pragma once

// Spec II's patches that add or change cars, online: every Spec II disc races every other (net/identity.h), and a car that is not
// the same on all the players' discs does not race. The "PSP cars" patch adds 33 and changes two; "LM Restoration" (V2.4) adds
// none and gives 13 other specifications, among them the PSP patch's two, which it makes the same as that patch does.

#include "gt4r/base/types.h"

#include <string_view>

namespace gt4r::net {

// Which Spec II disc a player has, in its record (lobby.h).
enum class SpecIIDisc : u8 { None = 0, Plain = 1, PspCars = 2, LmRestoration = 3, PspLm = 4 }; // (PspLm: both patches' cars)

// The patch's cars: its 33 own, and the two it changes (hsr2_concept_89, slr_mclaren_03).
bool psp_patch_car(std::string_view label);
// The 13 cars LM Restoration changes.
bool lm_patch_car(std::string_view label);
// Which make of the car a disc has: equal numbers build it alike (0: Spec II v1.10's, or none for a car only a patch has).
int car_version(std::string_view label, SpecIIDisc disc);

} // namespace gt4r::net
