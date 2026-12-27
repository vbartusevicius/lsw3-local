#include "model_choice.h"

#include <string.h>

namespace inverter {

namespace {

constexpr int ChoiceVersion = 1;

bool isLineOf(const Profile* choice, const char* text)
{
	char buffer[LongestLine];
	Text line(buffer, sizeof(buffer));
	writeChoice(choice, line);
	return line.fits() && !strcmp(buffer, text);
}

}

void writeChoice(const Profile* choice, Text& out)
{
	const char* const start = out.c_str() + out.length();
	out.addFormat("%d %s", ChoiceVersion, choice ? choice->id() : "auto");
	endLine(out, start);
}

bool parseChoice(const char* text, ProfileList profiles, const Profile*& choice)
{
	choice = nullptr;
	for(const Profile* profile : profiles)
		if(isLineOf(profile, text))
			choice = profile;
	return choice || isLineOf(nullptr, text);
}

}
