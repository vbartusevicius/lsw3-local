#include "model_choice.h"

#include <string.h>

namespace inverter {

namespace {

constexpr int ChoiceVersion = 1;

void writeLine(const char* id, Text& out)
{
	const char* const start = out.c_str() + out.length();
	out.addFormat("%d %s", ChoiceVersion, id);
	endLine(out, start);
}

bool isLineOf(const char* id, const char* text)
{
	char buffer[LongestLine];
	Text line(buffer, sizeof(buffer));
	writeLine(id, line);
	return line.fits() && !strcmp(buffer, text);
}

constexpr const char* Automatic = "auto";

}

void writeChoice(const Profile* choice, Text& out)
{
	writeLine(choice ? choice->id() : Automatic, out);
}

bool parseChoice(const char* text, ProfileList profiles, const Profile*& choice)
{
	choice = nullptr;
	for(const Profile* profile : profiles)
		if(!choice && (isLineOf(profile->id(), text) || isLineOf(profile->definition()->id, text)))	// see findProfile()
			choice = profile;
	return choice || isLineOf(Automatic, text);
}

}
