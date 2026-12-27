#pragma once

#include "../profile.h"

namespace inverter {

// An inverter known only from the generated tables. There is no reliable way to recognise it, so the owner has to choose
// it by name.
class Listed final : public Profile
{
public:
	void use(const Definition& definition) { table = &definition; }

	const char* id() const override { return table->id; }
	const char* name() const override { return table->name; }
	Span<RegisterRange> fingerprint() const override { return {}; }
	bool recognise(const RegisterStore&, Identity&) const override { return false; }
	const Definition* definition() const override { return table; }
	Span<Block> blocks() const override { return {}; }
	Span<Sensor> sensors() const override { return {}; }
	void readStatus(const RegisterStore&, Status&) const override {}

private:
	const Definition* table = nullptr;
};

}
