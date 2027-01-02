#include "field_value.h"

#include "decode.h"

#include <math.h>

namespace inverter {

namespace {

// Set by tools/gen_definitions.py, in FieldKind::flags: all its registers are 0xFFFF in an inverter that does not have it
constexpr uint8_t MayBeMissing = 4;
// The points of a curve, after the field that switches it on
constexpr uint8_t PartOfPrevious = 8;
// In TermRule::flags: a power of a small inverter whose two words are read one after the other, see joinPower()
constexpr uint8_t ReadApart = 8;
// And above the flags of a TermRule: the solar input whose part this is, or 0
uint8_t solarInputOf(const Term& term) { return ruleOf(term).flags >> 4; }

// Up to four registers of one term
struct Words
{
	uint16_t word[8];
	uint8_t count;
};

const Term& termOf(const Definition& definition, size_t index, uint8_t number)
{
	return definitionTables().terms[definition.terms[index] + number];
}

uint8_t termsOf(const Definition& definition, size_t index)
{
	return definition.terms[index] == Definition::Missing ? 0 : kindOf(definition.fields[index]).termCount;
}

Register registerOf(const Field& field, const Term& term, uint8_t number)
{
	return { kindOf(field).function, definitionTables().registers[term.registers + number] };
}

bool combine(const Field& field, const Term& term, const RegisterStore& registers, uint64_t& value)
{
	value = 0;
	for(uint8_t i = 0; i < term.count; i++)
	{
		uint16_t word;
		if(!registers.get(registerOf(field, term, i), word))
			return false;
		if(i < 4)
			value |= static_cast<uint64_t>(word) << (16 * i);
	}
	return term.count > 0;
}

double withSign(uint64_t raw, const Term& term)
{
	const unsigned bits = 16u * (term.count < 4 ? term.count : 4u);
	const uint64_t half = (1ull << (bits - 1)) - 1;
	if(!(ruleOf(term).flags & TermRule::Signed) || raw <= half)
		return static_cast<double>(raw);
	if(ruleOf(term).flags & TermRule::Magnitude)
		return -static_cast<double>(raw & half);
	return -static_cast<double>((half * 2 + 1) - raw) - 1;
}

bool within(uint16_t limits, double value)
{
	const Limits& limit = definitionTables().limits[limits];
	return !(value < limit.low) && !(value > limit.high);	// comparisons with "no limit" are false
}

bool readTerm(const Field& field, const Term& term, const RegisterStore& registers, double& value)
{
	uint64_t raw;
	value = 0;
	if(!term.count)		// this variant does not have the part
		return true;
	if(!combine(field, term, registers, raw))
		return false;
	value = ruleOf(term).flags & ReadApart ? joinPower(static_cast<uint16_t>(raw >> 16), static_cast<uint16_t>(raw)) : withSign(raw, term);
	if(!within(ruleOf(term).range, value))
		return false;
	if(!(ruleOf(term).flags & TermRule::Signed) && ruleOf(term).mask != 0xFFFF)
		value = static_cast<double>(raw & ruleOf(term).mask);
	if(ruleOf(term).flags & TermRule::Bit)
		value = value != 0;
	value = (value - ruleOf(term).offset) * definitionTables().scales[ruleOf(term).scale];
	if(ruleOf(term).divide > 1)
		value = floor(value / ruleOf(term).divide);
	return true;
}

void apply(Operation operation, double operand, double& total)
{
	switch(operation)
	{
		case Operation::Add: total += operand; break;
		case Operation::Subtract: total -= operand; break;
		case Operation::Multiply: total *= operand; break;
		case Operation::Divide: if(operand != 0) total /= operand; break;
		case Operation::Factor: break;
	}
}

bool calculate(const Definition& definition, size_t index, const RegisterStore& registers, uint8_t solarInputs, double& total)
{
	const Field& field = definition.fields[index];
	const uint8_t count = termsOf(definition, index);
	total = 0;
	for(uint8_t i = 0; i < count; i++)
	{
		const Term& term = termOf(definition, index, i);
		double operand, factor;
		if(solarInputOf(term) > solarInputs)
			continue;
		if(!readTerm(field, term, registers, operand))
			return false;
		if(i + 1 < count && ruleOf(termOf(definition, index, static_cast<uint8_t>(i + 1))).operation == Operation::Factor)
		{
			if(!readTerm(field, termOf(definition, index, ++i), registers, factor))
				return false;
			operand *= factor;
		}
		apply(ruleOf(term).operation, operand, total);
	}
	if(kindOf(field).flags & FieldKind::NeverNegative && total < 0)
		total = 0;
	if(kindOf(field).flags & FieldKind::Inverted)
		total = -total;
	return count > 0 && within(ruleOf(termOf(definition, index, 0)).valid, total);
}

void writeDecimal(Text& out, double value, uint8_t decimals)
{
	double factor = 1;
	for(uint8_t i = 0; i < decimals; i++)
		factor *= 10;
	const double rounded = floor(fabs(value) * factor + 0.5);
	if(rounded >= 1e18)
		return;
	uint64_t digits = static_cast<uint64_t>(rounded);
	while(decimals && digits % 10 == 0)
	{
		digits /= 10;
		decimals--;
	}
	char reversed[24];
	size_t length = 0;
	do
	{
		reversed[length++] = static_cast<char>('0' + digits % 10);
		digits /= 10;
		if(decimals && length == decimals)
			reversed[length++] = '.';
	} while(digits || (decimals && length <= decimals + 1u));
	if(value < 0 && rounded > 0)
		out.add("-");
	while(length)
		out.addFormat("%c", reversed[--length]);
}

bool writeChoice(const Field& field, const Term& term, const RegisterStore& registers, Text& out)
{
	uint64_t raw;
	if(!combine(field, term, registers, raw) || !within(ruleOf(term).range, static_cast<double>(raw)))
		return false;
	if(ruleOf(term).mask != 0xFFFF)
		raw &= ruleOf(term).mask;
	const Choice* choices = definitionTables().choices + kindOf(field).choices;
	for(uint8_t i = 0; i < kindOf(field).choiceCount; i++)
	{
		if(raw != choices[i].key)
			continue;
		out.addSafe(choices[i].text);
		return true;
	}
	// Not in the list: say what it is instead of guessing
	out.addFormat("0x%lx", static_cast<unsigned long>(raw));
	return true;
}

const char* textOf(const Field& field, uint32_t key)
{
	const Choice* choices = definitionTables().choices + kindOf(field).choices;
	for(uint8_t i = 0; i < kindOf(field).choiceCount; i++)
		if(choices[i].key == key)
			return choices[i].text;
	return nullptr;
}

// Lists every flag that is set, also those nobody has named
bool writeFlags(const Field& field, const Term& term, const RegisterStore& registers, Text& out)
{
	uint16_t word;
	for(uint8_t i = 0; i < term.count; i++)
		if(!registers.get(registerOf(field, term, i), word))
			return false;
	const size_t before = out.length();
	for(unsigned bit = 0; bit < term.count * 16u; bit++)
	{
		registers.get(registerOf(field, term, static_cast<uint8_t>(bit / 16)), word);
		if(!(word & ruleOf(term).mask) || !((word & ruleOf(term).mask) >> bit % 16 & 1))
			continue;
		out.add(out.length() > before ? ", " : "");
		if(const char* text = textOf(field, bit))
			out.addSafe(text);
		else
			out.addFormat("bit %u", bit);
	}
	if(out.length() == before)
	{
		const char* nothing = textOf(field, Choice::NoBit);
		out.addSafe(nothing ? nothing : "None");
	}
	return true;
}

bool readWords(const Field& field, const Term& term, const RegisterStore& registers, Words& words)
{
	words.count = 0;
	for(; words.count < term.count && words.count < 8; words.count++)
		if(!registers.get(registerOf(field, term, words.count), words.word[words.count]))
			return false;
	return words.count > 0;
}

bool isMissing(const Field& field, const Term& term, const RegisterStore& registers)
{
	uint16_t word = 0xFFFF;
	for(uint8_t i = 0; i < term.count && word == 0xFFFF; i++)
		if(!registers.get(registerOf(field, term, i), word))
			return false;
	return word == 0xFFFF;
}

void addVisible(Text& out, char c)
{
	if(c > ' ' && c < 0x7F && c != '"' && c != '\\')
		out.addFormat("%c", c);
}

// Longer than Words allows, so it reads as it writes
bool writeAscii(const Field& field, const Term& term, const RegisterStore& registers, Text& out)
{
	uint16_t word;
	for(uint8_t i = 0; i < term.count; i++)
		if(!registers.get(registerOf(field, term, i), word))
			return false;
	const size_t before = out.length();
	for(uint8_t i = 0; i < term.count; i++)
	{
		registers.get(registerOf(field, term, i), word);
		addVisible(out, static_cast<char>(word >> 8));
		addVisible(out, static_cast<char>(word & 0xFF));
	}
	return out.length() > before;
}

void writeVersion(const Words& words, bool hex, Text& out)
{
	for(uint8_t i = 0; i < words.count; i++)
	{
		const unsigned w = words.word[i];
		out.addFormat(hex ? "%s%X.%X.%X.%X" : "%s%u.%u.%u.%u", i ? "-" : "", w >> 12, w >> 8 & 15, w >> 4 & 15, w & 15);
	}
}

void writeTime(const Field& field, const Words& words, bool hex, Text& out)
{
	if(words.count == 1)
	{
		out.addFormat(hex ? "%02x:%02x" : "%02u:%02u", static_cast<unsigned>(words.word[0] / kindOf(field).divider),
			static_cast<unsigned>(words.word[0] % kindOf(field).divider));
		return;
	}
	for(uint8_t i = 0; i < words.count; i++)
		out.addFormat(hex ? "%s%02x" : "%s%02u", i ? ":" : "", static_cast<unsigned>(words.word[i]));
}

void writeDateTime(const Words& words, Text& out)
{
	unsigned part[6] = {};
	for(uint8_t i = 0; i < 6; i++)
		part[i] = words.count == 3 ? (i % 2 ? words.word[i / 2] & 0xFFu : words.word[i / 2] >> 8) : i < words.count ? words.word[i] : 0u;
	out.addFormat("20%02u-%02u-%02u %02u:%02u:%02u", part[0] % 100, part[1], part[2], part[3], part[4], part[5]);
}

void writeList(const Words& words, bool hex, Text& out)
{
	for(uint8_t i = 0; i < words.count; i++)
		out.addFormat(hex ? "%s0x%x" : "%s%u", i ? " " : "", static_cast<unsigned>(words.word[i]));
}

}

bool writeField(const Definition& definition, size_t index, const RegisterStore& registers, Text& out, uint8_t solarInputs)
{
	if(!termsOf(definition, index))
		return false;
	const Field& field = definition.fields[index];
	const Term& term = termOf(definition, index, 0);
	Words words;
	double number;
	if(kindOf(field).flags & MayBeMissing && isMissing(field, term, registers))
		return false;
	switch(kindOf(field).format)
	{
		case Format::Number:
			if(!calculate(definition, index, registers, solarInputs, number))
				return false;
			writeDecimal(out, number, kindOf(field).decimals);
			return true;
		case Format::Choice:
			return writeChoice(field, term, registers, out);
		case Format::Flags:
			return writeFlags(field, term, registers, out);
		case Format::Ascii:
			return writeAscii(field, term, registers, out);
		default:
			break;
	}
	if(!readWords(field, term, registers, words))
		return false;
	switch(kindOf(field).format)
	{
		case Format::Version: writeVersion(words, false, out); break;
		case Format::VersionHex: writeVersion(words, true, out); break;
		case Format::Time: writeTime(field, words, false, out); break;
		case Format::TimeHex: writeTime(field, words, true, out); break;
		case Format::DateTime: writeDateTime(words, out); break;
		case Format::HexList: writeList(words, true, out); break;
		default: writeList(words, false, out); break;
	}
	return true;
}

const char* unitOf(const Field& field)
{
	const char* unit = definitionTables().units[kindOf(field).unit];
	return unit[0] ? unit : nullptr;
}

const char* deviceClassOf(const Field& field)
{
	const char* name = definitionTables().classes[kindOf(field).deviceClass];
	return name[0] ? name : nullptr;
}

void writeKey(const char* name, Text& out)
{
	bool gap = false;
	for(; *name; name++)
	{
		const char lower = *name >= 'A' && *name <= 'Z' ? static_cast<char>(*name + 32) : *name;
		if((lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9'))
		{
			out.addFormat(gap && out.length() ? "_%c" : "%c", lower);
			gap = false;
		}
		else
			gap = true;
	}
}

bool startsAt(const Definition& definition, size_t index, Register source)
{
	const Field& field = definition.fields[index];
	const Term& term = termOf(definition, index, 0);
	uint16_t lowest = 0xFFFF;
	for(uint8_t i = 0; i < term.count; i++)
	{
		const uint16_t address = registerOf(field, term, i).address;
		if(address < lowest)
			lowest = address;
	}
	return kindOf(field).function == source.function && lowest == source.address;
}

bool isUnused(const Definition& definition, size_t index, const RegisterStore& registers)
{
	size_t owner = index;
	while(owner && kindOf(definition.fields[owner]).flags & PartOfPrevious)
		owner--;
	uint16_t word;
	return owner != index && termsOf(definition, owner)
		&& registers.get(registerOf(definition.fields[owner], termOf(definition, owner, 0), 0), word) && !word;
}

bool anyRegisterSet(const Definition& definition, size_t index, const RegisterStore& registers)
{
	for(uint8_t i = 0; i < termsOf(definition, index); i++)
	{
		const Term& term = termOf(definition, index, i);
		for(uint8_t j = 0; j < term.count; j++)
		{
			uint16_t word;
			if(registers.get(registerOf(definition.fields[index], term, j), word) && word && word != 0xFFFF)
				return true;
		}
	}
	return false;
}

}
