#include "control.h"
#include "profile.h"

#include "../../control/control_entities.h"

namespace inverter {

namespace {

#define WATTS ",\"mode\":\"box\",\"unit_of_meas\":\"W\""
#define WORD(member, number) "{{value_json." member ".split(' ')[" number "] if value_json." member " is defined else None}}"
#define RULE(kind, name, slot, number) { "sensor", kind "_rule_" number, name ", rule " number, kind, "{{value_json." kind "[" slot "]}}", "", true, RulesTopic }
#define OPTIONS(list) ",\"ops\":[" list "]"

constexpr ControlEntity Entities[] = {
	{ "select", "storage_mode", "Change storage mode", "storage_mode", nullptr,
		OPTIONS("\"self_use\",\"time_of_use\",\"timing\",\"passive\",\"peak_shaving\",\"export_first\"") },
	{ "sensor", "passive_timeout_s", "Passive timeout", "passive_timeout_s", nullptr, ",\"unit_of_meas\":\"s\"" },
	{ "switch", "export_limit_on", "Limit grid export", "export_limit_on",
		"{{('on' if value_json.export_limit_on else 'off') if value_json.export_limit_on is defined else None}}", ",\"pl_on\":\"on\",\"pl_off\":\"off\"" },
	{ "number", "export_limit", "Grid export limit", "export_limit", "{{value_json.export_limit|default(None)}}", ",\"min\":0,\"max\":20000,\"step\":100" WATTS },
	{ "number", "peak_shaving_buy", "Most bought (peak shaving)", "peak_shaving", WORD("peak_shaving", "0"), ",\"min\":100,\"max\":50000,\"step\":1" WATTS },
	{ "number", "peak_shaving_sell", "Most sold (peak shaving)", "peak_shaving", WORD("peak_shaving", "1"), ",\"min\":100,\"max\":50000,\"step\":1" WATTS },
	{ "select", "timing_slot", "Timing, rule shown", "timing", WORD("timing", "0"), OPTIONS("\"0\",\"1\",\"2\",\"3\""), true },
	{ "text", "timing", "Timing, rule", "timing", nullptr, "", true },
	{ "select", "time_of_use_slot", "Time of use, rule shown", "time_of_use", WORD("time_of_use", "0"), OPTIONS("\"0\",\"1\",\"2\",\"3\",\"4\",\"5\",\"6\",\"7\""), true },
	{ "text", "time_of_use", "Time of use, rule", "time_of_use", nullptr, "", true },
	RULE("timing", "Timing", "0", "1"), RULE("timing", "Timing", "1", "2"), RULE("timing", "Timing", "2", "3"), RULE("timing", "Timing", "3", "4"),
	RULE("time_of_use", "Time of use", "0", "1"), RULE("time_of_use", "Time of use", "1", "2"), RULE("time_of_use", "Time of use", "2", "3"),
	RULE("time_of_use", "Time of use", "3", "4"), RULE("time_of_use", "Time of use", "4", "5"), RULE("time_of_use", "Time of use", "5", "6"),
	RULE("time_of_use", "Time of use", "6", "7"), RULE("time_of_use", "Time of use", "7", "8"),
};
static_assert(SofarG3Write::MostWatts == 20000 && SofarG3Write::ExportLimitStep == 100 && PeakShaving::LeastWatts == 100 && PeakShaving::MostWatts == 50000
	&& TimingRule::Slots == 4 && TimeOfUseRule::Slots == 8, "the announcements have these as text");

#undef WATTS
#undef WORD
#undef RULE
#undef OPTIONS

}

Span<ControlEntity> SofarG3::controlEntities() const { return Entities; }

}
