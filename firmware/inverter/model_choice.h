#pragma once

#include "profile.h"
#include "stored_line.h"

namespace inverter {

// The model the owner fixed, for storing. nullptr means that it is recognised automatically.
void writeChoice(const Profile* choice, Text& out);
// Damaged text and models this firmware does not know give false, and automatic
bool parseChoice(const char* text, ProfileList profiles, const Profile*& choice);

}
