#include "profile.h"

#include <string.h>

#include "detector.h"
#include "profiles/deye/profile.h"
#include "profiles/listed.h"
#include "profiles/sofar_g3/profile.h"
#include "profiles/sofar_hyd_es/profile.h"

namespace inverter {

namespace {

const SofarG3 sofarG3;
const SofarHydEs sofarHydEs;

// Every supported inverter, the recognisable ones first
class Catalogue
{
public:
	Catalogue()
	{
		add(sofarG3);
		add(sofarHydEs);
		for(const Profile& profile : deyeProfiles())
			add(profile);
		detectable = count;
		for(const Definition& definition : allDefinitions())
		{
			if(listedCount == MaxListed || findProfile(all(), definition.id))	// a better profile has this table
				continue;
			listed[listedCount].use(definition);
			add(listed[listedCount++]);
		}
	}

	ProfileList all() const { return { profiles, count }; }
	ProfileList recognisable() const { return { profiles, detectable }; }

private:
	static constexpr size_t MaxListed = 48;

	void add(const Profile& profile) { profiles[count++] = &profile; }

	Listed listed[MaxListed];
	size_t listedCount = 0;
	const Profile* profiles[MaxListed + Detector::MaxProfiles] = {};
	size_t count = 0;
	size_t detectable = 0;
};

const Catalogue& catalogue()
{
	static const Catalogue instance;
	return instance;
}

}

ProfileList detectableProfiles() { return catalogue().recognisable(); }
ProfileList allProfiles() { return catalogue().all(); }

const Definition* findDefinition(const char* id)
{
	for(const Definition& definition : allDefinitions())
		if(!strcmp(definition.id, id))
			return &definition;
	return nullptr;
}

const Profile* findProfile(ProfileList profiles, const char* id)
{
	for(const Profile* profile : profiles)
		if(!strcmp(profile->id(), id))
			return profile;
	// Once the bare table could be chosen, too, and its name may still be stored
	for(const Profile* profile : profiles)
		if(!strcmp(profile->definition()->id, id))
			return profile;
	return nullptr;
}

bool readSensor(const Sensor& sensor, const RegisterStore& registers, int32_t& value)
{
	if(!sensor.decode(registers, sensor.source, value))
		return false;
	value *= sensor.factor;
	return true;
}

}
