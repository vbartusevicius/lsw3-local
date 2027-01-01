#pragma once

#include "../types.h"

namespace inverter {

// Tables for inverters described by data instead of code. definitions.cpp is generated.

enum class Format : uint8_t { Number, Choice, Flags, Ascii, Version, VersionHex, Time, TimeHex, DateTime, HexList, RawList };
enum class StateClass : uint8_t { None, Measurement, Increasing, Total };
// Factor multiplies only the term before it
enum class Operation : uint8_t { Add, Subtract, Multiply, Divide, Factor };

struct Limits { double low; double high; };		// NAN means no limit

struct Choice
{
	uint32_t key;			// the number, or for flags which bit
	const char* text;

	static constexpr uint32_t NoBit = 0xFFFF;	// the text for "nothing set"
};


// How the words of a term become a number. Few different ones exist, so each is stored once.
struct TermRule
{
	Operation operation;
	uint8_t scale;
	uint8_t flags;
	uint32_t mask;
	int16_t offset;
	uint16_t divide;
	uint16_t range;			// limits before scaling, on the first term of a field
	uint16_t valid;			// limits of the field's result, on its first term

	static constexpr uint8_t Signed = 1, Magnitude = 2, Bit = 4;
};

struct Term
{
	uint16_t registers;		// where they start in the register table, lowest word first
	uint8_t count;
	uint8_t rule;
};

// Everything about a field that many others share
struct FieldKind
{
	FunctionCode function;
	Format format;
	StateClass stateClass;
	uint8_t termCount;
	uint8_t unit;
	uint8_t deviceClass;
	uint8_t decimals;
	uint8_t flags;
	uint8_t choiceCount;
	uint16_t choices;
	uint16_t divider;		// between hours and minutes

	static constexpr uint8_t NeverNegative = 1, Inverted = 2;
};

struct Field
{
	const char* name;
	uint16_t kind;
	uint8_t group;			// solar input or battery pack that may be missing; 0 for none
};

struct Definition
{
	const char* id;
	const char* name;
	Span<Field> fields;
	const uint16_t* terms;		// where each field's terms start, or Missing when this variant does not have it
	Span<RegisterRange> runs;	// the registers these fields need, sorted
	int8_t gap;					// how many unknown registers may be read along; -1 for any number
	uint8_t longest;

	static constexpr uint16_t Missing = 0xFFFF;
};

struct DefinitionTables
{
	const uint16_t* registers;
	const double* scales;
	const char* const* units;
	const char* const* classes;
	const Limits* limits;
	const Choice* choices;
	const Term* terms;
	const TermRule* termRules;
	const FieldKind* fieldKinds;
};

Span<Definition> allDefinitions();
const Definition* findDefinition(const char* id);
const DefinitionTables& definitionTables();
inline const TermRule& ruleOf(const Term& term) { return definitionTables().termRules[term.rule]; }
inline const FieldKind& kindOf(const Field& field) { return definitionTables().fieldKinds[field.kind]; }

}
