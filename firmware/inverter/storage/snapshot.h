#pragma once

#include "../register_store.h"

namespace inverter {

class Profile;

// Everything that is known of the inverter at one moment, as it came from the inverter. Whatever is published today or in a
// later version can be calculated from it again.

// Returns the length, 0 when it does not fit. `body` must be aligned for 16-bit numbers.
size_t packSnapshot(const Profile& profile, const RegisterStore& registers, void* body, size_t capacity);
// nullptr when it is damaged, or of a model this firmware does not know
const Profile* unpackSnapshot(const void* body, size_t length, RegisterStore& registers);

}
