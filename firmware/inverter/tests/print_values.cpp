// Prints every value of every definition for registers given on standard input. For tests/compare_definitions.py.
#include "../field_value.h"

#include <stdio.h>
#include <string.h>

using namespace inverter;

int main()
{
	char id[64];
	int count;
	while(scanf("%63s %d", id, &count) == 2)
	{
		static SizedRegisterStore<1500, 1500> store;
		store.clear();
		for(int i = 0; i < count; i++)
		{
			unsigned function, address, value;
			if(scanf("%u %u %u", &function, &address, &value) != 3)
				return 1;
			const uint16_t word = static_cast<uint16_t>(value);
			store.save({ static_cast<FunctionCode>(function), static_cast<uint16_t>(address), 1 }, &word);
		}
		const Definition* definition = findDefinition(id);
		printf("= %s\n", id);
		for(size_t i = 0; definition && i < definition->fields.size(); i++)
		{
			char buffer[256];
			Text text(buffer, sizeof(buffer));
			const bool known = writeField(*definition, i, store, text);
			printf("%s\t%d\t%s\n", definition->fields[i].name, static_cast<int>(kindOf(definition->fields[i]).format), known ? buffer : "<unknown>");
		}
	}
	return 0;
}
