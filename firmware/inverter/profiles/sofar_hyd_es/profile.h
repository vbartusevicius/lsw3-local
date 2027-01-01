#pragma once

#include "../../profile.h"

namespace inverter {

// Sofar HYD-ES, from before G3. Untested: built from published register lists.
// ME3000SP is close, but its battery voltage has another scale and its serial numbers are not known for certain, so its
// owner has to choose "sofar-hybrid".
class SofarHydEs final : public Profile
{
public:
	constexpr SofarHydEs() {}

	const char* id() const override { return "sofar-hyd-es"; }
	const char* name() const override { return "Sofar HYD-ES (untested)"; }
	Span<RegisterRange> fingerprint() const override;
	bool recognise(const RegisterStore& registers, Identity& identity) const override;
	const Definition* definition() const override { return findDefinition("sofar-hybrid-v2"); }
	Span<Block> blocks() const override { return {}; }
	Span<Sensor> sensors() const override { return {}; }
	void readStatus(const RegisterStore&, Status&) const override {}
};

}
